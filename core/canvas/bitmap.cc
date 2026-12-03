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

#include "core/canvas/bitmap.h"

#include "core/common/logger.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "SDL3_image/SDL_image.h"
#include "glm/ext/matrix_clip_space.hpp"

#include "core/canvas/bitmap_queue.h"
#include "core/graphics/gpu.h"
#include "core/render/gpu_utils.h"
#include "core/render/pipeline.h"
#include "core/render/render_stats.h"
#include "core/system/filesystem.h"

namespace urge {

static const SDL_PixelFormat kInternalPixelFormat = SDL_PIXELFORMAT_ABGR8888;

namespace {

constexpr std::int64_t kMaxSnapshotPixels = 1 << 20;

glm::vec4 PremultiplyColor(const glm::vec4& color) {
  glm::vec4 result = color / 255.0f;
  result.r *= result.a;
  result.g *= result.a;
  result.b *= result.a;
  return result;
}

glm::vec4 UnpremultiplyColor(const std::uint8_t pixel[4]) {
  const float alpha = static_cast<float>(pixel[3]);
  if (alpha <= 0.0f)
    return glm::vec4(0.0f);

  return glm::vec4(
      std::min(255.0f, static_cast<float>(pixel[0]) * 255.0f / alpha),
      std::min(255.0f, static_cast<float>(pixel[1]) * 255.0f / alpha),
      std::min(255.0f, static_cast<float>(pixel[2]) * 255.0f / alpha), alpha);
}

glm::vec4 PremultiplyOpacity(int32_t opacity) {
  const float value =
      std::clamp(static_cast<float>(opacity) / 255.0f, 0.0f, 1.0f);
  return glm::vec4(value, value, value, value);
}

void UnpremultiplyPixelRow(std::uint8_t* pixels, int32_t width) {
  for (int32_t x = 0; x < width; ++x, pixels += 4) {
    const std::uint32_t alpha = pixels[3];

    if (alpha == 0) {
      pixels[0] = 0;
      pixels[1] = 0;
      pixels[2] = 0;
    } else if (alpha != 0xFF) {
      for (std::size_t channel = 0; channel < 3; ++channel) {
        const std::uint32_t value =
            (static_cast<std::uint32_t>(pixels[channel]) * 255 + alpha / 2) /
            alpha;
        pixels[channel] = static_cast<std::uint8_t>(std::min(255u, value));
      }
    }
  }
}

RefPtr<GPUSampler> MakeDefaultSampler() {
  wgpu::SamplerDescriptor sampler_desc;
  sampler_desc.addressModeU = wgpu::AddressMode::ClampToEdge;
  sampler_desc.addressModeV = wgpu::AddressMode::ClampToEdge;
  sampler_desc.addressModeW = wgpu::AddressMode::ClampToEdge;
  sampler_desc.magFilter = wgpu::FilterMode::Nearest;
  sampler_desc.minFilter = wgpu::FilterMode::Nearest;
  return MakeRefCounted<GPUSampler>(g_device.CreateSampler(&sampler_desc));
}

std::vector<std::uint8_t> ReadTextureRegion(wgpu::Texture texture,
                                            int32_t x,
                                            int32_t y,
                                            int32_t width,
                                            int32_t height) {
  if (width <= 0 || height <= 0)
    return {};

  auto& gpu = GPUDevice::Get();

  constexpr std::uint32_t kPixelSize = 4;
  constexpr std::uint32_t kRowAlignment = 256;

  const std::uint32_t pixel_pitch =
      static_cast<std::uint32_t>(width) * kPixelSize;
  const std::uint32_t row_pitch =
      (pixel_pitch + kRowAlignment - 1) / kRowAlignment * kRowAlignment;
  const std::size_t byte_size = static_cast<std::size_t>(row_pitch) * height;

  wgpu::BufferDescriptor buffer_desc;
  buffer_desc.size = byte_size;
  buffer_desc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
  auto staging = gpu.device().CreateBuffer(&buffer_desc);

  wgpu::TexelCopyTextureInfo source;
  source.texture = texture;
  source.aspect = wgpu::TextureAspect::All;
  source.origin.x = static_cast<std::uint32_t>(x);
  source.origin.y = static_cast<std::uint32_t>(y);

  wgpu::TexelCopyBufferInfo destination;
  destination.buffer = staging;
  destination.layout.bytesPerRow = row_pitch;
  destination.layout.rowsPerImage = static_cast<std::uint32_t>(height);

  wgpu::Extent3D copy_size;
  copy_size.width = static_cast<std::uint32_t>(width);
  copy_size.height = static_cast<std::uint32_t>(height);

  auto encoder = gpu.device().CreateCommandEncoder(nullptr);
  encoder.CopyTextureToBuffer(&source, &destination, &copy_size);

  auto command = encoder.Finish(nullptr);
  CountSubmit(false);
  gpu.queue().Submit(1, &command);

  const auto future = staging.MapAsync(
      wgpu::MapMode::Read, 0, byte_size, wgpu::CallbackMode::WaitAnyOnly,
      [](wgpu::MapAsyncStatus, wgpu::StringView) {});
  if (!gpu.WaitAny(future))
    return {};

  const auto* mapped_range = static_cast<const std::uint8_t*>(
      staging.GetConstMappedRange(0, byte_size));
  if (!mapped_range)
    return {};
  std::vector<std::uint8_t> pixels(static_cast<std::size_t>(pixel_pitch) *
                                   height);
  for (int32_t row = 0; row < height; ++row)
    std::memcpy(pixels.data() + static_cast<std::size_t>(row) * pixel_pitch,
                mapped_range + static_cast<std::size_t>(row) * row_pitch,
                pixel_pitch);

  staging.Unmap();
  return pixels;
}

}

Bitmap::Bitmap(URGE_EXCEPT, std::string filename)
    : font_(MakeRefCounted<Font>()) {
  SDL_Surface* image = nullptr;

  IOService::Get().OpenRead(exception_state, filename,
                            [&](SDL_IOStream* stream, const std::string& ext) {
                              image =
                                  IMG_LoadTyped_IO(stream, true, ext.c_str());
                              return !!image;
                            });

  if (exception_state.HadException() || !image)
    return;

  if (image->format != kInternalPixelFormat) {
    auto* converted_image = SDL_ConvertSurface(image, kInternalPixelFormat);
    SDL_DestroySurface(image);
    image = converted_image;
    if (!image) {
      exception_state.Throw(ExceptionState::kRGSSError,
                            "could not convert bitmap '{}': {}", filename,
                            SDL_GetError());
      return;
    }
  }

  if (!CreateResources(exception_state, {image->w, image->h})) {
    SDL_DestroySurface(image);
    return;
  }
  UploadSurface(image);
}

Bitmap::Bitmap(URGE_EXCEPT, int32_t width, int32_t height)
    : font_(MakeRefCounted<Font>()) {
  if (CreateResources(exception_state, {width, height}))
    ClearToTransparent();
}

Bitmap::Bitmap(URGE_EXCEPT, RefPtr<Bitmap> other)
    : Bitmap(exception_state, other->size().x, other->size().y) {
  if (exception_state.HadException() || !other->Guard(exception_state))
    return;
  font_ = MakeRefCounted<Font>(other->font_);
  AcquireHandle();

  auto encoder = g_device.CreateCommandEncoder(nullptr);

  wgpu::TexelCopyTextureInfo source, destination;
  source.texture = other->texture();
  destination.texture = texture();

  wgpu::Extent3D copy_size;
  copy_size.width = other->size().x;
  copy_size.height = other->size().y;

  encoder.CopyTextureToTexture(&source, &destination, &copy_size);

  auto command = encoder.Finish(nullptr);
  CountSubmit(false);
  g_queue.Submit(1, &command);

  if (other->sampler_resource_) {
    sampler_resource_ = other->sampler_resource_;
    sampler_ = sampler_resource_->handle();
    CreateGroup();
  }
}

RefPtr<Bitmap> Bitmap::FromSurface(URGE_EXCEPT, SDL_Surface* surface) {
  if (!surface)
    return nullptr;

  if (surface->format != kInternalPixelFormat) {
    SDL_Surface* converted = SDL_ConvertSurface(surface, kInternalPixelFormat);
    SDL_DestroySurface(surface);
    surface = converted;
    if (!surface) {
      exception_state.Throw(ExceptionState::kRGSSError,
                            "could not convert bitmap surface: {}",
                            SDL_GetError());
      return nullptr;
    }
  }

  auto bitmap = MakeRefCounted<Bitmap>(exception_state, surface->w, surface->h);
  if (exception_state.HadException()) {
    SDL_DestroySurface(surface);
    return nullptr;
  }
  // UploadSurface consumes the surface, including its final destruction.
  bitmap->UploadSurface(surface);
  return bitmap;
}

Bitmap::~Bitmap() {
  Disposable::Dispose();
}

void Bitmap::AcquireHandle() {
  if (BitmapQueue* queue = BitmapQueue::TryGet())
    queue->Flush();
}

int32_t Bitmap::Width() {
  return size_.x;
}

int32_t Bitmap::Height() {
  return size_.y;
}

wgpu::Sampler Bitmap::sampler() {
  AcquireHandle();
  return sampler_;
}

RefPtr<Rect> Bitmap::GetRect() {
  return MakeRefCounted<Rect>(0, 0, size_.x, size_.y);
}

void Bitmap::Blt(URGE_EXCEPT,
                 int32_t x,
                 int32_t y,
                 RefPtr<Bitmap> src_bitmap,
                 RefPtr<Rect> src_rect,
                 int32_t opacity,
                 int32_t blend_type) {
  if (!Disposable::Guard(exception_state))
    return;

  StretchBlt(
      exception_state,
      MakeRefCounted<Rect>(x, y, src_rect->data.width, src_rect->data.height),
      src_bitmap, src_rect, opacity, blend_type);
}

void Bitmap::StretchBlt(URGE_EXCEPT,
                        RefPtr<Rect> dst_rect,
                        RefPtr<Bitmap> src_bitmap,
                        RefPtr<Rect> src_rect,
                        int32_t opacity,
                        int32_t blend_type) {
  if (!Disposable::Guard(exception_state))
    return;

  // RGSS blits leave the destination unchanged for a disposed source.
  if (!Disposable::Check(src_bitmap))
    return;

  blend_type =
      std::clamp(blend_type, static_cast<int32_t>(BLEND_NONE),
                 static_cast<int32_t>(BLEND_SUBTRACT));

  if (src_bitmap.get() != this) {
    BitmapDraw draw;
    draw.target = this;
    draw.source = src_bitmap;
    draw.rect = RectF(dst_rect->data);
    draw.texcoord = MakeNorm(src_rect->data, src_bitmap->size_);
    draw.blend_type = blend_type;
    draw.colors[0] = draw.colors[1] = draw.colors[2] = draw.colors[3] =
        glm::vec4(opacity / 255.0f);

    BitmapQueue::Get().Push(std::move(draw));
  }
}

void Bitmap::MaskBlt(URGE_EXCEPT,
                     RefPtr<Rect> dst_rect,
                     RefPtr<Bitmap> src_bitmap,
                     RefPtr<Rect> src_rect,
                     RefPtr<Bitmap> mask,
                     int32_t blend_type) {
  if (!Disposable::Guard(exception_state))
    return;

  if (!Disposable::Check(src_bitmap) || !Disposable::Check(mask)) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "disposed source or mask bitmap");
    return;
  }

  blend_type =
      std::clamp(blend_type, static_cast<int32_t>(BLEND_NONE),
                 static_cast<int32_t>(BLEND_SUBTRACT));

  if (src_bitmap.get() != this && mask.get() != this) {
    BitmapDraw draw;
    draw.kind = BitmapDraw::Kind::kTextureMask;
    draw.target = this;
    draw.source = src_bitmap;
    draw.mask = mask;
    draw.rect = RectF(dst_rect->data);
    draw.texcoord = MakeNorm(src_rect->data, src_bitmap->size_);
    draw.blend_type = blend_type;

    BitmapQueue::Get().Push(std::move(draw));
  }
}

