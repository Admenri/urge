// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Admenri Adev <admenri0504@gmail.com>.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "core/graphics/graphics.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>

#include "SDL3/SDL_events.h"
#include "SDL3/SDL_hints.h"
#include "SDL3/SDL_keycode.h"
#include "SDL3/SDL_stdinc.h"
#include "SDL3/SDL_system.h"
#include "SDL3/SDL_timer.h"

#include "core/audio/audio.h"
#include "core/canvas/bitmap_queue.h"
#include "core/common/common.h"

#include "core/common/exception.h"
#include "core/common/logger.h"
#include "core/graphics/gpu.h"
#include "core/graphics/upscaler.h"
#include "core/input/input.h"
#include "core/input/mouse.h"
#include "core/input/text_input.h"
#include "core/input/touch.h"
#include "core/render/device.h"
#include "core/render/gpu_utils.h"
#include "core/render/imgui_manager.h"
#include "core/render/pipeline.h"
#include "core/render/primitive.h"
#include "core/render/render_stats.h"
#include "core/render/uniform.h"
#include "core/scene/sprite_batch.h"
#include "core/system/config.h"
#include "core/system/screen_orientation.h"

#include <cmath>

namespace urge {

namespace {

constexpr int32_t kMaxFrameRate = 240;

// SDL's macOS window/mouse coordinates are points; its display scale includes
// the Retina pixel density. Only the final drawable is sized in backing pixels.
float WindowSizeScale(SDL_Window* window) {
  const float scale = SDL_GetWindowDisplayScale(window);
#if defined(SDL_PLATFORM_MACOS)
  const float density = SDL_GetWindowPixelDensity(window);
  return density > 0.0f ? scale / density : 1.0f;
#else
  return scale;
#endif
}

RectF FitScreenRect(int32_t surface_width,
                    int32_t surface_height,
                    int32_t screen_width,
                    int32_t screen_height) {
  if (surface_width <= 0 || surface_height <= 0)
    return RectF(0.0f, 0.0f, static_cast<float>(std::max(surface_width, 0)),
                 static_cast<float>(std::max(surface_height, 0)));

  if (screen_width <= 0 || screen_height <= 0)
    return RectF(0.0f, 0.0f, static_cast<float>(surface_width),
                 static_cast<float>(surface_height));

  const float scale = std::min(
      static_cast<float>(surface_width) / static_cast<float>(screen_width),
      static_cast<float>(surface_height) / static_cast<float>(screen_height));

  const float width = static_cast<float>(screen_width) * scale;
  const float height = static_cast<float>(screen_height) * scale;

  return RectF((static_cast<float>(surface_width) - width) * 0.5f,
               (static_cast<float>(surface_height) - height) * 0.5f, width,
               height);
}

wgpu::PresentMode PickPresentMode(const wgpu::SurfaceCapabilities& caps,
                                  bool vsync) {
  const auto supported = [&caps](wgpu::PresentMode mode) {
    for (size_t i = 0; i < caps.presentModeCount; ++i)
      if (caps.presentModes[i] == mode)
        return true;
    return false;
  };

  if (!vsync) {
    if (supported(wgpu::PresentMode::Immediate))
      return wgpu::PresentMode::Immediate;
    if (supported(wgpu::PresentMode::Mailbox))
      return wgpu::PresentMode::Mailbox;
  }

  return wgpu::PresentMode::Fifo;
}

void SyncHostTickRate(int32_t frame_rate) {
#if defined(URGE_RUNNER_FIBER) && !defined(OS_EMSCRIPTEN)
  const std::string rate = std::to_string(std::max(frame_rate, 1));
  SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, rate.c_str());
#else
  (void)frame_rate;
#endif
}

}  // namespace

ScreenRootNode::ScreenRootNode() : Node() {}

bool ScreenRootNode::Prepare(DrawParam param) {
  const glm::vec4 brightness_tint(
      0.0f, 0.0f, 0.0f,
      static_cast<float>(255 - Graphics::Get().brightness_) / 255.0f);
  param->vertices->EmitQuad(RectI(param->target->size()), RectF(),
                            brightness_tint);
  slot_ = param->vertices->End();

  return true;
}

bool ScreenRootNode::DoDraw(DrawParam param) {
  return true;
}

void ScreenRootNode::PostDraw(DrawParam param) {
  if (!param->pass)
    return;

  auto pipeline = ShaderSet::Get().state.graphics.color_pma;
  param->pass.SetPipeline(pipeline);
  param->pass.SetBindGroup(0, param->scene, 0, nullptr);
  param->pass.SetBindGroup(1, param->target->object_group(), 0, nullptr);
  param->pass.SetVertexBuffer(0, param->vertices->buffer(), 0, WGPU_WHOLE_SIZE);
  param->pass.Draw(slot_.count, 1, slot_.first, 0);
}

