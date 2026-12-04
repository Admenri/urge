// Copyright 2024 The Dawn & Tint Authors
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#ifndef SRC_DAWN_NATIVE_OPENGL_DISPLAYEGL_H_
#define SRC_DAWN_NATIVE_OPENGL_DISPLAYEGL_H_

#include <span>
#include <string>

#include "absl/types/span.h"  // TODO(343500108): Use std::span when we have C++20.
#include "partition_alloc/pointers/raw_ref.h"
#include "src/dawn/common/DynamicLib.h"
#include "src/dawn/common/Ref.h"
#include "src/dawn/common/RefCounted.h"
#include "src/dawn/common/egl_platform.h"
#include "src/dawn/native/opengl/EGLFunctions.h"
#include "src/utils/non_movable.h"

#if defined(DAWN_USE_WAYLAND)
struct wl_surface;
struct wl_egl_window;
#endif

namespace dawn::native {
class Surface;
}

namespace dawn::native::opengl {

static constexpr EGLConfig kNoConfig = nullptr;

struct X11WindowInfo;

// Represents a connection to an EGL driver, with its EGLDisplay, its functions and other metadata
// global to EGL.
class DisplayEGL : public RefCounted {
  public:
    static ResultOrError<Ref<DisplayEGL>> CreateFromDynamicLoading(
        wgpu::BackendType backend,
        const char* libName,
        std::span<const std::string> searchPaths);
    // Selects the native display (and, for X11, the screen) of a presentation surface.
    static ResultOrError<Ref<DisplayEGL>> CreateFromSurface(
        wgpu::BackendType backend,
        const char* libName,
        std::span<const std::string> searchPaths,
        const Surface* surface);
    static ResultOrError<Ref<DisplayEGL>> CreateFromProcAndDisplay(wgpu::BackendType backend,
                                                                   EGLGetProcProc getProc,
                                                                   EGLDisplay display);

    explicit DisplayEGL(wgpu::BackendType backend);
    ~DisplayEGL() override;

    // A convenience ref to avoid having to call an accessor function every time we need to use EGL
    const raw_ref<const EGLFunctions> egl;
    EGLDisplay GetDisplay() const;
    EGLint GetAPIEnum() const;
    EGLint GetAPIBit() const;

    absl::Span<const wgpu::TextureFormat> GetPotentialSurfaceFormats() const;

    // Chooses an EGLConfig that works for that surface type and color format.
    EGLConfig ChooseConfig(EGLint surfaceType,
                           wgpu::TextureFormat color,
                           wgpu::TextureFormat depthStencil = wgpu::TextureFormat::Undefined) const;

    EGLConfig ChooseConfigForSurface(const Surface* surface, wgpu::TextureFormat color) const;

    bool UsesPlatformDisplay() const;
    MaybeError CreatePlatformWindowSurface(EGLConfig config,
                                           void* window,
                                           std::span<const EGLint> attribs,
                                           EGLSurface* surface) const;

#if defined(DAWN_USE_WAYLAND)
    wl_egl_window* CreateWaylandWindow(wl_surface* surface, int width, int height) const;
    void ResizeWaylandWindow(wl_egl_window* window, int width, int height) const;
    void DestroyWaylandWindow(wl_egl_window* window) const;
#endif

  private:
    MaybeError LoadEGL(const char* libName, std::span<const std::string> searchPaths);
    MaybeError Initialize(EGLDisplay display);
    MaybeError InitializeWithSurface(const Surface* surface);

    EGLConfig ChooseConfigImpl(EGLint surfaceType,
                               wgpu::TextureFormat color,
                               wgpu::TextureFormat depthStencil,
                               bool nativeWindow,
                               const X11WindowInfo* x11Window = nullptr) const;

    DynamicLib mLib;

#if defined(DAWN_USE_WAYLAND)
    DynamicLib mWaylandEGL;
    wl_egl_window* (*mCreateWaylandWindow)(wl_surface*, int, int) = nullptr;
    void (*mResizeWaylandWindow)(wl_egl_window*, int, int, int, int) = nullptr;
    void (*mDestroyWaylandWindow)(wl_egl_window*) = nullptr;
#endif

    EGLFunctions mFunctions;
    EGLDisplay mDisplay = EGL_NO_DISPLAY;
    EGLConfig mContextWindowConfig = kNoConfig;
    EGLenum mPlatform = EGL_NONE;
    bool mUsePlatformBaseEXT = false;
#if defined(DAWN_USE_X11) || defined(DAWN_USE_WAYLAND)
    void* mNativeDisplay = nullptr;
    int mX11Screen = 0;
#endif

    EGLint mApiEnum;
    EGLint mApiBit;
    // Different from mApiBit because renderables don't make a difference between GLES 2 and 3
    EGLint mRenderableBit;
};

}  // namespace dawn::native::opengl

#endif  // SRC_DAWN_NATIVE_OPENGL_DISPLAYEGL_H_