void Bitmap::FillRect(URGE_EXCEPT,
                      int32_t x,
                      int32_t y,
                      int32_t width,
                      int32_t height,
                      RefPtr<Color> color) {
  if (!Disposable::Guard(exception_state))
    return;

  GradientFillRect(exception_state, x, y, width, height, color, color);
}

void Bitmap::FillRect(URGE_EXCEPT, RefPtr<Rect> rect, RefPtr<Color> color) {
  if (!Disposable::Guard(exception_state))
    return;

  FillRect(exception_state, rect->data.x, rect->data.y, rect->data.width,
           rect->data.height, color);
}

void Bitmap::GradientFillRect(URGE_EXCEPT,
                              int32_t x,
                              int32_t y,
                              int32_t width,
                              int32_t height,
                              RefPtr<Color> color1,
                              RefPtr<Color> color2,
                              bool vertical) {
  if (!Disposable::Guard(exception_state))
    return;

  const glm::vec4 color1_norm = PremultiplyColor(color1->data);
  const glm::vec4 color2_norm = PremultiplyColor(color2->data);

  BitmapDraw draw;
  draw.kind = BitmapDraw::Kind::kColor;
  draw.target = this;
  draw.rect = RectF(RectI(x, y, width, height));
  draw.colors[0] = color1_norm;
  draw.colors[1] = vertical ? color1_norm : color2_norm;
  draw.colors[2] = vertical ? color2_norm : color1_norm;
  draw.colors[3] = color2_norm;

  BitmapQueue::Get().Push(std::move(draw));
}