Graphics::Graphics(URGE_EXCEPT) : frame_rate_(Config::Get().xp() ? 40 : 60) {
  auto& config = Config::Get();

  vsync_ = config.display.vsync;
  frame_skip_ = config.display.frame_skip;

  SyncHostTickRate(frame_rate_);
  limiter_.SetRate(frame_rate_);

  auto window_flag =
      SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS | SDL_WINDOW_HIDDEN;
#if defined(SDL_PLATFORM_MACOS)
  window_flag |= SDL_WINDOW_METAL | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
  if (config.display.resizable != WindowResizable::kNone)
    window_flag |= SDL_WINDOW_RESIZABLE;

  SetScreenOrientationHint(config.display.orientation);
  window_ = SDL_CreateWindow(config.game.title.c_str(), config.display.width,
                             config.display.height, window_flag);
  const float dpi = WindowSizeScale(window_);
  SDL_SetWindowSize(window_, static_cast<int>(config.display.width * dpi),
                    static_cast<int>(config.display.height * dpi));
  SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED,
                        SDL_WINDOWPOS_CENTERED);
  SDL_ShowWindow(window_);
  SDL_RaiseWindow(window_);

#if defined(SDL_PLATFORM_ANDROID)
  config.display.fullscreen = true;
#endif

  SDL_SetWindowFullscreen(window_, config.display.fullscreen);

  GPUDevice::Reset(new GPUDevice(exception_state, window_, config.gfx.backend));
  if (exception_state.HadException())
    return;
  GPU::Reset(new GPU());
  ShaderSet::Reset(new ShaderSet());

  UniformManager::Reset(new UniformManager(exception_state));
  QuadVertexManager::Reset(new QuadVertexManager());
  SpriteBatch::Reset(new SpriteBatch());
  BitmapQueue::Reset(new BitmapQueue());
  upscaler_ = std::make_unique<Upscaler>(
      Upscaler::ParseMode(Config::Get().gfx.upscaler));

  root_ = MakeRefCounted<ScreenRootNode>();
  ResizeScreen(exception_state, config.display.width, config.display.height);
  if (exception_state.HadException())
    return;

  GetRenderStats().present_history.Clear();
  ImGuiManager::Reset(new ImGuiManager(window_));
}

Graphics::~Graphics() {
  ImGuiManager::Reset(nullptr);

  present_ = {};
  screen_.reset();
  root_.reset();
  upscaler_.reset();

  BitmapQueue::Reset(nullptr);
  SpriteBatch::Reset(nullptr);
  QuadVertexManager::Reset(nullptr);
  UniformManager::Reset(nullptr);
  ShaderSet::Reset(nullptr);
  GPU::Reset(nullptr);
#if defined(OS_EMSCRIPTEN)
  GPUDevice::Release();
#else
  GPUDevice::Reset(nullptr);
#endif

  SDL_DestroyWindow(window_);
}

void Graphics::Update(URGE_EXCEPT) {
#if defined(URGE_RUNNER_POLL)
  WaitInBackground(exception_state);
  if (exception_state.HadException())
    return;
#endif

  const uint64_t frame_begin = SDL_GetPerformanceCounter();
  frame_begin_tick_ = frame_begin;

  SetCurrentFramePhase(FramePhase::kUpdate);

  RenderStats& stats = GetRenderStats();

  const double script_span = profiler_->BeginFrame(frame_begin);

  const double bitmap_before_update = stats.current.bitmap_total_ms();

  BitmapQueue::Get().Flush();

  profiler_->BeginRecord(Profiler::kRender);
  if (!frozen_)
    root_->Render(screen_, Color::Black());
  ++frame_count_;
  profiler_->EndRecord();

  PresentInternal(exception_state);

  if (frame_callback_)
    frame_callback_();

  const uint64_t pace_begin = SDL_GetPerformanceCounter();
  if (present_callback_ && !exception_state.HadException())
    present_callback_();
  const double delay_ms =
      TicksToMilliseconds(SDL_GetPerformanceCounter() - pace_begin) +
      pace_delay_ms_;
  pace_delay_ms_ = 0.0;

  const double update_span = profiler_->EndFrame(frame_begin);
  const double bitmap_total = stats.current.bitmap_total_ms();
  const double bitmap_in_update =
      std::max(0.0, bitmap_total - bitmap_before_update);

  FrameTimings& timings = stats.timings;
  timings.total_ms = script_span + update_span;
  timings.set_phase(FramePhase::kScript, script_span - bitmap_before_update);
  timings.set_phase(FramePhase::kBitmap, bitmap_total);
  timings.set_phase(FramePhase::kPresent, profiler_->present_cost_ms());
  timings.set_phase(FramePhase::kUpdate, update_span - bitmap_in_update -
                                             profiler_->present_cost_ms() -
                                             delay_ms);

  const double measured =
      timings.phase(FramePhase::kScript) + timings.phase(FramePhase::kUpdate) +
      timings.phase(FramePhase::kBitmap) + timings.phase(FramePhase::kPresent);
  timings.set_phase(FramePhase::kOther, timings.total_ms - measured);

  stats.timing_history.Push(timings);
  stats.run.Add(timings);

  stats.EndFrame();

  if (Config::Get().HasCommandLine("bstats")) {
    const RenderFrameCounters& counters = stats.last;

    LOGGER_INFO(
        "bstats ops={} bitmap_submits={} frame_submits={} upload={:.3f} "
        "record={:.3f} finish={:.3f} submit={:.3f} bitmap={:.3f} render={:.3f} "
        "script={:.3f} update={:.3f} present={:.3f} other={:.3f} frame={:.3f}",
        counters.bitmap_ops, counters.bitmap_submits, counters.frame_submits,
        counters.bitmap_upload_ms, counters.bitmap_record_ms,
        counters.bitmap_finish_ms, counters.bitmap_submit_ms,
        counters.bitmap_total_ms(), profiler_->render_cost_ms(),
        timings.phase(FramePhase::kScript), timings.phase(FramePhase::kUpdate),
        timings.phase(FramePhase::kPresent), timings.phase(FramePhase::kOther),
        timings.total_ms);
  }

  SetCurrentFramePhase(FramePhase::kScript);
}

