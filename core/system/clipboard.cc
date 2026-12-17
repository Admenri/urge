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

#include "core/system/clipboard.h"

#include <cstdlib>
#include <utility>

#include "SDL3/SDL_clipboard.h"
#include "SDL3/SDL_init.h"
#include "core/canvas/image.h"
#include "core/common/android_stack.h"

#if defined(OS_EMSCRIPTEN)
#include <emscripten.h>

// SDL's Emscripten driver only stores clipboard data inside the application.
// Asyncify lets the Ruby call wait for the browser's permission decision.
EM_ASYNC_JS(int, WebWriteClipboard, (const char* data, size_t size, int image), {
  try {
    if (image) {
      const png = new Blob([HEAPU8.slice(data, data + size)], {type: 'image/png'});
      await navigator.clipboard.write([new ClipboardItem({'image/png': png})]);
    } else {
      await navigator.clipboard.writeText(UTF8ToString(data, size));
    }
    return 1;
  } catch {
    return 0;
  }
});

// A null output requests only a presence check. Copy the completed read
// into WASM memory after awaiting, as the heap may have grown meanwhile.
EM_ASYNC_JS(size_t, WebReadClipboard, (int image, char** output), {
  try {
    let bytes;
    if (image) {
      const items = await navigator.clipboard.read();
      const item = items.find(entry => entry.types.includes('image/png'));
      if (!item) return 0;
      if (!output) return 1;
      const png = await item.getType('image/png');
      bytes = new Uint8Array(await png.arrayBuffer());
    } else {
      const text = await navigator.clipboard.readText();
      if (!text) return 0;
      if (!output) return 1;
      bytes = new TextEncoder().encode(text);
    }
    if (!bytes.length) return 0;
    const ptr = _malloc(bytes.length);
    if (!ptr) return 0;
    HEAPU8.set(bytes, ptr);
    HEAPU32[output >>> 2] = ptr;
    return bytes.length;
  } catch {
    return 0;
  }
});
#endif

namespace urge {
namespace {

#if defined(OS_EMSCRIPTEN)
std::string ReadClipboard(bool image) {
  char* data = nullptr;
  const auto size = WebReadClipboard(image, &data);
  if (!data)
    return {};
  std::string result(data, size);
  std::free(data);
  return result;
}
#else
constexpr const char* kImageTypes[] = {
    "image/png", "image/bmp", "image/jpeg", "image/webp", "image/tiff"};

// SDL can request the data long after the source Image is changed or disposed.
const void* SDLCALL ProvidePNG(void* userdata, const char* mime, size_t* size) {
  if (!mime)
    return nullptr;
  const auto& png = *static_cast<const std::string*>(userdata);
  *size = png.size();
  return png.data();
}

void SDLCALL ReleasePNG(void* userdata) {
  delete static_cast<std::string*>(userdata);
}
#endif

}  // namespace

bool Clipboard::SetText(std::string text) {
  if (!SDL_IsMainThread() || text.find('\0') != std::string::npos)
    return false;
#if defined(OS_EMSCRIPTEN)
  return WebWriteClipboard(text.c_str(), text.size(), false);
#else
  return OnAndroidThreadStack([&] { return SDL_SetClipboardText(text.c_str()); });
#endif
}

bool Clipboard::HasText() {
  if (!SDL_IsMainThread())
    return false;
#if defined(OS_EMSCRIPTEN)
  return WebReadClipboard(false, nullptr) != 0;
#else
  return OnAndroidThreadStack(SDL_HasClipboardText);
#endif
}

std::optional<std::string> Clipboard::GetText() {
  if (!SDL_IsMainThread())
    return std::nullopt;
#if defined(OS_EMSCRIPTEN)
  auto text = ReadClipboard(false);
#else
  char* data = OnAndroidThreadStack(SDL_GetClipboardText);
  std::string text = data ? data : "";
  SDL_free(data);
#endif
  if (text.empty())
    return std::nullopt;
  return text;
}

bool Clipboard::SetImage(URGE_EXCEPT, RefPtr<Image> image) {
  if (!SDL_IsMainThread())
    return false;
#if defined(SDL_PLATFORM_ANDROID)
  // SDL's text-only Android backend would clear the system clipboard.
  return false;
#else
  auto png = image->ToDump(exception_state);
  if (exception_state.HadException())
    return false;
#if defined(OS_EMSCRIPTEN)
  return WebWriteClipboard(png.data(), png.size(), true);
#else
  // SDL invokes the cleanup callback on failure as well as on replacement.
  return SDL_SetClipboardData(ProvidePNG, ReleasePNG,
                              new std::string(std::move(png)), kImageTypes, 1);
#endif
#endif
}

bool Clipboard::HasImage() {
  if (!SDL_IsMainThread())
    return false;
#if defined(OS_EMSCRIPTEN)
  return WebReadClipboard(true, nullptr) != 0;
#else
  for (const char* mime : kImageTypes)
    if (SDL_HasClipboardData(mime))
      return true;
  return false;
#endif
}

MaybePtr<Image> Clipboard::GetImage() {
  if (!SDL_IsMainThread())
    return nullptr;
#if defined(OS_EMSCRIPTEN)
  auto png = ReadClipboard(true);
  if (png.empty())
    return nullptr;
  ExceptionState state;
  return Image::MarshalLoad(state, std::move(png));
#else
  for (const char* mime : kImageTypes) {
    if (!SDL_HasClipboardData(mime))
      continue;
    size_t size = 0;
    void* data = SDL_GetClipboardData(mime, &size);
    if (!data)
      continue;
    std::string bytes(static_cast<const char*>(data), size);
    SDL_free(data);
    ExceptionState state;
    if (auto image = Image::FromDump(state, std::move(bytes)))
      return image;
  }
  return nullptr;
#endif
}

}  // namespace urge
