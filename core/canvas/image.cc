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

#include "core/canvas/image.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

#include "SDL3_image/SDL_image.h"

#include "core/common/exception.h"
#include "core/system/filesystem.h"

namespace urge {

namespace {

const SDL_PixelFormat kInternalPixelFormat = SDL_PIXELFORMAT_ABGR8888;

Uint32 MapColor(SDL_Surface* surface, const RefPtr<Color>& color) {
  const SDL_PixelFormatDetails* details =
      SDL_GetPixelFormatDetails(surface->format);
  return SDL_MapRGBA(details, nullptr, static_cast<Uint8>(color->data.r),
                     static_cast<Uint8>(color->data.g),
                     static_cast<Uint8>(color->data.b),
                     static_cast<Uint8>(color->data.a));
}

}

Image::Image(SDL_Surface* image) : image_(image) {
  memory_usage_.Set(OwnedResourceBytes());
}

Image::Image(int32_t width, int32_t height)
    : Image(SDL_CreateSurface(width, height, kInternalPixelFormat)) {}

Image::Image(URGE_EXCEPT, std::string filename) {
  IOService::Get().OpenRead(exception_state, filename,
                            [&](SDL_IOStream* stream, const std::string& ext) {
                              image_ =
                                  IMG_LoadTyped_IO(stream, true, ext.c_str());
                              return !!image_;
                            });

  if (exception_state.HadException() || !image_)
    return;

  if (image_->format != kInternalPixelFormat) {
    auto* converted_image = SDL_ConvertSurface(image_, kInternalPixelFormat);
    SDL_DestroySurface(image_);
    image_ = converted_image;
  }
  memory_usage_.Set(OwnedResourceBytes());
}

Image::Image(RefPtr<Image> other)
    : Image(SDL_ConvertSurface(other->image_, kInternalPixelFormat)) {}

Image::~Image() {
  Disposable::Dispose();
}

MARSHAL_DUMP_EXC_DEF(Image) {
  return obj->ToDump(exception_state);
}

MARSHAL_LOAD_DEF(Image) {
  // FromDump can auto-detect other formats. Marshal only emits PNG.
  if (!data.starts_with("\x89PNG\r\n\x1a\n")) {
    exception_state.Throw(ExceptionState::kRGSSError, "invalid image dump");
    return nullptr;
  }
  return FromDump(exception_state, std::move(data));
}

int32_t Image::Width() {
  return image_->w;
}

int32_t Image::Height() {
  return image_->h;
}

RefPtr<Color> Image::GetPixel(URGE_EXCEPT, int32_t x, int32_t y) {
  if (!Disposable::Guard(exception_state))
    return {};

  const auto* pixel_detail = SDL_GetPixelFormatDetails(image_->format);
  const int32_t bpp = pixel_detail->bytes_per_pixel;
  const uint8_t* pixel = static_cast<uint8_t*>(image_->pixels) +
                         static_cast<size_t>(y) * image_->pitch +
                         static_cast<size_t>(x) * bpp;

  uint8_t color[4];
  SDL_GetRGBA(*reinterpret_cast<const uint32_t*>(pixel), pixel_detail, nullptr,
              &color[0], &color[1], &color[2], &color[3]);

  return MakeRefCounted<Color>(
      static_cast<float>(color[0]), static_cast<float>(color[1]),
      static_cast<float>(color[2]), static_cast<float>(color[3]));
}

void Image::SetPixel(URGE_EXCEPT, int32_t x, int32_t y, RefPtr<Color> color) {
  if (!Disposable::Guard(exception_state))
    return;

  const auto* pixel_detail = SDL_GetPixelFormatDetails(image_->format);
  const int32_t bpp = pixel_detail->bytes_per_pixel;
  uint8_t* pixel =
      static_cast<uint8_t*>(image_->pixels) + y * image_->pitch + x * bpp;
  *reinterpret_cast<uint32_t*>(pixel) = SDL_MapRGBA(
      pixel_detail, nullptr, static_cast<Uint8>(color->data.r),
      static_cast<Uint8>(color->data.g), static_cast<Uint8>(color->data.b),
      static_cast<Uint8>(color->data.a));
}

void Image::FillRect(URGE_EXCEPT,
                     int32_t x,
                     int32_t y,
                     int32_t width,
                     int32_t height,
                     RefPtr<Color> color) {
  if (!Disposable::Guard(exception_state))
    return;

  SDL_Rect rect = {x, y, width, height};
  SDL_FillSurfaceRect(image_, &rect, MapColor(image_, color));
}

void Image::FillRect(URGE_EXCEPT, RefPtr<Rect> rect, RefPtr<Color> color) {
  if (!Disposable::Guard(exception_state))
    return;

  FillRect(exception_state, rect->data.x, rect->data.y, rect->data.width,
           rect->data.height, color);
}

void Image::Blt(URGE_EXCEPT,
                int32_t x,
                int32_t y,
                RefPtr<Image> src_image,
                RefPtr<Rect> src_rect,
                int32_t opacity) {
  if (!Disposable::Guard(exception_state))
    return;

  StretchBlt(
      exception_state,
      MakeRefCounted<Rect>(x, y, src_rect->data.width, src_rect->data.height),
      src_image, src_rect, opacity);
}

void Image::StretchBlt(URGE_EXCEPT,
                       RefPtr<Rect> dst_rect,
                       RefPtr<Image> src_image,
                       RefPtr<Rect> src_rect,
                       int32_t opacity) {
  if (!Disposable::Guard(exception_state))
    return;

  SDL_Surface* source = src_image->image();
  SDL_Rect source_rect = {src_rect->data.x, src_rect->data.y,
                          src_rect->data.width, src_rect->data.height};
  SDL_Rect target_rect = {dst_rect->data.x, dst_rect->data.y,
                          dst_rect->data.width, dst_rect->data.height};

  Uint8 previous_alpha = 255;
  SDL_GetSurfaceAlphaMod(source, &previous_alpha);
  SDL_BlendMode previous_blend = SDL_BLENDMODE_NONE;
  SDL_GetSurfaceBlendMode(source, &previous_blend);

  const Uint8 alpha = static_cast<Uint8>(std::clamp(opacity, 0, 255));
  SDL_SetSurfaceAlphaMod(source, alpha);
  SDL_SetSurfaceBlendMode(source, SDL_BLENDMODE_BLEND);

  const bool scaled =
      target_rect.w != source_rect.w || target_rect.h != source_rect.h;
  if (scaled)
    SDL_BlitSurfaceScaled(source, &source_rect, image_, &target_rect,
                          SDL_SCALEMODE_NEAREST);
  else
    SDL_BlitSurface(source, &source_rect, image_, &target_rect);

  SDL_SetSurfaceAlphaMod(source, previous_alpha);
  SDL_SetSurfaceBlendMode(source, previous_blend);
}

void Image::GradientFillRect(URGE_EXCEPT,
                             int32_t x,
                             int32_t y,
                             int32_t width,
                             int32_t height,
                             RefPtr<Color> color1,
                             RefPtr<Color> color2,
                             bool vertical) {
  if (!Disposable::Guard(exception_state))
    return;

  const int32_t steps = vertical ? height : width;
  if (steps <= 0)
    return;

  const SDL_PixelFormatDetails* details =
      SDL_GetPixelFormatDetails(image_->format);
  const int32_t divisor = steps > 1 ? steps - 1 : 1;

  for (int32_t i = 0; i < steps; ++i) {
    const float t = steps > 1 ? static_cast<float>(i) / divisor : 0.0f;
    const Uint32 color =
        SDL_MapRGBA(details, nullptr,
                    static_cast<Uint8>(color1->data.r +
                                       (color2->data.r - color1->data.r) * t),
                    static_cast<Uint8>(color1->data.g +
                                       (color2->data.g - color1->data.g) * t),
                    static_cast<Uint8>(color1->data.b +
                                       (color2->data.b - color1->data.b) * t),
                    static_cast<Uint8>(color1->data.a +
                                       (color2->data.a - color1->data.a) * t));

    SDL_Rect line =
        vertical ? SDL_Rect{x, y + i, width, 1} : SDL_Rect{x + i, y, 1, height};
    SDL_FillSurfaceRect(image_, &line, color);
  }
}

void Image::GradientFillRect(URGE_EXCEPT,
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

void Image::Clear(URGE_EXCEPT) {
  if (!Disposable::Guard(exception_state))
    return;

  ClearRect(exception_state, 0, 0, image_->w, image_->h);
}

void Image::ClearRect(URGE_EXCEPT,
                      int32_t x,
                      int32_t y,
                      int32_t width,
                      int32_t height) {
  if (!Disposable::Guard(exception_state))
    return;

  FillRect(exception_state, x, y, width, height, MakeRefCounted<Color>());
}

void Image::ClearRect(URGE_EXCEPT, RefPtr<Rect> rect) {
  if (!Disposable::Guard(exception_state))
    return;

  ClearRect(exception_state, rect->data.x, rect->data.y, rect->data.width,
            rect->data.height);
}

RefPtr<Image> Image::FromDump(URGE_EXCEPT, std::string data) {
  auto* stream = SDL_IOFromConstMem(data.data(), data.size());
  auto* image = stream ? IMG_LoadTyped_IO(stream, true, "PNG") : nullptr;
  if (image && image->format != kInternalPixelFormat) {
    auto* converted_image = SDL_ConvertSurface(image, kInternalPixelFormat);
    SDL_DestroySurface(image);
    image = converted_image;
  }
  if (!image) {
    exception_state.Throw(ExceptionState::kRGSSError, "invalid image dump: {}",
                          SDL_GetError());
    return nullptr;
  }

  return MakeRefCounted<Image>(image);
}

std::string Image::ToDump(URGE_EXCEPT) {
  if (!Disposable::Guard(exception_state))
    return {};

  auto* stream = SDL_IOFromDynamicMem();
  if (!stream || !IMG_SavePNG_IO(image_, stream, false)) {
    exception_state.Throw(ExceptionState::kRGSSError, "image encoding failed: {}",
                          SDL_GetError());
    if (stream)
      SDL_CloseIO(stream);
    return {};
  }

  const auto size = SDL_GetIOSize(stream);
  const auto* bytes = static_cast<const char*>(SDL_GetPointerProperty(
      SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER,
      nullptr));
  std::string data;
  if (bytes && size > 0)
    data.assign(bytes, static_cast<size_t>(size));
  else
    exception_state.Throw(ExceptionState::kRGSSError, "empty image dump");
  SDL_CloseIO(stream);
  return data;
}

void Image::SaveFile(URGE_EXCEPT, std::string filename) {
  if (!Disposable::Guard(exception_state))
    return;

  auto* stream = IOService::Get().OpenWrite(exception_state, filename);
  if (!stream)
    return;
  const bool written = IMG_SavePNG_IO(image_, stream, false);
  const bool closed = SDL_CloseIO(stream);
  if (!written || !closed)
    exception_state.Throw(ExceptionState::kStreamError, "Cannot save {}: {}",
                          filename, SDL_GetError());
}

void Image::DisposeObject() {
  SDL_DestroySurface(image_);
  image_ = nullptr;
  memory_usage_.Set(0);
}

}