void Graphics::Wait(URGE_EXCEPT, int32_t duration) {
  for (int32_t i = 0; i < duration; ++i)
    Update(exception_state);
}

void Graphics::Fadein(URGE_EXCEPT, int32_t duration) {
  duration = std::max(duration, 1);
  const int32_t start = brightness_;
  for (int32_t i = 0; i < duration; ++i) {
    // Compute each frame from the original value; integer step accumulation
    // otherwise leaves the last presented frame short of full brightness.
    brightness_ = start + static_cast<int64_t>(255 - start) * (i + 1) / duration;

    Update(exception_state);
  }
  brightness_ = 255;
}

void Graphics::Fadeout(URGE_EXCEPT, int32_t duration) {
  duration = std::max(duration, 1);
  const int32_t start = brightness_;
  for (int32_t i = 0; i < duration; ++i) {
    // Present true black on the final frame, before a subsequent freeze or
    // loading pause. Assigning zero only after Update leaves the old dim map.
    brightness_ = static_cast<int64_t>(start) * (duration - i - 1) / duration;

    Update(exception_state);
  }
  brightness_ = 0;
}

void Graphics::Freeze(URGE_EXCEPT) {
  if (!frozen_) {
    root_->Render(screen_, Color::Black());
    frozen_ = true;
  }
}

void Graphics::Transition(URGE_EXCEPT,
                          int32_t duration,
                          std::string filename,
                          int32_t vague) {
  RefPtr<Bitmap> mapping = nullptr;
  if (!filename.empty())
    mapping = MakeRefCounted<Bitmap>(exception_state, filename);

  if (exception_state.HadException())
    return;
  TransitionBitmap(exception_state, duration, mapping, vague);
}

void Graphics::TransitionBitmap(URGE_EXCEPT,
                                int32_t duration,
                                RefPtr<Bitmap> bitmap,
                                int32_t vague) {
  if (!frozen_)
    return;
  if (duration > 0 && bitmap && !bitmap->Guard(exception_state))
    return;

  brightness_ = 255;

  // A zero-frame RGSS transition unfreezes immediately. Do not present an
  // extra frame: scripts may restore brightness before their next update.
  if (duration <= 0) {
    root_->Render(screen_, Color::Black());
    frozen_ = false;
    return;
  }

  const RefPtr<Bitmap> frozen_scene =
      MakeRefCounted<Bitmap>(exception_state, screen_);
  if (exception_state.HadException())
    return;
  const RefPtr<Bitmap> current_scene = SnapToBitmap(exception_state);
  if (exception_state.HadException())
    return;

  const bool mapped = bitmap != nullptr;
  const wgpu::RenderPipeline pipeline =
      mapped ? ShaderSet::Get().state.graphics.transition_vague
             : ShaderSet::Get().state.graphics.transition_alpha;

  std::vector<std::pair<uint32_t, util::BindingSetType>> bindings = {
      {0, util::TextureViewSet(frozen_scene->texture_view())},
      {1, util::SamplerSet(frozen_scene->sampler())},
      {2, util::TextureViewSet(current_scene->texture_view())},
      {3, util::SamplerSet(current_scene->sampler())}};
  if (mapped) {
    bindings.push_back({4, util::TextureViewSet(bitmap->texture_view())});
    bindings.push_back({5, util::SamplerSet(bitmap->sampler())});
  }
  const wgpu::BindGroup scene_textures =
      util::CreateBindGroup(pipeline.GetBindGroupLayout(2), bindings);

  const int32_t steps = duration;
  const float vague_norm = std::clamp(vague, 1, 256) / 256.0f;

  for (int32_t frame = 0; frame < steps; ++frame) {
    const float progress = static_cast<float>(frame + 1) / steps;
    const glm::vec4 vertex_color = glm::vec4(vague_norm, 0.0f, 0.0f, progress);

    quad_emitter_.Reset();
    quad_emitter_.EmitQuad(RectF(0.0f, 0.0f, static_cast<float>(Width()),
                                 static_cast<float>(Height())),
                           RectF(0.0f, 0.0f, 1.0f, 1.0f), vertex_color);
    const std::uint32_t vertex_count = quad_emitter_.Upload();

    auto encoder = GPUDevice::Get().device().CreateCommandEncoder(nullptr);
    {
      auto pass = screen_->BeginRendering(encoder);
      {
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, screen_->scene_group(), 0, nullptr);
        pass.SetBindGroup(1, screen_->object_group(), 0, nullptr);
        pass.SetBindGroup(2, scene_textures, 0, nullptr);
        pass.SetVertexBuffer(0, quad_emitter_.buffer(), 0, WGPU_WHOLE_SIZE);
        pass.Draw(vertex_count, 1, 0, 0);
      }
      pass.End();
    }
    auto command = encoder.Finish(nullptr);
    CountSubmit(false);
    GPUDevice::Get().queue().Submit(1, &command);

    Update(exception_state);
  }

  frozen_ = false;
}

