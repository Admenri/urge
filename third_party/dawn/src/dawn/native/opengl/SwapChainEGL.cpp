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

#include "src/dawn/native/opengl/SwapChainEGL.h"

#include <utility>

#include "src/dawn/native/Surface.h"
#include "src/dawn/native/opengl/ContextEGL.h"
#include "src/dawn/native/opengl/DeviceGL.h"
#include "src/dawn/native/opengl/DisplayEGL.h"
#include "src/dawn/native/opengl/PhysicalDeviceGL.h"
#include "src/dawn/native/opengl/TextureGL.h"
#include "src/dawn/native/opengl/UtilsEGL.h"
#include "src/dawn/native/opengl/UtilsGL.h"

namespace dawn::native::opengl {

// static
ResultOrError<Ref<SwapChainEGL>> SwapChainEGL::Create(Device* device,
                                                      Surface* surface,
                                                      SwapChainBase* previousSwapChain,
                                                      const SurfaceConfiguration* config) {
    Ref<SwapChainEGL> swapchain = AcquireRef(new SwapChainEGL(device, surface, config));
    DAWN_TRY(swapchain->Initialize(previousSwapChain));
    return swapchain;
}

SwapChainEGL::SwapChainEGL(DeviceBase* dev, Surface* sur, const SurfaceConfiguration* config)
    : SwapChainBase(dev, sur, config) {}

SwapChainEGL::~SwapChainEGL() {
    DestroyEGLSurface();
}

MaybeError SwapChainEGL::Initialize(SwapChainBase* previousSwapChain) {
    const Device* device = ToBackend(GetDevice());
    const DisplayEGL* display = ToBackend(device->GetPhysicalDevice())->GetDisplay();

    if (previousSwapChain != nullptr) {
        // TODO(crbug.com/dawn/269): figure out what should happen when surfaces are used by
        // multiple backends one after the other. It probably needs to block until the backend
        // and GPU are completely finished with the previous swapchain.
        DAWN_INVALID_IF(previousSwapChain->GetBackendType() != GetBackendType(),
                        "OpenGL SwapChain cannot switch backend types from %s to %s.",
                        previousSwapChain->GetBackendType(), GetBackendType());

        // TODO(crbug.com/dawn/269): figure out what should happen when surfaces are used by
        // a different EGL display. We probably need to block until the GPU is completely
        // finished with the previous work, and then a bit more.
        DAWN_INVALID_IF(
            previousSwapChain->GetDevice()->GetPhysicalDevice() != device->GetPhysicalDevice(),
            "OpenGL SwapChain cannot switch between contexts for %s and %s.",
            previousSwapChain->GetDevice(), device);

        // EGL associates the surface with the config used to create it, so only reuse it for the
        // same format. A Wayland surface and its native window must be transferred together.
        if (previousSwapChain->GetFormat() == GetFormat()) {
            auto* previousEGLSwapChain = static_cast<SwapChainEGL*>(previousSwapChain);
            mEGLSurface = std::exchange(previousEGLSwapChain->mEGLSurface, EGL_NO_SURFACE);
#if defined(DAWN_USE_WAYLAND)
            mWaylandWindow = std::exchange(previousEGLSwapChain->mWaylandWindow, nullptr);
            if (mWaylandWindow && (previousSwapChain->GetWidth() != GetWidth() ||
                                   previousSwapChain->GetHeight() != GetHeight())) {
                display->ResizeWaylandWindow(mWaylandWindow, checked_cast<int>(GetWidth()),
                                             checked_cast<int>(GetHeight()));
            }
#endif
        }

        // For a format change, EGL requires the old EGLSurface to be destroyed before creating
        // another one for the same native window.
        previousSwapChain->DetachFromSurface();
    }

    if (mEGLSurface != EGL_NO_SURFACE) {
        return {};
    }
    return CreateEGLSurface(display);
}

MaybeError SwapChainEGL::PresentImpl() {
    Device* device = ToBackend(GetDevice());
    EGLDisplay display = device->GetEGLDisplay();
    const EGLFunctions& egl = device->GetEGL(false);

    // Flush deferred rendering before changing the current drawable. Keep the surface current
    // through both the blit and the swap, then restore the previous bindings before we detach it.
    DAWN_TRY(device->FlushPendingGLCommands());
    {
        ContextGL::ScopedMakeCurrent current;
        DAWN_TRY_ASSIGN(current, device->GetContextEGL()->MakeCurrentWithSurface(mEGLSurface));

        EGLint surfaceWidth;
        EGLint surfaceHeight;
        DAWN_TRY(CheckEGL(egl, egl.QuerySurface(display, mEGLSurface, EGL_WIDTH, &surfaceWidth),
                          "getting surface width"));
        DAWN_TRY(CheckEGL(egl, egl.QuerySurface(display, mEGLSurface, EGL_HEIGHT, &surfaceHeight),
                          "getting surface height"));
        DAWN_TRY(BlitToDefaultFramebuffer(device->GetGL(false), *mTextureView.Get(), *mTexture.Get(),
                                         surfaceWidth, surfaceHeight));

        const EGLint swapInterval = GetPresentMode() == wgpu::PresentMode::Immediate ? 0 : 1;
        DAWN_TRY(CheckEGL(egl, egl.SwapInterval(display, swapInterval), "eglSwapInterval"));
        DAWN_TRY(CheckEGL(egl, egl.SwapBuffers(display, mEGLSurface), "eglSwapBuffers"));
        DAWN_TRY(current.End());
    }

    mTexture->APIDestroy();
    mTexture = nullptr;
    mTextureView = nullptr;

    return {};
}

ResultOrError<SwapChainTextureInfo> SwapChainEGL::GetCurrentTextureImpl() {
    // Create the fake surface texture that we'll blit from.
    TextureDescriptor desc = GetSwapChainBaseTextureDescriptor(this);
    Ref<TextureBase> texture;
    Ref<TextureViewBase> view;
    DAWN_TRY_ASSIGN(texture, GetDevice()->CreateTexture(&desc));
    DAWN_TRY_ASSIGN(view, GetDevice()->CreateTextureView(texture.Get()));

    mTexture = std::move(ToBackend(texture));
    mTextureView = std::move(ToBackend(view));

    SwapChainTextureInfo info;
    info.texture = mTexture;
    // TODO(dawn:2320): Check for optimality
    info.status = wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal;
    return info;
}

void SwapChainEGL::DetachFromSurfaceImpl() {
    DestroyEGLSurface();
    if (mTexture != nullptr) {
        mTexture->APIDestroy();
        mTexture = nullptr;
        mTextureView = nullptr;
    }
}

void SwapChainEGL::DestroyEGLSurface() {
    Device* device = ToBackend(GetDevice());
    const DisplayEGL* display = ToBackend(device->GetPhysicalDevice())->GetDisplay();
    if (mEGLSurface != EGL_NO_SURFACE) {
        const EGLFunctions& egl = display->egl.get();
        // Presentation restores the previous bindings on its own thread. Otherwise EGL would
        // defer releasing the surface and could still need the native window after this call.
        DAWN_ASSERT(egl.GetCurrentSurface(EGL_DRAW) != mEGLSurface);
        DAWN_ASSERT(egl.GetCurrentSurface(EGL_READ) != mEGLSurface);
        egl.DestroySurface(display->GetDisplay(), mEGLSurface);
        mEGLSurface = EGL_NO_SURFACE;
    }
#if defined(DAWN_USE_WAYLAND)
    if (mWaylandWindow) {
        display->DestroyWaylandWindow(mWaylandWindow);
        mWaylandWindow = nullptr;
    }
#endif
}

MaybeError SwapChainEGL::CreateEGLSurface(const DisplayEGL* display) {
    DAWN_ASSERT(mEGLSurface == EGL_NO_SURFACE);

    Surface* surface = GetSurface();
    EGLConfig config = display->ChooseConfigForSurface(surface, GetFormat());
    if (config == kNoConfig) {
        return DAWN_FORMAT_INTERNAL_ERROR("Couldn't find an EGLConfig for %s on %s.", GetFormat(),
                                          GetSurface());
    }

    const EGLFunctions& egl = display->egl.get();
    [[maybe_unused]] EGLDisplay eglDisplay = display->GetDisplay();
    const EGLint srgbAttribs[] = {EGL_GL_COLORSPACE, EGL_GL_COLORSPACE_SRGB, EGL_NONE};
    const EGLint defaultAttribs[] = {EGL_NONE};
    const std::span<const EGLint> attribs = GetFormat() == wgpu::TextureFormat::RGBA8UnormSrgb
                                               ? std::span<const EGLint>(srgbAttribs)
                                               : std::span<const EGLint>(defaultAttribs);

    switch (surface->GetType()) {
#if DAWN_PLATFORM_IS(ANDROID)
        case Surface::Type::AndroidWindow:
            mEGLSurface = egl.CreateWindowSurface(
                eglDisplay, config, static_cast<ANativeWindow*>(surface->GetAndroidNativeWindow()),
                attribs.data());
            break;
#endif
#if defined(DAWN_ENABLE_BACKEND_METAL)
        case Surface::Type::MetalLayer:
            mEGLSurface = egl.CreateWindowSurface(eglDisplay, config, surface->GetMetalLayer(),
                                                  attribs.data());
            break;
#endif
#if DAWN_PLATFORM_IS(WIN32)
        case Surface::Type::WindowsHWND:
            mEGLSurface = egl.CreateWindowSurface(eglDisplay, config,
                                                  static_cast<HWND>(surface->GetHWND()),
                                                  attribs.data());
            break;
#endif
#if defined(DAWN_USE_X11)
        case Surface::Type::XlibWindow: {
            Window window = checked_cast<Window>(surface->GetXWindow());
            if (display->UsesPlatformDisplay()) {
                // The X11 platform API takes a pointer to the Xlib Window, not the XID as a value.
                return display->CreatePlatformWindowSurface(config, &window, attribs,
                                                            &mEGLSurface);
            }
            mEGLSurface = egl.CreateWindowSurface(eglDisplay, config, window, attribs.data());
            break;
        }
#endif
#if defined(DAWN_USE_WAYLAND)
        case Surface::Type::WaylandSurface: {
            DAWN_ASSERT(mWaylandWindow == nullptr);
            mWaylandWindow = display->CreateWaylandWindow(
                static_cast<wl_surface*>(surface->GetWaylandSurface()), checked_cast<int>(GetWidth()),
                checked_cast<int>(GetHeight()));
            if (mWaylandWindow == nullptr) {
                return DAWN_OUT_OF_MEMORY_ERROR("Couldn't create wl_egl_window.");
            }
            // The Wayland platform API takes the wl_egl_window pointer itself.
            return display->CreatePlatformWindowSurface(config, mWaylandWindow, attribs,
                                                        &mEGLSurface);
        }
#endif
        default:
            return DAWN_FORMAT_INTERNAL_ERROR("%s cannot be supported on EGL.", surface);
    }
    return CheckEGL(egl, mEGLSurface != EGL_NO_SURFACE, "eglCreateWindowSurface");
}

}  // namespace dawn::native::opengl