void Bitmap::GradientFillRect(URGE_EXCEPT,
                              RefPtr<Rect> rect,
                              RefPtr<Color> color1,
                              RefPtr<Color> color2,
                              bool vertical) {
  if (!Disposable::Guard(exception_state))
    return;

  GradientFillRect(exception_state, rect->data.x, rect->data.y,
                   rect->data.width, rect->data.height, color1, color2,
                   vertical);
}

void Bitmap::Clear(URGE_EXCEPT) {
  if (!Disposable::Guard(exception_state))
    return;

  ClearRect(exception_state, 0, 0, size_.x, size_.y);
}

void Bitmap::ClearRect(URGE_EXCEPT,
                       int32_t x,
                       int32_t y,
                       int32_t width,
                       int32_t height) {
  if (!Disposable::Guard(exception_state))
    return;

  FillRect(exception_state, x, y, width, height, MakeRefCounted<Color>());
}

void Bitmap::ClearRect(URGE_EXCEPT, RefPtr<Rect> rect) {
  if (!Disposable::Guard(exception_state))
    return;

  ClearRect(exception_state, rect->data.x, rect->data.y, rect->data.width,
            rect->data.height);
}

RefPtr<Color> Bitmap::GetPixel(URGE_EXCEPT, int32_t x, int32_t y) {
  if (!Disposable::Guard(exception_state))
    return {};

  if (x < 0 || y < 0 || x >= size_.x || y >= size_.y)
    return MakeRefCounted<Color>();

  AcquireHandle();

  if (read_serial_ != content_serial_) {
    const bool promote = probe_serial_ == content_serial_;
    const std::int64_t area =
        static_cast<std::int64_t>(size_.x) * static_cast<std::int64_t>(size_.y);

    if (promote && area > 0 && area <= kMaxSnapshotPixels) {
      read_pixels_ = ReadTextureRegion(texture_, 0, 0, size_.x, size_.y);
      read_serial_ = content_serial_;
      read_snapshot_ = true;
    } else {
      read_pixels_ = ReadTextureRegion(texture_, x, y, 1, 1);
      probe_serial_ = content_serial_;
      read_snapshot_ = false;
    }
    memory_usage_.Set(OwnedResourceBytes());
  }

  if (read_pixels_.empty()) {
    read_serial_ = probe_serial_ = 0;
    exception_state.Throw(ExceptionState::kGPUError, "bitmap readback failed");
    return {};
  }
  const std::uint8_t* pixel = read_pixels_.data();
  if (read_snapshot_) {
    const std::size_t offset =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(x)) *
        4;
    if (offset + 4 > read_pixels_.size())
      return MakeRefCounted<Color>();
    pixel += offset;
  }

  const glm::vec4 color = UnpremultiplyColor(pixel);
  return MakeRefCounted<Color>(color.r, color.g, color.b, color.a);
}