RefPtr<Bitmap> Graphics::SnapToBitmap(URGE_EXCEPT) {
  auto result = MakeRefCounted<Bitmap>(exception_state, Width(), Height());
  if (exception_state.HadException())
    return nullptr;
  root_->Render(result, Color::Black());
  return result;
}

void Graphics::FrameReset() {
  RequestFrameReset();
}

int32_t Graphics::Width() {
  return screen_->size().x;
}

int32_t Graphics::Height() {
  return screen_->size().y;
}

void Graphics::ResizeScreen(URGE_EXCEPT, int32_t width, int32_t height) {
  auto screen = MakeRefCounted<Bitmap>(exception_state, width, height);
  if (exception_state.HadException())
    return;
  present_.configured = false;
  screen_ = std::move(screen);

#if !defined(OS_ANDROID)
  if (Config::Get().display.resizable == WindowResizable::kNone) {
    const float dpi = WindowSizeScale(window_);
    SDL_SetWindowSize(window_, width * dpi, height * dpi);
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED,
                          SDL_WINDOWPOS_CENTERED);
  }
#endif

  ApplyAspectConstraint();
}

WindowResizable Graphics::resizable() const {
  return Config::Get().display.resizable;
}

void Graphics::SetResizable(WindowResizable value) {
  auto& config = Config::Get();
  if (config.display.resizable == value)
    return;

  config.display.resizable = value;
  if (window_)
    SDL_SetWindowResizable(window_, value != WindowResizable::kNone);

#if !defined(OS_ANDROID)
  // Leaving the free sizes behind snaps the window back to the logical
  // resolution, the same size ResizeScreen() would have asked for.
  if (value == WindowResizable::kNone && window_ &&
      (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) == 0) {
    const float dpi = WindowSizeScale(window_);
    SDL_SetWindowSize(window_, static_cast<int>(Width() * dpi),
                      static_cast<int>(Height() * dpi));
    SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED,
                          SDL_WINDOWPOS_CENTERED);
  }
#endif

  present_.configured = false;
  ApplyAspectConstraint();
}

bool Graphics::UpdateBackgroundState() {
  const bool focused =
      window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
  const bool paused = !focused && !Config::Get().display.background_running;

  if (paused != background_paused_) {
    background_paused_ = paused;
    if (auto* audio = Audio::TryGet())
      audio->SetBackgroundPaused(paused);
    RequestFrameReset();
    if (paused) {
      last_present_tick_ = 0;
      GetRenderStats().present_history.Clear();
    } else {
      profiler_->ResumeFromBackground();
    }
    LOGGER_INFO("[Graphics] background pause {}", paused ? "on" : "off");
  }

  return background_paused_;
}

bool Graphics::ProcessBackgroundEvents() {
  ExceptionState exception_state;
  ProcessEvents(exception_state, false);
  if (exception_state.type() == ExceptionState::kExitError)
    quit_pending_ = true;
  return quit_pending_;
}

void Graphics::WaitInBackground(URGE_EXCEPT) {
  if (!UpdateBackgroundState())
    return;

  while (UpdateBackgroundState()) {
    ProcessEvents(exception_state);
    if (exception_state.HadException())
      return;
    SDL_Delay(10);
  }
}

void Graphics::ApplyAspectConstraint() {
  if (!window_)
    return;

  if (Config::Get().display.resizable != WindowResizable::kRatio) {
    SDL_SetWindowAspectRatio(window_, 0.0f, 0.0f);
    return;
  }

  const int32_t width = Width();
  const int32_t height = Height();
  if (width <= 0 || height <= 0)
    return;

  const float aspect = static_cast<float>(width) / static_cast<float>(height);
  SDL_SetWindowAspectRatio(window_, aspect, aspect);
}

