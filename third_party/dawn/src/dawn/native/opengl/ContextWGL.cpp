// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#include "src/dawn/native/opengl/ContextWGL.h"

#include <cstdint>
#include <string_view>

namespace dawn::native::opengl {
namespace {

// WGL extension entry points are only available with an active context. The bootstrap
// window/context are used and destroyed on this thread. The real context uses a pbuffer so
// that device destruction does not have to happen on the thread that created an HWND.
class BootstrapContext {
  public:
    ~BootstrapContext() {
        IgnoreErrors(Restore());
        if (mContext) {
            wglDeleteContext(mContext);
        }
        if (dc) {
            ReleaseDC(mWindow, dc);
        }
        if (mWindow) {
            DestroyWindow(mWindow);
        }
    }

    MaybeError Initialize(POINT origin) {
        mWindow = CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
                                  origin.x, origin.y, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr),
                                  nullptr);
        DAWN_TRY(CheckWGL(mWindow != nullptr, "CreateWindowExW for WGL"));
        dc = GetDC(mWindow);
        DAWN_TRY(CheckWGL(dc != nullptr, "GetDC for WGL"));

        PIXELFORMATDESCRIPTOR desc{};
        desc.nSize = sizeof(desc);
        desc.nVersion = 1;
        desc.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        desc.iPixelType = PFD_TYPE_RGBA;
        desc.cColorBits = 24;
        int format = ChoosePixelFormat(dc, &desc);
        DAWN_TRY(CheckWGL(format != 0, "ChoosePixelFormat"));
        DAWN_TRY(CheckWGL(SetPixelFormat(dc, format, &desc), "SetPixelFormat"));
        mContext = wglCreateContext(dc);
        DAWN_TRY(CheckWGL(mContext != nullptr, "wglCreateContext"));
        mPreviousDC = wglGetCurrentDC();
        mPreviousContext = wglGetCurrentContext();
        mRestore = true;
        return CheckWGL(wglMakeCurrent(dc, mContext), "wglMakeCurrent (bootstrap)");
    }

    MaybeError Restore() {
        if (!mRestore) {
            return {};
        }
        mRestore = false;
        return CheckWGL(wglMakeCurrent(mPreviousDC, mPreviousContext), "restoring WGL context");
    }

    HDC dc = nullptr;

  private:
    HWND mWindow = nullptr;
    HGLRC mContext = nullptr;
    HDC mPreviousDC = nullptr;
    HGLRC mPreviousContext = nullptr;
    bool mRestore = false;
};

bool HasExtension(std::string_view extensions, std::string_view name) {
    for (size_t pos = extensions.find(name); pos != std::string_view::npos;
         pos = extensions.find(name, pos + name.size())) {
        size_t end = pos + name.size();
        if ((pos == 0 || extensions[pos - 1] == ' ') &&
            (end == extensions.size() || extensions[end] == ' ')) {
            return true;
        }
    }
    return false;
}

template <typename T>
T GetProc(const char* name) {
    return reinterpret_cast<T>(ContextWGL::GetProc(name));
}

}  // namespace

MaybeError CheckWGL(bool result, const char* operation) {
    if (!result) {
        return DAWN_FORMAT_INTERNAL_ERROR("%s failed (Win32 error %u).", operation,
                                          static_cast<unsigned>(GetLastError()));
    }
    return {};
}

AnyGLProc KHRONOS_APIENTRY ContextWGL::GetProc(const char* name) {
    PROC proc = wglGetProcAddress(name);
    // Some drivers return these sentinels instead of nullptr for missing entry points.
    auto value = reinterpret_cast<intptr_t>(proc);
    if (value == 0 || value == 1 || value == 2 || value == 3 || value == -1) {
        // opengl32.dll is already loaded via the system WGL imports. Its exports provide GL 1.1.
        proc = GetProcAddress(GetModuleHandleW(L"opengl32.dll"), name);
    }
    return reinterpret_cast<AnyGLProc>(proc);
}

ResultOrError<std::unique_ptr<ContextWGL>> ContextWGL::Create(POINT origin,
                                                             int pixelFormat,
                                                             bool robust) {
    auto context = std::unique_ptr<ContextWGL>(new ContextWGL);
    DAWN_TRY(context->Initialize(origin, pixelFormat, robust));
    return context;
}

ContextWGL::ContextWGL() : ContextGL(/*bindOnlyDuringUse=*/true) {}

ContextWGL::~ContextWGL() {
    if (mContext) {
        if (wglGetCurrentContext() == mContext) {
            wglMakeCurrent(nullptr, nullptr);
        }
        wglDeleteContext(mContext);
    }
    if (mPbufferDC) {
        mReleasePbufferDC(mPbuffer, mPbufferDC);
    }
    if (mPbuffer) {
        mDestroyPbuffer(mPbuffer);
    }
}