void Bitmap::SetPixel(URGE_EXCEPT, int32_t x, int32_t y, RefPtr<Color> color) {
  GradientFillRect(exception_state, x, y, 1, 1, color, color);
}

void Bitmap::HueChange(URGE_EXCEPT, int32_t hue) {
  if (!Disposable::Guard(exception_state))
    return;

  hue %= 360;
  if (hue < 0)
    hue += 360;
  if (hue == 0)
    return;

  BitmapQueue::Get().ApplyHue(*this, static_cast<float>(hue) / 360.0f);
}

void Bitmap::Blur(URGE_EXCEPT) {
  if (!Disposable::Guard(exception_state))
    return;

  BitmapQueue::Get().ApplyBlur(*this);
}

void Bitmap::RadialBlur(URGE_EXCEPT, int32_t angle, int32_t division) {
  if (!Disposable::Guard(exception_state))
    return;

  angle = std::clamp(angle, 0, 359);
  division = std::clamp(division, 2, 100);
  if (angle == 0)
    return;

  BitmapQueue::Get().ApplyRadialBlur(*this, static_cast<float>(angle),
                                     static_cast<float>(division));
}

void Bitmap::DrawText(URGE_EXCEPT,
                      int32_t x,
                      int32_t y,
                      int32_t width,
                      int32_t height,
                      std::string str,
                      int32_t align) {
  if (!Disposable::Guard(exception_state))
    return;

  if (!font_ || str.empty())
    return;

  if (width <= 0 || height <= 0)
    return;

  FontRenderer::Draw(*this, *font_, RectI(x, y, width, height), str, align);
}