void Graphics::PlayMovie(URGE_EXCEPT, std::string filename) {
  exception_state.Throw(ExceptionState::kRGSSError,
                        "unimplement video playback.");
  return;
}

ATTR_DEF(Graphics, int32_t, FrameRate) {
  if (value.has_value()) {
    frame_rate_ = std::clamp(*value, 1, kMaxFrameRate);
    SyncHostTickRate(frame_rate_);
    limiter_.SetRate(frame_rate_);
    RequestFrameReset();
    return std::nullopt;
  } else {
    return frame_rate_;
  }
}

ATTR_DEF(Graphics, int32_t, FrameCount) {
  if (value.has_value()) {
    frame_count_ = *value;
    return std::nullopt;
  } else {
    return frame_count_;
  }
}

ATTR_DEF(Graphics, int32_t, Brightness) {
  if (value.has_value()) {
    brightness_ = std::clamp(*value, 0, 255);
    return std::nullopt;
  } else {
    return brightness_;
  }
}

ATTR_DEF(Graphics, bool, FrameSkip) {
  if (value.has_value()) {
    frame_skip_ = *value;
    RequestFrameReset();
    return std::nullopt;
  } else {
    return frame_skip_;
  }
}

ATTR_DEF(Graphics, bool, Fullscreen) {
  if (value.has_value()) {
    if (SDL_SetWindowFullscreen(window_, *value))
      present_.configured = false;
    else
      LOGGER_WARN("[Graphics] Could not change fullscreen: {}", SDL_GetError());
    return std::nullopt;
  } else {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
  }
}

ATTR_DEF(Graphics, bool, VSync) {
  if (value.has_value()) {
    if (vsync_ != *value) {
      vsync_ = *value;

      present_.configured = false;
    }
    return std::nullopt;
  } else {
    return vsync_;
  }
}

void Graphics::PushEvent(const SDL_Event& event) {
  // SDL owns text payloads until the next event pump. Keep a copy across
  // host ticks, and use its address only while processing this record.
  const char* text = nullptr;
  if (event.type == SDL_EVENT_TEXT_INPUT)
    text = event.text.text;
  else if (event.type == SDL_EVENT_TEXT_EDITING)
    text = event.edit.text;
  pending_events_.push_back({event, text ? text : ""});
}

#if !defined(OS_EMSCRIPTEN)
bool Graphics::HandleFullscreenShortcut(const SDL_Event& event) {
  if ((event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) ||
      event.key.windowID != SDL_GetWindowID(window_))
    return false;

  const auto scancode = event.key.scancode;
  if (scancode != SDL_SCANCODE_RETURN && scancode != SDL_SCANCODE_KP_ENTER)
    return false;

  auto& held = fullscreen_shortcut_keys_[scancode == SDL_SCANCODE_KP_ENTER];
  if (event.type == SDL_EVENT_KEY_UP) {
    const bool consumed = held;
    held = false;
    return consumed;
  }

  if (!event.key.repeat) {
    constexpr SDL_Keymod kOtherMods =
        SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI | SDL_KMOD_MODE;
    held = (event.key.mod & SDL_KMOD_ALT) && !(event.key.mod & kOtherMods);
    if (held)
      Attr_Fullscreen(!Attr_Fullscreen().value_or(false));
  }

  // Consume repeats until Enter is released even if Alt is released first.
  return held;
}
#endif

