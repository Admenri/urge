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

#include "bind/cruby_main.h"

#include "bind/autogen/binding_init.h"
#include "bind/cruby_utils.h"
#include "bind/legacy-ruby-compat/legacy_ruby_compat.h"
#include "bind/script_loop.h"
#include "core/common/logger.h"
#include "core/font/font.h"
#include "core/graphics/graphics.h"
#include "core/system/config.h"
#include "core/system/filesystem.h"

#include "bind/rpg_rgss1.h"
#include "bind/rpg_rgss2.h"
#include "bind/rpg_rgss3.h"

#include "zlib.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#include "SDL3/SDL_timer.h"

extern "C" void rb_call_builtin_inits(void);
extern "C" void Init_enc(void);
extern "C" void Init_ext(void);
extern "C" void Init_zlib(void);
#if defined(_WIN32)
extern "C" int ruby_enable_coredump;
#endif

namespace binding {

#if defined(_WIN32)
void BindingMain::UseNativeCrashHandler() {
  // CRuby's Init_signal uses this flag to leave the native fatal handlers
  // alone. On Windows the CRT otherwise calls Ruby's SIGSEGV/SIGILL handler
  // on the main thread before SEH can see the original exception context.
  ruby_enable_coredump = 1;
}
#endif

namespace {

void SetupRuntimeSwitches(const urge::Config& config) {
  if (config.xp() && config.HasCommandLine("debug"))
    rb_gv_set("DEBUG", Qtrue);
  if (!config.xp() && config.HasCommandLine("test"))
    rb_gv_set("TEST", Qtrue);
  if (config.HasCommandLine("btest"))
    rb_gv_set("BTEST", Qtrue);
}

static VALUE RGSSLoadData(urge::ExceptionState& exception_state,
                          const char* filename) {
  auto stream = urge::IOService::Get().OpenReadRaw(exception_state, filename);
  if (exception_state.HadException())
    return Qnil;
  size_t data_size = 0;
  auto data_ptr = SDL_LoadFile_IO(stream, &data_size, true);

  if (!data_ptr) {
    exception_state.Throw(urge::ExceptionState::kIOError,
                          "could not read {}: {}", filename, SDL_GetError());
    return Qnil;
  }

  struct FileBuffer {
    void* data;
    size_t size;
  } buffer{data_ptr, data_size};
  const VALUE raw = reinterpret_cast<VALUE>(&buffer);
  VALUE data = rb_ensure(
      [](VALUE raw) -> VALUE {
        const auto& buffer = *reinterpret_cast<FileBuffer*>(raw);
        if (buffer.size > static_cast<size_t>(std::numeric_limits<long>::max()))
          rb_raise(rb_eRangeError, "save data is too large");
        return rb_str_new(static_cast<const char*>(buffer.data),
                          static_cast<long>(buffer.size));
      },
      raw,
      [](VALUE raw) -> VALUE {
        SDL_free(reinterpret_cast<FileBuffer*>(raw)->data);
        return Qnil;
      },
      raw);

  VALUE marshal_klass = rb_const_get(rb_cObject, rb_intern("Marshal"));
  return rb_funcall(marshal_klass, rb_intern("load"), 1, data);
}

RB_FUNC(marshal_load_utf8) {
  VALUE port, proc = Qnil;
  ParseArgs(argc, argv, "o|o", &port, &proc);

  auto string_utf8 = [](VALUE yielded, VALUE self, int argc, const VALUE* argv,
                        VALUE blockarg) -> VALUE {
    // Legacy RGSS byte strings need UTF-8 tagging; explicitly encoded Ruby
    // strings must retain their encoding when restored from a save file.
    if (RB_TYPE_P(yielded, RUBY_T_STRING) &&
        rb_enc_get_index(yielded) == rb_ascii8bit_encindex())
      rb_enc_associate(yielded, rb_utf8_encoding());
    return yielded;
  };

  auto utf8_conv = [](VALUE yielded, VALUE self, int argc, const VALUE* argv,
                      VALUE blockarg) -> VALUE {
    // Legacy RGSS byte strings need UTF-8 tagging; explicitly encoded Ruby
    // strings must retain their encoding when restored from a save file.
    if (RB_TYPE_P(yielded, RUBY_T_STRING) &&
        rb_enc_get_index(yielded) == rb_ascii8bit_encindex())
      rb_enc_associate(yielded, rb_utf8_encoding());
    return rb_funcall(self, rb_intern("call"), 1, yielded);
  };

  VALUE utf8Proc;
  if (NIL_P(proc))
    utf8Proc = rb_proc_new(RUBY_METHOD_FUNC(+string_utf8), Qnil);
  else
    utf8Proc = rb_proc_new(RUBY_METHOD_FUNC(+utf8_conv), proc);

  VALUE marsh = rb_const_get(rb_cObject, rb_intern("Marshal"));
  return rb_funcall(marsh, rb_intern("_load_utf8_"), 2, port, utf8Proc);
}

RB_FUNC(rgss_main) {
  return rb_funcall(rb_block_proc(), rb_intern("call"), 0);
}

RB_FUNC(rgss_stop) {
  urge::ExceptionState exception_state;
  for (;;) {
    urge::Graphics::Get().Update(exception_state);
    RaiseException(exception_state);
  }
  return Qnil;
}

RB_FUNC(load_data) {
  VALUE path = Qnil;
  ParseArgs(argc, argv, "o", &path);
  const char* filename = StringValueCStr(path);

  urge::ExceptionState exception_state;
  VALUE result = RGSSLoadData(exception_state, filename);
  RaiseException(exception_state);
  RB_GC_GUARD(path);
  return result;
}

RB_FUNC(save_data) {
  VALUE data = Qnil, path = Qnil;
  ParseArgs(argc, argv, "oo", &data, &path);
  StringValueCStr(path);
  // Marshal can call the script. Keep the validated path independent of
  // changes to the caller's string and borrow its bytes after the callback.
  path = rb_str_dup(path);
  VALUE dumped = rb_marshal_dump(data, Qnil);
  const char* filename = RSTRING_PTR(path);
  const char* bytes = RSTRING_PTR(dumped);
  long length = RSTRING_LEN(dumped);

  {
    urge::ExceptionState exception_state;
    auto stream = urge::IOService::Get().OpenWrite(exception_state, filename);
    if (stream) {
      // SDL_SaveFile_IO does not propagate errors from automatic close.
      const bool written = SDL_SaveFile_IO(stream, bytes, length, false);
      const bool closed = SDL_CloseIO(stream);
      if (!written || !closed)
        exception_state.Throw(urge::ExceptionState::kStreamError,
                              "Cannot save {}: {}", filename, SDL_GetError());
    }
    RaiseException(exception_state);
  }
  RB_GC_GUARD(path);
  RB_GC_GUARD(dumped);

  return Qnil;
}

std::string RubyExceptionMessage(VALUE exception) {
  VALUE message = rb_obj_as_string(exception);
  VALUE backtrace = rb_funcall(exception, rb_intern("backtrace"), 0);
  VALUE joined = NIL_P(backtrace) ? Qnil :
      rb_funcall(backtrace, rb_intern("join"), 1, rb_str_new_cstr("\n"));
  std::string result = rb_class2name(CLASS_OF(exception));
  result += ": ";
  result.append(RSTRING_PTR(message), RSTRING_LEN(message));
  if (!NIL_P(joined)) {
    result += "\n";
    result.append(RSTRING_PTR(joined), RSTRING_LEN(joined));
  }
  return result;
}

VALUE EvalString(VALUE string, VALUE filename, int32_t* state) {
  using EvaluteContext = struct {
    VALUE string;
    VALUE filename;
  };

  auto evaluate = [](VALUE parameter) -> VALUE {
    EvaluteContext* context = reinterpret_cast<EvaluteContext*>(parameter);
    return EvalRubyScript(context->string, context->filename);
  };

  EvaluteContext context = {string, filename};
  return rb_protect(evaluate, reinterpret_cast<VALUE>(&context), state);
}

struct LoopState {
  enum class Command { kNone, kRun, kCleanup };
  Command command = Command::kNone;