void Bitmap::DrawText(URGE_EXCEPT,
                      RefPtr<Rect> rect,
                      std::string str,
                      int32_t align) {
  if (!Disposable::Guard(exception_state))
    return;

  DrawText(exception_state, rect->data.x, rect->data.y, rect->data.width,
           rect->data.height, str, align);
}

RefPtr<Rect> Bitmap::TextSize(URGE_EXCEPT, std::string str) {
  if (!Disposable::Guard(exception_state))
    return {};

  if (!font_)
    return MakeRefCounted<Rect>();

  int32_t width = 0, height = 0;
  if (!font_->MeasureText(str, &width, &height))
    return MakeRefCounted<Rect>();

  return MakeRefCounted<Rect>(0, 0, width, height);
}

RefPtr<Image> Bitmap::ToImage(URGE_EXCEPT) {
  if (!Disposable::Guard(exception_state))
    return {};

  AcquireHandle();

  const std::vector<std::uint8_t> pixels =
      ReadTextureRegion(texture_, 0, 0, size_.x, size_.y);
  if (pixels.empty()) {
    exception_state.Throw(ExceptionState::kGPUError, "bitmap readback failed");
    return {};
  }

  auto* data = SDL_CreateSurface(size_.x, size_.y, kInternalPixelFormat);
  if (!data) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "could not allocate bitmap image: {}", SDL_GetError());
    return {};
  }
  auto* target = static_cast<std::uint8_t*>(data->pixels);
  const std::size_t pixel_pitch = static_cast<std::size_t>(size_.x) * 4;
  for (int32_t y = 0; y < size_.y; ++y) {
    std::uint8_t* row = target + static_cast<std::size_t>(y) * data->pitch;
    std::memcpy(row, pixels.data() + static_cast<std::size_t>(y) * pixel_pitch,
                pixel_pitch);
    UnpremultiplyPixelRow(row, size_.x);
  }

  return MakeRefCounted<Image>(data);
}