void Graphics::ProcessEvents(URGE_EXCEPT, bool allow_game_input) {
  auto& imgui = ImGuiManager::Get();

#if defined(URGE_RUNNER_POLL)
  SDL_Event polled;
  while (SDL_PollEvent(&polled))
    PushEvent(polled);
#endif

  bool quit = std::exchange(quit_pending_, false);
  const size_t count = pending_events_.size();
  for (size_t i = 0; i < count; ++i) {
    auto pending = std::move(pending_events_.front());
    pending_events_.pop_front();
    auto& event = pending.event;
    if (event.type == SDL_EVENT_TEXT_INPUT)
      event.text.text = pending.text.c_str();
    else if (event.type == SDL_EVENT_TEXT_EDITING)
      event.edit.text = pending.text.c_str();
#if !defined(OS_EMSCRIPTEN)
    if ((allow_game_input || event.type == SDL_EVENT_KEY_UP) &&
        HandleFullscreenShortcut(event))
      continue;
#endif
    const bool focus_lost = event.type == SDL_EVENT_WINDOW_FOCUS_LOST;
    const bool mouse_released = event.type == SDL_EVENT_MOUSE_BUTTON_UP;
    const bool key_released = event.type == SDL_EVENT_KEY_UP;
    // No ImGui frame runs while paused. Keep window/device state and
    // releases without queueing motion, text, or presses for an unseen frame.
    if (background_paused_ && key_released) {
      SDL_Event release = event;
      release.key.mod = SDL_KMOD_NONE;
      imgui.ProcessEvent(release);
    } else if (!background_paused_ || mouse_released ||
               (event.type >= SDL_EVENT_WINDOW_FIRST &&
                event.type <= SDL_EVENT_WINDOW_LAST) ||
               (event.type >= SDL_EVENT_DISPLAY_FIRST &&
                event.type <= SDL_EVENT_DISPLAY_LAST) ||
               event.type == SDL_EVENT_GAMEPAD_ADDED ||
               event.type == SDL_EVENT_GAMEPAD_REMOVED) {
      imgui.ProcessEvent(event);
    }

    Input::Get().ProcessGamepadEvents(&event);

    if (focus_lost || event.type == SDL_EVENT_DID_ENTER_BACKGROUND)
      Touch::Get().CancelAll();

    // SDL can synthesize key releases before reporting focus loss. Apply
    // release and focus cleanup even though the game is no longer updating.
    const bool clear_game_input = focus_lost || mouse_released || key_released;
    if (allow_game_input ? !imgui.WantsGameInputBlocked() : clear_game_input) {
      Input::Get().ProcessEvents(exception_state, &event);
      Mouse::Get().ProcessEvents(exception_state, &event);
      Touch::Get().ProcessEvents(exception_state, &event);
      if (auto* text_input = TextInput::TryGet())
        text_input->ProcessEvent(&event);
    }

    if (event.type == SDL_EVENT_QUIT
#if defined(URGE_RUNNER_POLL)
        || event.type == SDL_EVENT_TERMINATING
#endif
    )
      quit = true;
    else if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
      present_.configured = false;
  }

  Input::Get().SetBlocked(imgui.WantsGameInputBlocked());

  if (quit)
    exception_state.Throw(ExceptionState::kExitError, {});
}