MaybeError ContextWGL::Initialize(POINT origin, int pixelFormat, bool robust) {
    BootstrapContext bootstrap;
    DAWN_TRY(bootstrap.Initialize(origin));

    auto extensionsProc = opengl::GetProc<PFNWGLGETEXTENSIONSSTRINGARBPROC>("wglGetExtensionsStringARB");
    const char* extensionsString = extensionsProc ? extensionsProc(bootstrap.dc) : nullptr;
    std::string_view extensions = extensionsString ? extensionsString : "";
    DAWN_INVALID_IF(!HasExtension(extensions, "WGL_ARB_create_context_profile"),
                    "An OpenGL driver with WGL_ARB_create_context_profile is required.");
    DAWN_INVALID_IF(robust && !HasExtension(extensions, "WGL_ARB_create_context_robustness"),
                    "WGL_ARB_create_context_robustness is required for a robust device.");

    auto choosePixelFormat = opengl::GetProc<PFNWGLCHOOSEPIXELFORMATARBPROC>("wglChoosePixelFormatARB");
    auto createContext = opengl::GetProc<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB");
    auto createPbuffer = opengl::GetProc<PFNWGLCREATEPBUFFERARBPROC>("wglCreatePbufferARB");
    auto getPbufferDC = opengl::GetProc<PFNWGLGETPBUFFERDCARBPROC>("wglGetPbufferDCARB");
    mReleasePbufferDC = opengl::GetProc<PFNWGLRELEASEPBUFFERDCARBPROC>("wglReleasePbufferDCARB");
    mDestroyPbuffer = opengl::GetProc<PFNWGLDESTROYPBUFFERARBPROC>("wglDestroyPbufferARB");
    DAWN_INVALID_IF(!choosePixelFormat || !createContext || !createPbuffer || !getPbufferDC ||
                        !mReleasePbufferDC || !mDestroyPbuffer,
                    "Required WGL context/pbuffer entry points are missing.");
    mHasSwapControl = HasExtension(extensions, "WGL_EXT_swap_control");

    if (pixelFormat == 0) {
        const int attributes[] = {WGL_DRAW_TO_WINDOW_ARB, TRUE, WGL_DRAW_TO_PBUFFER_ARB, TRUE,
                                  WGL_SUPPORT_OPENGL_ARB, TRUE, WGL_DOUBLE_BUFFER_ARB, TRUE,
                                  WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_RED_BITS_ARB, 8,
                                  WGL_GREEN_BITS_ARB, 8, WGL_BLUE_BITS_ARB, 8, 0};
        UINT count = 0;
        DAWN_TRY(CheckWGL(choosePixelFormat(bootstrap.dc, attributes, nullptr, 1, &pixelFormat,
                                           &count), "wglChoosePixelFormatARB"));
        DAWN_INVALID_IF(count == 0, "No WGL pixel format supports both windows and pbuffers.");
    }
    mPixelFormat = pixelFormat;
    mPbuffer = createPbuffer(bootstrap.dc, pixelFormat, 1, 1, nullptr);
    DAWN_TRY(CheckWGL(mPbuffer != nullptr, "wglCreatePbufferARB"));
    mPbufferDC = getPbufferDC(mPbuffer);
    DAWN_TRY(CheckWGL(mPbufferDC != nullptr, "wglGetPbufferDCARB"));

    const int contextAttributes[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
        WGL_CONTEXT_MINOR_VERSION_ARB, 4,
        WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        WGL_CONTEXT_FLAGS_ARB,         robust ? WGL_CONTEXT_ROBUST_ACCESS_BIT_ARB : 0,
        0};
    mContext = createContext(mPbufferDC, nullptr, contextAttributes);
    DAWN_TRY(CheckWGL(mContext != nullptr, "wglCreateContextAttribsARB (OpenGL 4.4 core)"));
    return bootstrap.Restore();
}

int ContextWGL::GetPixelFormat() const {
    return mPixelFormat;
}

bool ContextWGL::HasSwapControl() const {
    return mHasSwapControl;
}

MaybeError ContextWGL::SetSwapInterval(int interval) {
    if (!mHasSwapControl) {
        return {};
    }
    // Resolve against the current window's pixel format, not the bootstrap context's.
    auto setInterval = opengl::GetProc<PFNWGLSWAPINTERVALEXTPROC>("wglSwapIntervalEXT");
    if (!setInterval) {
        return DAWN_INTERNAL_ERROR("wglSwapIntervalEXT is missing from the current WGL context.");
    }
    return CheckWGL(setInterval(interval), "wglSwapIntervalEXT");
}

ContextGL::State ContextWGL::GetCurrentState() const {
    HDC dc = wglGetCurrentDC();
    return {wglGetCurrentContext(), dc, dc};
}

ContextGL::State ContextWGL::GetOffscreenState() const {
    return {mContext, mPbufferDC, mPbufferDC};
}

MaybeError ContextWGL::ApplyState(const State& state) {
    const State previous = GetCurrentState();
    if (wglMakeCurrent(static_cast<HDC>(state.draw), static_cast<HGLRC>(state.context))) {
        return {};
    }
    auto error = CheckWGL(false, "wglMakeCurrent");
    // On failure WGL clears the thread's binding rather than leaving it alone.
    wglMakeCurrent(static_cast<HDC>(previous.draw), static_cast<HGLRC>(previous.context));
    return error;
}

ResultOrError<ContextGL::ScopedMakeCurrent> ContextWGL::MakeCurrentWithDC(HDC dc) {
    return MakeCurrentForPresentation(dc);
}

}  // namespace dawn::native::opengl