void Bitmap::UpdateWithImage(URGE_EXCEPT, RefPtr<Image> image) {
  if (!Disposable::Guard(exception_state))
    return;

  auto* data = image->image();
  if (data->w != size_.x || data->h != size_.y) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "image data size mismatch bitmap size.");
    return;
  }
  AcquireHandle();

  std::vector<std::uint8_t> pixels(static_cast<std::size_t>(data->pitch) *
                                   data->h);
  SDL_PremultiplyAlpha(data->w, data->h, data->format, data->pixels,
                       data->pitch, data->format, pixels.data(), data->pitch,
                       false);

  wgpu::TexelCopyTextureInfo destination;
  destination.texture = texture_;

  wgpu::TexelCopyBufferLayout buffer_layout;
  buffer_layout.bytesPerRow = data->pitch;
  buffer_layout.rowsPerImage = data->h;

  wgpu::Extent3D target_size;
  target_size.width = data->w;
  target_size.height = data->h;

  g_queue.WriteTexture(&destination, pixels.data(), data->pitch * data->h,
                       &buffer_layout, &target_size);

  TouchContent();
}

void Bitmap::UpdateWithPixels(URGE_EXCEPT,
                              const void* pixels,
                              uint32_t bytes_per_row) {
  if (!Disposable::Guard(exception_state))
    return;

  if (!pixels || bytes_per_row < static_cast<uint32_t>(size_.x) * 4) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "invalid pixel data for the bitmap.");
    return;
  }
  AcquireHandle();

  wgpu::TexelCopyTextureInfo destination;
  destination.texture = texture_;

  wgpu::TexelCopyBufferLayout buffer_layout;
  buffer_layout.bytesPerRow = bytes_per_row;
  buffer_layout.rowsPerImage = static_cast<uint32_t>(size_.y);

  wgpu::Extent3D target_size;
  target_size.width = static_cast<uint32_t>(size_.x);
  target_size.height = static_cast<uint32_t>(size_.y);

  g_queue.WriteTexture(&destination, pixels,
                       static_cast<size_t>(bytes_per_row) * size_.y,
                       &buffer_layout, &target_size);

  TouchContent();
}

RefPtr<Bitmap> Bitmap::FromImage(URGE_EXCEPT, RefPtr<Image> image) {
  auto result = MakeRefCounted<Bitmap>(exception_state, image->Width(),
                                       image->Height());
  if (exception_state.HadException())
    return nullptr;
  result->UpdateWithImage(exception_state, image);
  return result;
}

ATTR_DEF(Bitmap, RefPtr<Font>, Font) {
  if (value) {
    font_ = MakeRefCounted<Font>(*value);
    return std::nullopt;
  } else {
    return font_;
  }
}

ATTR_DEF(Bitmap, RefPtr<GPUSampler>, Sampler) {
  if (value.has_value()) {
    sampler_resource_ = *value ? *value : MakeDefaultSampler();
    sampler_ = sampler_resource_->handle();
    CreateGroup();
    return std::nullopt;
  }
  return sampler_resource_;
}