void Graphics::PresentInternal(URGE_EXCEPT) {
  auto& device = GPUDevice::Get();
  auto& imgui = ImGuiManager::Get();

  SetCurrentFramePhase(FramePhase::kPresent);

  ProcessEvents(exception_state);

  if (!device.RefreshSurface()) {
    present_.configured = false;
    return;
  }

  int pixel_width = Width();
  int pixel_height = Height();
  SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height);
  if (present_.surface_generation != device.surface_generation() ||
      present_.pixel_width != pixel_width ||
      present_.pixel_height != pixel_height)
    present_.configured = false;

  auto surface = device.swapchain();

  if (!present_.configured) {
    wgpu::SurfaceCapabilities capabilities;
    if (surface.GetCapabilities(device.adapter(), &capabilities) !=
            wgpu::Status::Success ||
        capabilities.formatCount == 0) {
      exception_state.Throw(ExceptionState::kRGSSError,
                            "failed to query surface formats.");
      return;
    }

    present_.format = capabilities.formats[0];
    for (uint32_t i = 0; i < capabilities.formatCount; ++i) {
      const auto candidate = capabilities.formats[i];
      if (candidate == wgpu::TextureFormat::BGRA8UnormSrgb ||
          candidate == wgpu::TextureFormat::RGBA8UnormSrgb) {
        present_.format = candidate;
        break;
      }
    }
    present_.srgb_target =
        present_.format == wgpu::TextureFormat::BGRA8UnormSrgb ||
        present_.format == wgpu::TextureFormat::RGBA8UnormSrgb;

    surface.Unconfigure();
    wgpu::SurfaceConfiguration configure;
    configure.device = device.device();
    configure.format = present_.format;
    configure.usage = wgpu::TextureUsage::RenderAttachment;
    configure.width = static_cast<uint32_t>(pixel_width);
    configure.height = static_cast<uint32_t>(pixel_height);
    configure.presentMode = PickPresentMode(capabilities, vsync_);
    surface.Configure(&configure);

    wgpu::PrimitiveState primitive;
    primitive.topology = wgpu::PrimitiveTopology::TriangleList;

    present_.pipeline =
        present_.srgb_target
            ? ShaderSet::Get().shader.present_base.MakeState(
                  primitive, std::nullopt,
                  {wgpu::ColorTargetState{.format = present_.format}})
            : ShaderSet::Get().shader.texture_base.MakeState(
                  primitive, std::nullopt,
                  {wgpu::ColorTargetState{.format = present_.format}});

    bool linear_sampler =
        SDL_strcasecmp(Config::Get().gfx.present_sampler.c_str(), "linear") ==
        0;
    if (upscaler_) {
      if (upscaler_->mode() == Upscaler::Mode::kNearest)
        linear_sampler = false;
      else if (upscaler_->mode() == Upscaler::Mode::kLinear)
        linear_sampler = true;
    }

    wgpu::SamplerDescriptor sampler_desc;
    sampler_desc.addressModeU = wgpu::AddressMode::ClampToEdge;
    sampler_desc.addressModeV = wgpu::AddressMode::ClampToEdge;
    sampler_desc.addressModeW = wgpu::AddressMode::ClampToEdge;
    sampler_desc.magFilter =
        linear_sampler ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
    sampler_desc.minFilter =
        linear_sampler ? wgpu::FilterMode::Linear : wgpu::FilterMode::Nearest;
    present_.sampler = device.device().CreateSampler(&sampler_desc);
    present_.source_group = util::CreateBindGroup(
        present_.pipeline.GetBindGroupLayout(2),
        {{0, util::TextureViewSet(screen_->texture_view())},
         {1, util::SamplerSet(present_.sampler)}});
    present_.source_generation = 0;

    imgui.SetRenderTargetFormat(present_.format);

    present_.surface_generation = device.surface_generation();
    present_.pixel_width = pixel_width;
    present_.pixel_height = pixel_height;
    present_.configured = true;
#if defined(SDL_PLATFORM_MACOS)
    int window_width = 0, window_height = 0;
    SDL_GetWindowSize(window_, &window_width, &window_height);
    LOGGER_INFO(
        "[Graphics] window {}x{} points, drawable {}x{} pixels, density {:.2f}",
        window_width, window_height, pixel_width, pixel_height,
        SDL_GetWindowPixelDensity(window_));
#endif
  }

  imgui.Update();

  const RectF viewport = ScreenRectInPixels();
  if (viewport.width < 1.0f || viewport.height < 1.0f)
    return;

  profiler_->BeginRecord(Profiler::kPresent);

  wgpu::SurfaceTexture surface_texture;
  surface.GetCurrentTexture(&surface_texture);
  switch (surface_texture.status) {
    case wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal:
    case wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal:
      break;
    case wgpu::SurfaceGetCurrentTextureStatus::Timeout:
    case wgpu::SurfaceGetCurrentTextureStatus::Outdated:
    case wgpu::SurfaceGetCurrentTextureStatus::Lost:
      present_.configured = false;
      profiler_->EndRecord();
      return;
    default:
      profiler_->EndRecord();
      exception_state.Throw(ExceptionState::kRGSSError,
                            "failed to acquire surface texture.");
      return;
  }

  // There is nothing to render if the window has no drawable.
  if (!surface_texture.texture) {
    profiler_->EndRecord();
#if defined(URGE_RUNNER_POLL)
    limiter_.Wait(frame_begin_tick_);
#endif
    return;
  }

  const glm::ivec2 screen_size = screen_->size();
  const bool use_upscaler =
      upscaler_ && upscaler_->UsesShader() &&
      viewport.width > static_cast<float>(screen_size.x) + 0.5f &&
      viewport.height > static_cast<float>(screen_size.y) + 0.5f;
  const glm::ivec2 upscale_size{
      std::max(1, static_cast<int>(std::lround(viewport.width))),
      std::max(1, static_cast<int>(std::lround(viewport.height)))};

  const auto screen_view = screen_->texture_view();

  present_.primitive.EmitQuad(RectI(0, 0, Width(), Height()), RectI(0, 0, 1, 1),
                              glm::vec4(1.0f));
  const std::uint32_t vertex_count = present_.primitive.Upload();

  auto encoder = GPUDevice::Get().device().CreateCommandEncoder(nullptr);

  wgpu::TextureView present_source;
  if (use_upscaler) {
    present_source =
        upscaler_->Run(encoder, screen_view, screen_size, upscale_size);
  }

  if (use_upscaler && present_source) {
    if (present_.source_generation != upscaler_->generation() ||
        !present_.source_group) {
      present_.source_group =
          util::CreateBindGroup(present_.pipeline.GetBindGroupLayout(2),
                                {{0, util::TextureViewSet(present_source)},
                                 {1, util::SamplerSet(present_.sampler)}});
      present_.source_generation = upscaler_->generation();
    }
  } else if (present_.source_generation != 0) {
    present_.source_group =
        util::CreateBindGroup(present_.pipeline.GetBindGroupLayout(2),
                              {{0, util::TextureViewSet(screen_view)},
                               {1, util::SamplerSet(present_.sampler)}});
    present_.source_generation = 0;
  }

  {
    wgpu::RenderPassColorAttachment color_attachment;
    color_attachment.view = surface_texture.texture.CreateView(nullptr);
    color_attachment.loadOp = wgpu::LoadOp::Clear;
    color_attachment.storeOp = wgpu::StoreOp::Store;
    color_attachment.clearValue = {0.0f, 0.0f, 0.0f, 1.0f};
    wgpu::RenderPassDescriptor pass_desc;
    pass_desc.colorAttachmentCount = 1;
    pass_desc.colorAttachments = &color_attachment;
    auto pass = encoder.BeginRenderPass(&pass_desc);
    {
      pass.SetPipeline(present_.pipeline);
      pass.SetBindGroup(0, screen_->scene_group(), 0, nullptr);
      pass.SetBindGroup(1, screen_->object_group(), 0, nullptr);
      pass.SetBindGroup(2, present_.source_group, 0, nullptr);
      pass.SetVertexBuffer(0, present_.primitive.buffer(), 0, WGPU_WHOLE_SIZE);
      pass.SetViewport(viewport.x, viewport.y, viewport.width, viewport.height,
                       0.0f, 1.0f);
      pass.Draw(vertex_count, 1, 0, 0);

      imgui.RenderDrawData(pass);
    }
    pass.End();
  }
  auto command = encoder.Finish(nullptr);
  CountSubmit(false);
  GPUDevice::Get().queue().Submit(1, &command);
  BitmapQueue::Get().ResetUploadBudget();

  // Measure the cadence of presented frames, not logical updates. The web
  // presents implicitly after submission; native surfaces report success.
