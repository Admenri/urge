// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#include "src/dawn/native/opengl/SwapChainWGL.h"

#include <utility>

#include "src/dawn/native/Surface.h"
#include "src/dawn/native/opengl/ContextWGL.h"
#include "src/dawn/native/opengl/DeviceGL.h"
#include "src/dawn/native/opengl/TextureGL.h"
#include "src/dawn/native/opengl/UtilsGL.h"

namespace dawn::native::opengl {
namespace {

class WindowDC {
  public:
    explicit WindowDC(HWND window) : mWindow(window), dc(GetDC(window)) {}
    ~WindowDC() {
        if (dc) {
            ReleaseDC(mWindow, dc);
        }
    }

  private:
    HWND mWindow;

  public:
    const HDC dc;
};

}  // namespace

ResultOrError<Ref<SwapChainWGL>> SwapChainWGL::Create(Device* device,
                                                    Surface* surface,
                                                    SwapChainBase* previousSwapChain,
                                                    const SurfaceConfiguration* config) {
    auto chain = AcquireRef(new SwapChainWGL(device, surface, config));
    DAWN_TRY(chain->Initialize(previousSwapChain));
    return chain;
}

SwapChainWGL::SwapChainWGL(Device* device, Surface* surface, const SurfaceConfiguration* config)
    : SwapChainBase(device, surface, config) {}

SwapChainWGL::~SwapChainWGL() = default;

MaybeError SwapChainWGL::Initialize(SwapChainBase* previousSwapChain) {
    DAWN_INVALID_IF(GetSurface()->GetType() != Surface::Type::WindowsHWND,
                    "WGL presentation requires a Win32 HWND.");
    if (previousSwapChain) {
        DAWN_INVALID_IF(previousSwapChain->GetBackendType() != GetBackendType() ||
                            previousSwapChain->GetDevice()->GetPhysicalDevice() !=
                                GetDevice()->GetPhysicalDevice(),
                        "The WGL surface cannot change its backend or physical device.");
    }

    WindowDC win(static_cast<HWND>(GetSurface()->GetHWND()));
    DAWN_TRY(CheckWGL(win.dc != nullptr, "GetDC for WGL presentation"));
    auto* context = static_cast<ContextWGL*>(ToBackend(GetDevice())->GetContext());
    int existingFormat = GetPixelFormat(win.dc);
    int format = context->GetPixelFormat();
    DAWN_INVALID_IF(existingFormat && existingFormat != format,
                    "The HWND already has an incompatible WGL pixel format.");
    if (existingFormat == 0) {
        PIXELFORMATDESCRIPTOR descriptor{};
        DAWN_TRY(CheckWGL(DescribePixelFormat(win.dc, format, sizeof(descriptor), &descriptor) != 0,
                          "DescribePixelFormat for WGL presentation"));
        DAWN_TRY(CheckWGL(SetPixelFormat(win.dc, format, &descriptor),
                          "SetPixelFormat for WGL presentation"));
    }
    ContextGL::ScopedMakeCurrent current;
    DAWN_TRY_ASSIGN(current, context->MakeCurrentWithDC(win.dc));
    DAWN_TRY(context->SetSwapInterval(GetPresentMode() == wgpu::PresentMode::Immediate ? 0 : 1));
    DAWN_TRY(current.End());
    if (previousSwapChain) {
        previousSwapChain->DetachFromSurface();
    }
    return {};
}

MaybeError SwapChainWGL::PresentImpl() {
    auto* device = ToBackend(GetDevice());
    HWND window = static_cast<HWND>(GetSurface()->GetHWND());
    RECT client{};
    DAWN_TRY(CheckWGL(GetClientRect(window, &client), "GetClientRect for WGL presentation"));
    if (!IsIconic(window) && client.right > 0 && client.bottom > 0) {
        using SubmitMode = ExecutionQueueBase::SubmitMode;
        DAWN_TRY(device->FlushPendingGLCommands());
        WindowDC win(window);
        DAWN_TRY(CheckWGL(win.dc != nullptr, "GetDC for WGL presentation"));
        auto* context = static_cast<ContextWGL*>(device->GetContext());
        ContextGL::ScopedMakeCurrent current;
        DAWN_TRY_ASSIGN(current, context->MakeCurrentWithDC(win.dc));
        DAWN_TRY(device->ExecuteGL(SubmitMode::Normal, [&](const OpenGLFunctions& gl) {
            return BlitToDefaultFramebuffer(gl, *mTextureView.Get(), *mTexture.Get(), client.right,
                                            client.bottom);
        }));
        DAWN_TRY(CheckWGL(SwapBuffers(win.dc), "SwapBuffers"));
        DAWN_TRY(current.End());
    }
    DetachFromSurfaceImpl();
    return {};
}

ResultOrError<SwapChainTextureInfo> SwapChainWGL::GetCurrentTextureImpl() {
    TextureDescriptor desc = GetSwapChainBaseTextureDescriptor(this);
    Ref<TextureBase> texture;
    Ref<TextureViewBase> view;
    DAWN_TRY_ASSIGN(texture, GetDevice()->CreateTexture(&desc));
    DAWN_TRY_ASSIGN(view, GetDevice()->CreateTextureView(texture.Get()));
    mTexture = ToBackend(std::move(texture));
    mTextureView = ToBackend(std::move(view));
    return SwapChainTextureInfo{mTexture, wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal};
}

void SwapChainWGL::DetachFromSurfaceImpl() {
    if (mTexture) {
        mTexture->APIDestroy();
        mTexture = nullptr;
        mTextureView = nullptr;
    }
}

}  // namespace dawn::native::opengl