wgpu::RenderPassEncoder Bitmap::BeginRendering(wgpu::CommandEncoder encoder,
                                               std::optional<glm::vec4> clear,
                                               bool clear_depth) {
  wgpu::RenderPassColorAttachment color_attachment = {
      .view = texture_view_,
      .loadOp = wgpu::LoadOp::Load,
      .storeOp = wgpu::StoreOp::Store,
  };

  if (clear) {
    color_attachment.loadOp = wgpu::LoadOp::Clear;
    color_attachment.clearValue = wgpu::Color{
        .r = clear->r,
        .g = clear->g,
        .b = clear->b,
        .a = clear->a,
    };
  }

  wgpu::RenderPassDepthStencilAttachment depth_stencil_attachment = {
      .view = depth_stencil_view_,
      .depthLoadOp = clear_depth ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load,
      .depthStoreOp = wgpu::StoreOp::Store,
      .depthClearValue = 1.0f,
      .stencilLoadOp = clear_depth ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load,
      .stencilStoreOp = wgpu::StoreOp::Store,
      .stencilClearValue = 0,
  };
  wgpu::RenderPassDescriptor pass_desc = {
      .colorAttachmentCount = 1,
      .colorAttachments = &color_attachment,
      .depthStencilAttachment = &depth_stencil_attachment,
  };
  return encoder.BeginRenderPass(&pass_desc);
}

std::uint64_t Bitmap::OwnedResourceBytes() const {
  const std::uint64_t texture_bytes =
      static_cast<std::uint64_t>(size_.x) * size_.y * 4;
  // Logical payload sizes, not the driver's physical allocation. External GPU
  // wrappers retain their own handles after this Bitmap releases ownership.
  return (texture_ ? texture_bytes : 0) +
         (depth_stencil_ ? texture_bytes : 0) + read_pixels_.capacity();
}

void Bitmap::DisposeObject() {
  // Pending draws still access this Bitmap's handles. Submit them before
  // dropping ownership; command buffers and external wrappers keep their own
  // GPU references, so explicitly destroying a texture here would be unsafe.
  AcquireHandle();
  texture_group_ = nullptr;
  scene_group_ = nullptr;
  object_group_ = nullptr;
  texture_view_ = nullptr;
  depth_stencil_view_ = nullptr;
  texture_ = nullptr;
  depth_stencil_ = nullptr;
  scene_uniform_ = nullptr;
  object_uniform_ = nullptr;
  sampler_ = nullptr;
  sampler_resource_.reset();
  std::vector<std::uint8_t>().swap(read_pixels_);
  memory_usage_.Set(0);
  read_serial_ = probe_serial_ = 0;
  read_snapshot_ = false;
}

RefPtr<GPUTextureView> Bitmap::GetTextureView() {
  if (IsDisposed())
    return nullptr;
  AcquireHandle();
  return MakeRefCounted<GPUTextureView>(texture_view_);
}

RefPtr<GPUTexture> Bitmap::GetTexture() {
  if (IsDisposed())
    return nullptr;
  AcquireHandle();
  return MakeRefCounted<GPUTexture>(texture_);
}

RefPtr<GPUTextureView> Bitmap::GetDepthStencilView() {
  if (IsDisposed())
    return nullptr;
  AcquireHandle();
  return MakeRefCounted<GPUTextureView>(depth_stencil_view_);
}