#if defined(OS_EMSCRIPTEN)
  const bool presented = true;
#elif defined(SDL_PLATFORM_MACOS)
  // Dawn's Metal presentation creates autoreleased objects each frame.
  bool presented;
  @autoreleasepool {
    presented = surface.Present() == wgpu::Status::Success;
  }
#else
  const bool presented = surface.Present() == wgpu::Status::Success;
#endif
  if (presented) {
    const uint64_t now = SDL_GetPerformanceCounter();
    if (last_present_tick_ != 0)
      GetRenderStats().present_history.Push(
          TicksToMilliseconds(now - last_present_tick_));
    last_present_tick_ = now;
  }

  profiler_->EndRecord();

#if defined(URGE_RUNNER_POLL)
  SetCurrentFramePhase(FramePhase::kOther);
  pace_delay_ms_ = limiter_.Wait(frame_begin_tick_);
  SetCurrentFramePhase(FramePhase::kUpdate);
#endif
}

RectF Graphics::ScreenRectInWindow() const {
  const int32_t screen_width = screen_ ? screen_->size().x : 0;
  const int32_t screen_height = screen_ ? screen_->size().y : 0;

  int32_t window_width = 0, window_height = 0;
  if (!window_ || !SDL_GetWindowSize(window_, &window_width, &window_height))
    return RectF(0.0f, 0.0f, static_cast<float>(screen_width),
                 static_cast<float>(screen_height));

  return FitScreenRect(window_width, window_height, screen_width,
                       screen_height);
}

RectF Graphics::ScreenRectInPixels() const {
  const int32_t screen_width = screen_ ? screen_->size().x : 0;
  const int32_t screen_height = screen_ ? screen_->size().y : 0;

  int32_t pixel_width = 0, pixel_height = 0;
  if (!window_ ||
      !SDL_GetWindowSizeInPixels(window_, &pixel_width, &pixel_height))
    return RectF(0.0f, 0.0f, static_cast<float>(screen_width),
                 static_cast<float>(screen_height));

  return FitScreenRect(pixel_width, pixel_height, screen_width, screen_height);
}

glm::vec2 Graphics::WindowToScreen(float x, float y) const {
  const RectF rect = ScreenRectInWindow();
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return glm::vec2(x, y);

  const float screen_width =
      screen_ ? static_cast<float>(screen_->size().x) : 0.0f;
  const float screen_height =
      screen_ ? static_cast<float>(screen_->size().y) : 0.0f;

  return glm::vec2((x - rect.x) * screen_width / rect.width,
                   (y - rect.y) * screen_height / rect.height);
}

glm::vec2 Graphics::ScreenToWindow(float x, float y) const {
  const RectF rect = ScreenRectInWindow();
  const float screen_width =
      screen_ ? static_cast<float>(screen_->size().x) : 0.0f;
  const float screen_height =
      screen_ ? static_cast<float>(screen_->size().y) : 0.0f;
  if (screen_width <= 0.0f || screen_height <= 0.0f)
    return glm::vec2(x, y);

  return glm::vec2(x * rect.width / screen_width + rect.x,
                   y * rect.height / screen_height + rect.y);
}

glm::vec2 Graphics::WindowToScreenDelta(float dx, float dy) const {
  const RectF rect = ScreenRectInWindow();
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return glm::vec2(dx, dy);

  const float screen_width =
      screen_ ? static_cast<float>(screen_->size().x) : 0.0f;
  const float screen_height =
      screen_ ? static_cast<float>(screen_->size().y) : 0.0f;

  return glm::vec2(dx * screen_width / rect.width,
                   dy * screen_height / rect.height);
}

glm::vec2 Graphics::NormalizedToScreen(float nx, float ny) const {
  int32_t window_width = 0, window_height = 0;
  if (!window_ || !SDL_GetWindowSize(window_, &window_width, &window_height))
    return glm::vec2(nx, ny);

  return WindowToScreen(nx * static_cast<float>(window_width),
                        ny * static_cast<float>(window_height));
}

glm::vec2 Graphics::NormalizedToScreenDelta(float nx, float ny) const {
  int32_t window_width = 0, window_height = 0;
  if (!window_ || !SDL_GetWindowSize(window_, &window_width, &window_height))
    return glm::vec2(nx, ny);

  return WindowToScreenDelta(nx * static_cast<float>(window_width),
                             ny * static_cast<float>(window_height));
}

}  // namespace urge