  bool initialized = false;
  bool finished = false;
  bool cleaned_up = false;

  bool failed = false;
  bool exited = false;
  std::string message;

  double smooth = 1.0;
  double elapsed = 0.0;
  uint64_t last_tick = 0;
};

LoopState g_loop;

urge::ExceptionState* g_init_exception = nullptr;

int32_t FramesDue(double delta_rate) {
  g_loop.smooth = g_loop.smooth * 0.8 + std::min(delta_rate, 2.0) * 0.2;

  if (g_loop.smooth >= 0.9) {
    g_loop.elapsed = 0.0;
    return static_cast<int32_t>(std::lround(g_loop.smooth));
  }

  g_loop.elapsed += delta_rate;
  if (g_loop.elapsed >= 1.0) {
    g_loop.elapsed -= 1.0;
    return 1;
  }

  return 0;
}

#if !defined(URGE_RUNNER_POLL)

void PresentPacer() {
  script_loop::YieldToHost();
}

#endif

void RecordFailure(VALUE exception) {
  g_loop.failed = true;
  g_loop.exited = rb_obj_class(exception) == rb_eSystemExit;
  g_loop.message = RubyExceptionMessage(exception);
  rb_set_errinfo(Qnil);
}

VALUE EvaluateScripts(VALUE scripts) {
  for (long i = 0; i < RARRAY_LEN(scripts); ++i) {
    VALUE script = rb_ary_entry(scripts, i);
    if (!RB_TYPE_P(script, T_ARRAY) || RARRAY_LEN(script) < 3)
      continue;

    int state = 0;
    EvalString(rb_ary_entry(script, 2), rb_ary_entry(script, 1), &state);
    if (state) {
      RecordFailure(rb_errinfo());
      break;
    }
  }

  return Qnil;
}

void RunScripts() {
  VALUE scripts = rb_gv_get("$RGSS_SCRIPTS");
  if (!RB_TYPE_P(scripts, T_ARRAY)) {
    g_loop.failed = true;
    g_loop.message = "invalid scripts file.";
    return;
  }

  int state = 0;
  rb_protect(EvaluateScripts, scripts, &state);
  if (state && !g_loop.failed)
    RecordFailure(rb_errinfo());
}

}

void BindingMain::InitializeInterpreter(urge::ExceptionState& exception_state) {
  auto& config = urge::Config::Get();

  int argc = 0;
  char** argv = 0;
  ruby_sysinit(&argc, &argv);

#if defined(OS_EMSCRIPTEN)
  setenv("RUBY_FIBER_MACHINE_STACK_SIZE", "4194304", 1);
#endif

  LOGGER_INFO("[Ruby] starting the interpreter");
  RUBY_INIT_STACK;
  ruby_init();
  Init_enc();
  Init_ext();
  rb_call_builtin_inits();
  Init_zlib();
  rb_provide("zlib.so");
  LOGGER_INFO("[Ruby] VM ready");

  SyncNativeMemoryUsage();
  urge::Graphics::Get().SetFrameCallback(&SyncNativeMemoryUsage);

  rb_enc_set_default_internal(rb_enc_from_encoding(rb_utf8_encoding()));
  rb_enc_set_default_external(rb_enc_from_encoding(rb_utf8_encoding()));

  SetupRuntimeSwitches(config);

  RegisterRGSSExceptionRoots();
  g_reset_exception = rb_define_class("RGSSReset", rb_eStandardError);
  g_rgss_exception = rb_define_class("RGSSError", rb_eStandardError);

  VALUE marshal_klass = rb_const_get(rb_cObject, rb_intern("Marshal"));
  rb_define_alias(rb_singleton_class(marshal_klass), "_load_utf8_", "load");
  DefineModuleFunction(marshal_klass, "load", marshal_load_utf8);

  DefineModuleFunction(rb_mKernel, "rgss_main", rgss_main);
  DefineModuleFunction(rb_mKernel, "rgss_stop", rgss_stop);
  DefineModuleFunction(rb_mKernel, "load_data", load_data);
  DefineModuleFunction(rb_mKernel, "save_data", save_data);

  rb_protect(
      [](VALUE version) -> VALUE {
        InitLegacyRubyCompat(NUM2INT(version));
        return Qnil;
      },
      INT2NUM(config.game.rgss), &error_state_);
  if (error_state_) {
    exception_state.Throw(urge::ExceptionState::kRGSSError,
                          "failed to initialize Ruby compatibility.");
    return;
  }

  InitBindings();

  // RGSS1/2/3 manuals specify default Font sizes of 22/20/24 respectively.
  // Set this for each game session before scripts can construct any fonts;
  // subsequent Font.default_size assignments retain their normal behavior.
  urge::Font::Attr_DefaultSize(config.xp() ? 22 : config.vx() ? 20 : 24);
  // Outline is an RGSS3 default; only RGSS2 enables shadow by default.
  urge::Font::Attr_DefaultOutline(!config.xp() && !config.vx());
  urge::Font::Attr_DefaultShadow(config.vx());

  auto tilemap_klass = rb_const_get(
      rb_cObject, rb_intern(config.xp() ? "TilemapXP" : "TilemapVX"));
  auto window_klass = rb_const_get(
      rb_cObject, rb_intern(config.xp() ? "WindowXP" : "WindowVX"));

  rb_const_set(rb_cObject, rb_intern("Tilemap"), tilemap_klass);
  rb_const_set(rb_cObject, rb_intern("Window"), window_klass);

  rb_const_set(rb_cObject, rb_intern("RGSS_VERSION"),
               LONG2NUM(config.game.rgss));

  const char* rpg_source = config.xp()   ? rpg_rgss1
                           : config.vx() ? rpg_rgss2
                                         : rpg_rgss3;
  rb_eval_string_protect(rpg_source, &error_state_);
  if (error_state_) {
    exception_state.Throw(urge::ExceptionState::kRGSSError,
                          "failed to load RPG database.");
    return;
  }

  VALUE scripts = RGSSLoadData(exception_state, config.game.scripts.c_str());
  if (exception_state.HadException())
    return;
  if (!RB_TYPE_P(scripts, T_ARRAY)) {
    exception_state.Throw(urge::ExceptionState::kRGSSError,
                          "invalid scripts file.");
    return;
  }

  z_stream stream{};
  std::vector<uint8_t> buffer;
  buffer.reserve(64 * 1024);
  std::array<uint8_t, 64 * 1024> chunk;  // 固定输出块
  int ret = inflateInit(&stream);
  if (ret != Z_OK) {
    exception_state.Throw(urge::ExceptionState::kRGSSError,
                          "inflateInit failed");
    return;
  }
  for (long i = 0; i < RARRAY_LEN(scripts); ++i) {
    VALUE script = rb_ary_entry(scripts, i);
    if (!RB_TYPE_P(script, T_ARRAY) || RARRAY_LEN(script) < 3)
      continue;

    VALUE compressed = rb_ary_entry(script, 2);
    if (!RB_TYPE_P(compressed, T_STRING))
      continue;

    stream.next_in = reinterpret_cast<Bytef*>(RSTRING_PTR(compressed));
    stream.avail_in = static_cast<uInt>(RSTRING_LEN(compressed));
    while (true) {
      stream.next_out = chunk.data();
      stream.avail_out = static_cast<uInt>(chunk.size());
      ret = inflate(&stream, Z_NO_FLUSH);
      size_t produced = chunk.size() - stream.avail_out;
      buffer.insert(buffer.end(), chunk.data(), chunk.data() + produced);
      if (ret == Z_STREAM_END)
        break;
      if (ret != Z_OK) {
        inflateEnd(&stream);
        exception_state.Throw(urge::ExceptionState::kRGSSError,
                              "failed to decompress script");
        return;
      }
    }
    VALUE script_str =
        rb_str_new(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    script_str = TagUTF8IfValid(script_str);
    rb_ary_store(script, 2, script_str);
    buffer.clear();
    inflateReset(&stream);
  }
  inflateEnd(&stream);
  rb_gv_set("$RGSS_SCRIPTS", scripts);
}

#if !defined(URGE_RUNNER_POLL)

void BindingMain::RunOnLoopStack() {
  InitializeInterpreter(*g_init_exception);
  g_init_exception = nullptr;
  g_loop.initialized = true;
  script_loop::YieldToHost();

  if (g_loop.command == LoopState::Command::kRun) {
    g_loop.command = LoopState::Command::kNone;
    RunScripts();
    g_loop.finished = true;
    script_loop::YieldToHost();
  }

  if (g_loop.command == LoopState::Command::kCleanup) {
    g_loop.command = LoopState::Command::kNone;
    ruby_cleanup(error_state_);
    g_loop.cleaned_up = true;
    script_loop::YieldToHost();
  }
}

void BindingMain::LoopEntry(void* arg) {
  static_cast<BindingMain*>(arg)->RunOnLoopStack();
}

#endif

#if defined(URGE_RUNNER_POLL)

BindingMain::BindingMain(urge::ExceptionState& exception_state) {
  InitializeInterpreter(exception_state);
  if (!exception_state.HadException())
    g_loop.initialized = true;
}

BindingMain::Tick BindingMain::Run() {
  if (!g_loop.initialized)
    return Tick::kFailed;

  RunScripts();
  g_loop.finished = true;

  if (g_loop.failed && !g_loop.exited)
    return Tick::kFailed;
  return Tick::kFinished;
}

BindingMain::~BindingMain() {
  if (auto* graphics = urge::Graphics::TryGet()) {
    graphics->SetFrameCallback(nullptr);
    graphics->SetPresentCallback(nullptr);
  }

  if (g_loop.cleaned_up)
    return;

  g_loop.cleaned_up = true;
  ruby_cleanup(error_state_);
}

#else

BindingMain::BindingMain(urge::ExceptionState& exception_state) {
  if (!script_loop::Start(&BindingMain::LoopEntry, this)) {
    exception_state.Throw(urge::ExceptionState::kRGSSError,
                          "failed to allocate the script stack.");
    return;
  }

  g_init_exception = &exception_state;
  script_loop::Resume();
  g_init_exception = nullptr;

  if (!exception_state.HadException()) {
    g_loop.command = LoopState::Command::kRun;
    g_loop.last_tick = SDL_GetPerformanceCounter();
    urge::Graphics::Get().SetPresentCallback(&PresentPacer);
  }
}

BindingMain::~BindingMain() {
  if (auto* graphics = urge::Graphics::TryGet()) {
    graphics->SetFrameCallback(nullptr);
    graphics->SetPresentCallback(nullptr);
  }

  if (!script_loop::Started())
    return;

  if (!g_loop.initialized || g_loop.finished) {
    g_loop.command = LoopState::Command::kCleanup;
    while (!g_loop.cleaned_up)
      script_loop::Resume();
  }

  script_loop::Finish();
}

#endif

#if !defined(URGE_RUNNER_POLL)

namespace {

BindingMain::Tick OutcomeOfFinishedLoop() {
  if (g_loop.failed && !g_loop.exited)
    return BindingMain::Tick::kFailed;
  return BindingMain::Tick::kFinished;
}

}

BindingMain::Tick BindingMain::IterateMainLoop() {
  if (g_loop.finished)
    return OutcomeOfFinishedLoop();

  // An unfocused window with background running off leaves the script
  // suspended: the last presented frame stays on screen and the audio device
  // is paused, while SDL keeps delivering the events that bring the focus
  // back. Drain the host's queue while the script is paused and let a quit
  // resume the script so its ensure blocks can run.
  auto& graphics = urge::Graphics::Get();
  if (graphics.UpdateBackgroundState()) {
    if (!graphics.ProcessBackgroundEvents())
      return Tick::kContinue;
    script_loop::Resume();
    return g_loop.finished ? OutcomeOfFinishedLoop() : Tick::kContinue;
  }

  const uint64_t now = SDL_GetPerformanceCounter();
  const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
  const double delta = static_cast<double>(now - g_loop.last_tick) / freq;
  g_loop.last_tick = now;

  const int32_t rate = std::max(urge::Graphics::Get().frame_rate(), 1);
  const double period = 1.0 / static_cast<double>(rate);

  if (urge::Graphics::Get().ConsumeFrameReset() || delta > period * 2) {
    g_loop.smooth = 1.0;
    g_loop.elapsed = 0.0;
  }

  int32_t repeat = FramesDue(delta / period);

  if (!urge::Graphics::Get().frame_skip() && repeat > 1)
    repeat = 1;

  for (int32_t i = 0; i < repeat && !g_loop.finished; ++i)
    script_loop::Resume();

  if (g_loop.finished)
    return OutcomeOfFinishedLoop();

  return Tick::kContinue;
}

#endif

const std::string& BindingMain::ErrorMessage() const {
  return g_loop.message;
}

}