bool Bitmap::CreateResources(URGE_EXCEPT, const glm::ivec2& size) {
  if (exception_state.HadException())
    return false;
  size_ = glm::ivec2(std::max(size.x, 1), std::max(size.y, 1));
  if (size_.x != size.x || size_.y != size.y)
    LOGGER_ERROR("[Bitmap] {}x{} is not a valid size; using {}x{}", size.x,
                 size.y, size_.x, size_.y);

  const auto limit = GPUDevice::Get().max_texture_dimension_2d();
  if (static_cast<uint32_t>(size_.x) > limit ||
      static_cast<uint32_t>(size_.y) > limit) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "bitmap size {}x{} exceeds GPU texture limit {}x{}.",
                          size_.x, size_.y, limit, limit);
    return false;
  }

  wgpu::TextureDescriptor texture_desc;
  texture_desc.usage = wgpu::TextureUsage::RenderAttachment |
                       wgpu::TextureUsage::TextureBinding |
                       wgpu::TextureUsage::CopySrc |
                       wgpu::TextureUsage::CopyDst;
  texture_desc.dimension = wgpu::TextureDimension::e2D;
  texture_desc.size.width = size_.x;
  texture_desc.size.height = size_.y;
  texture_desc.format = wgpu::TextureFormat::RGBA8Unorm;
  texture_ = g_device.CreateTexture(&texture_desc);
  texture_view_ = texture_.CreateView(nullptr);

  wgpu::TextureDescriptor depth_stencil_desc;
  depth_stencil_desc.usage = wgpu::TextureUsage::RenderAttachment;
  depth_stencil_desc.dimension = wgpu::TextureDimension::e2D;
  depth_stencil_desc.size.width = size_.x;
  depth_stencil_desc.size.height = size_.y;
  depth_stencil_desc.format = wgpu::TextureFormat::Depth24PlusStencil8;
  depth_stencil_ = g_device.CreateTexture(&depth_stencil_desc);
  depth_stencil_view_ = depth_stencil_.CreateView(nullptr);

  SceneData scene_uniform = {};

  scene_uniform.view_proj_mat = glm::ortho(0.0f, static_cast<float>(size_.x),
                                           static_cast<float>(size_.y), 0.0f);
  ObjectData object_uniform = {};
  object_uniform.model_mat = glm::mat4x4(1.0f);

  wgpu::BufferDescriptor uniform_desc;
  uniform_desc.mappedAtCreation = true;
  uniform_desc.usage = wgpu::BufferUsage::Uniform;
  uniform_desc.size = sizeof(scene_uniform);
  scene_uniform_ = g_device.CreateBuffer(&uniform_desc);
  uniform_desc.size = sizeof(object_uniform);
  object_uniform_ = g_device.CreateBuffer(&uniform_desc);

  std::memcpy(scene_uniform_.GetMappedRange(0, WGPU_WHOLE_MAP_SIZE),
              &scene_uniform, sizeof(scene_uniform));
  scene_uniform_.Unmap();
  std::memcpy(object_uniform_.GetMappedRange(0, WGPU_WHOLE_MAP_SIZE),
              &object_uniform, sizeof(object_uniform));
  object_uniform_.Unmap();

  sampler_resource_ = MakeDefaultSampler();
  sampler_ = sampler_resource_->handle();

  CreateGroup();
  memory_usage_.Set(OwnedResourceBytes());
  return true;
}

void Bitmap::UploadSurface(SDL_Surface* data) {
  SDL_PremultiplySurfaceAlpha(data, false);

  wgpu::TexelCopyTextureInfo destination;
  destination.texture = texture_;

  wgpu::TexelCopyBufferLayout buffer_layout;
  buffer_layout.bytesPerRow = data->pitch;
  buffer_layout.rowsPerImage = data->h;

  wgpu::Extent3D target_size;
  target_size.width = data->w;
  target_size.height = data->h;

  g_queue.WriteTexture(&destination, data->pixels, data->pitch * data->h,
                       &buffer_layout, &target_size);

  TouchContent();
  SDL_DestroySurface(data);
}

void Bitmap::ClearToTransparent() {
  auto encoder = g_device.CreateCommandEncoder(nullptr);
  auto pass = BeginRendering(encoder, glm::vec4(0.0f));
  pass.End();

  auto command = encoder.Finish(nullptr);
  CountSubmit(false);
  g_queue.Submit(1, &command);

  TouchContent();
}

void Bitmap::CreateGroup() {
  auto pipeline = ShaderSet::Get().state.bitmap.texture_pma;

  scene_group_ = util::CreateBindGroup(pipeline.GetBindGroupLayout(0),
                                       {{0, util::BufferSet(scene_uniform_)}});
  object_group_ = util::CreateBindGroup(
      pipeline.GetBindGroupLayout(1), {{0, util::BufferSet(object_uniform_)}});
  texture_group_ = util::CreateBindGroup(
      pipeline.GetBindGroupLayout(2), {{0, util::TextureViewSet(texture_view_)},
                                       {1, util::SamplerSet(sampler_)}});
}

}
