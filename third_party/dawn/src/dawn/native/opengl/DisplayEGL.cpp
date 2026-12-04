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

#include "src/dawn/native/opengl/DisplayEGL.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/container/inlined_vector.h"
#include "absl/strings/str_split.h"
#include "src/dawn/native/Surface.h"
#include "src/dawn/native/opengl/UtilsEGL.h"

#if defined(DAWN_USE_X11)
#include "src/dawn/native/Instance.h"
#include "src/dawn/native/X11Functions.h"
#endif

namespace dawn::native::opengl {

#if defined(DAWN_USE_X11)
struct X11WindowInfo {
    Display* display;
    int screen;
    int depth;
    const Visual* visual;

    bool HasExactVisual(EGLint configVisual) const {
        return static_cast<EGLint>(visual->visualid) == configVisual;
    }

    bool HasEquivalentVisual(EGLint configVisual) const {
        // Some drivers report a visual from the default screen even for an EGLDisplay on a
        // different screen. Fall back only to a visual with the same pixel layout and class.
        if (visual->c_class != TrueColor && visual->c_class != DirectColor) {
            return false;
        }
        for (int s = 0; s < ScreenCount(display); ++s) {
            const Screen* configScreen = ScreenOfDisplay(display, s);
            for (int d = 0; d < configScreen->ndepths; ++d) {
                const Depth& configDepth = configScreen->depths[d];
                if (configDepth.depth != depth) {
                    continue;
                }
                for (int i = 0; i < configDepth.nvisuals; ++i) {
                    const Visual& candidate = configDepth.visuals[i];
                    if (static_cast<EGLint>(candidate.visualid) == configVisual) {
                        return candidate.c_class == visual->c_class &&
                               candidate.red_mask == visual->red_mask &&
                               candidate.green_mask == visual->green_mask &&
                               candidate.blue_mask == visual->blue_mask;
                    }
                }
            }
        }
        return false;
    }
};

namespace {

std::optional<X11WindowInfo> GetX11WindowInfo(const Surface* surface) {
    const X11Functions* x11 = surface->GetInstance()->GetOrLoadX11Functions();
    if (!x11->IsX11Loaded()) {
        return std::nullopt;
    }

    // Dawn validates the window when it creates the Surface. The caller keeps it alive.
    auto* xDisplay = static_cast<Display*>(surface->GetXDisplay());
    XWindowAttributes attributes;
    if (!x11->xGetWindowAttributes(xDisplay, static_cast<Window>(surface->GetXWindow()),
                                   &attributes)) {
        return std::nullopt;
    }
    for (int screen = 0; screen < ScreenCount(xDisplay); ++screen) {
        if (ScreenOfDisplay(xDisplay, screen) == attributes.screen) {
            return X11WindowInfo{xDisplay, screen, attributes.depth, attributes.visual};
        }
    }
    return std::nullopt;
}

}  // namespace
#endif

// static
ResultOrError<Ref<DisplayEGL>> DisplayEGL::CreateFromDynamicLoading(
    wgpu::BackendType backend,
    const char* libName,
    std::span<const std::string> searchPaths) {
    Ref<DisplayEGL> display = AcquireRef(new DisplayEGL(backend));
    DAWN_TRY(display->LoadEGL(libName, searchPaths));
    DAWN_TRY(display->Initialize(display->egl->GetDisplay(EGL_DEFAULT_DISPLAY)));
    return std::move(display);
}

// static
ResultOrError<Ref<DisplayEGL>> DisplayEGL::CreateFromSurface(
    wgpu::BackendType backend,
    const char* libName,
    std::span<const std::string> searchPaths,
    const Surface* surface) {
    Ref<DisplayEGL> display = AcquireRef(new DisplayEGL(backend));
    DAWN_TRY(display->LoadEGL(libName, searchPaths));
    DAWN_TRY(display->InitializeWithSurface(surface));
    return std::move(display);
}

// static
ResultOrError<Ref<DisplayEGL>> DisplayEGL::CreateFromProcAndDisplay(wgpu::BackendType backend,
                                                                    EGLGetProcProc getProc,
                                                                    EGLDisplay eglDisplay) {
    Ref<DisplayEGL> display = AcquireRef(new DisplayEGL(backend));
    DAWN_TRY(display->mFunctions.LoadClientProcs(getProc));
    if (eglDisplay == EGL_NO_DISPLAY) {
        eglDisplay = display->egl->GetDisplay(EGL_DEFAULT_DISPLAY);
    }
    DAWN_TRY(display->Initialize(eglDisplay));
    return std::move(display);
}

DisplayEGL::DisplayEGL(wgpu::BackendType backend) : egl(mFunctions) {
    switch (backend) {
        case wgpu::BackendType::OpenGL:
            mApiEnum = EGL_OPENGL_API;
            mApiBit = EGL_OPENGL_BIT;
            mRenderableBit = EGL_OPENGL_BIT;
            break;
        case wgpu::BackendType::OpenGLES:
            mApiEnum = EGL_OPENGL_ES_API;
            mApiBit = EGL_OPENGL_ES3_BIT;
            mRenderableBit = EGL_OPENGL_ES2_BIT;
            break;
        default:
            DAWN_UNREACHABLE();
    }
}

DisplayEGL::~DisplayEGL() {
    if (mDisplay != EGL_NO_DISPLAY) {
        // Note that we don't call eglTerminate on purpose here. Calls to eglGetDisplay may return
        // the same display multiple times in which case eglInitialize is a noop (if the display is
        // already initialized) and eglTerminate on one of the handles would terminate the
        // EGLDisplay for everyone.
        mDisplay = EGL_NO_DISPLAY;
    }
}

MaybeError DisplayEGL::LoadEGL(const char* libName, std::span<const std::string> searchPaths) {
    std::string err;
    if (!mLib.Open(libName, searchPaths, &err)) {
        return DAWN_FORMAT_INTERNAL_ERROR("Failed to load %s: \"%s\".", libName, err.c_str());
    }

    EGLGetProcProc getProc;
    if (!mLib.GetProc(&getProc, "eglGetProcAddress")) {
        return DAWN_FORMAT_INTERNAL_ERROR("Couldn't get \"eglGetProcAddress\" from %s.", libName);
    }
    return mFunctions.LoadClientProcs(getProc);
}

MaybeError DisplayEGL::InitializeWithSurface(const Surface* surface) {
#if defined(DAWN_USE_X11) || defined(DAWN_USE_WAYLAND)
    EGLExt platformKHR;
    EGLExt platformEXT;
    const X11WindowInfo* x11Window = nullptr;
#if defined(DAWN_USE_X11)
    std::optional<X11WindowInfo> windowInfo;
#endif
    switch (surface->GetType()) {
#if defined(DAWN_USE_X11)
        case Surface::Type::XlibWindow: {
            windowInfo = GetX11WindowInfo(surface);
            if (!windowInfo) {
                return DAWN_FORMAT_INTERNAL_ERROR("Couldn't query X11 window attributes for %s.",
                                                  surface);
            }
            mX11Screen = windowInfo->screen;
            x11Window = &*windowInfo;
            mNativeDisplay = surface->GetXDisplay();
            mPlatform = EGL_PLATFORM_X11_KHR;
            platformKHR = EGLExt::PlatformX11KHR;
            platformEXT = EGLExt::PlatformX11EXT;
            break;
        }
#endif
#if defined(DAWN_USE_WAYLAND)
        case Surface::Type::WaylandSurface:
            mNativeDisplay = surface->GetWaylandDisplay();
            mPlatform = EGL_PLATFORM_WAYLAND_KHR;
            platformKHR = EGLExt::PlatformWaylandKHR;
            platformEXT = EGLExt::PlatformWaylandEXT;
            break;
#endif
        default:
            return DAWN_FORMAT_INTERNAL_ERROR("%s does not use a supported EGL platform.", surface);
    }

    EGLDisplay display;
    if (egl->HasExt(platformKHR) && egl->GetPlatformDisplay && egl->CreatePlatformWindowSurface) {
        // The EXT and KHR platforms use the same enumerants, but EGL 1.5 takes EGLAttrib arrays.
        const EGLAttrib attribs[] = {EGL_PLATFORM_X11_SCREEN_KHR, mX11Screen, EGL_NONE};
        display = egl->GetPlatformDisplay(mPlatform, mNativeDisplay,
                                           mPlatform == EGL_PLATFORM_X11_KHR ? attribs : nullptr);
    } else if (egl->HasExt(platformEXT) && egl->HasExt(EGLExt::PlatformBaseEXT)) {
        mUsePlatformBaseEXT = true;
        const EGLint attribs[] = {EGL_PLATFORM_X11_SCREEN_EXT, mX11Screen, EGL_NONE};
        display = egl->GetPlatformDisplayEXT(
            mPlatform, mNativeDisplay, mPlatform == EGL_PLATFORM_X11_EXT ? attribs : nullptr);
    } else {
        return DAWN_FORMAT_INTERNAL_ERROR("EGL does not support the native platform for %s.",
                                          surface);
    }

    DAWN_TRY(CheckEGL(egl.get(), display != EGL_NO_DISPLAY,
                      mUsePlatformBaseEXT ? "eglGetPlatformDisplayEXT" : "eglGetPlatformDisplay"));

#if defined(DAWN_USE_WAYLAND)
    if (mPlatform == EGL_PLATFORM_WAYLAND_KHR) {
        constexpr char kWaylandEGLLib[] = "libwayland-egl.so.1";
        std::string err;
        if (!mWaylandEGL.Open(kWaylandEGLLib, &err)) {
            return DAWN_FORMAT_INTERNAL_ERROR("Failed to load %s: \"%s\".", kWaylandEGLLib, err);
        }
        if (!mWaylandEGL.GetProc(&mCreateWaylandWindow, "wl_egl_window_create") ||
            !mWaylandEGL.GetProc(&mResizeWaylandWindow, "wl_egl_window_resize") ||
            !mWaylandEGL.GetProc(&mDestroyWaylandWindow, "wl_egl_window_destroy")) {
            return DAWN_FORMAT_INTERNAL_ERROR("Couldn't load wl_egl_window functions from %s.",
                                              kWaylandEGLLib);
        }
    }
#endif
    DAWN_TRY(Initialize(display));
    if (!egl->HasExt(EGLExt::NoConfigContext)) {
        EGLint surfaceType = EGL_WINDOW_BIT;
        if (!egl->HasExt(EGLExt::SurfacelessContext)) {
            surfaceType |= EGL_PBUFFER_BIT;
        }
        // The same config must work for the context, the native window, and (if required) the
        // offscreen pbuffer. For X11 that also means honoring the discovery window's visual.
        mContextWindowConfig = ChooseConfigImpl(surfaceType, wgpu::TextureFormat::RGBA8Unorm,
                                                wgpu::TextureFormat::Undefined, true, x11Window);
        if (mContextWindowConfig == kNoConfig) {
            return DAWN_FORMAT_INTERNAL_ERROR("Couldn't find a compatible EGLConfig for %s.",
                                              surface);
        }
    }
    return {};
#else
    return DAWN_FORMAT_INTERNAL_ERROR("%s does not use a supported EGL platform.", surface);
#endif
}

MaybeError DisplayEGL::Initialize(EGLDisplay display) {
    DAWN_TRY(CheckEGL(egl.get(), display != EGL_NO_DISPLAY, "eglGetDisplay"));
    mDisplay = display;
    DAWN_TRY(mFunctions.LoadDisplayProcs(mDisplay));

    // We require at least EGL 1.4.
    DAWN_INVALID_IF(
        egl->GetMajorVersion() < 1 || (egl->GetMajorVersion() == 1 && egl->GetMinorVersion() < 4),
        "EGL version (%u.%u) must be at least 1.4", egl->GetMajorVersion(), egl->GetMinorVersion());

    // Verify that the EGL display supports the requested client API. While this is not strictly
    // necessary, it does prevent flaky EGL_BAD_PARAMETER logs which can be red herrings when
    // debugging test failures.
    const char* rawClientAPIs = egl->QueryString(mDisplay, EGL_CLIENT_APIS);
    if (rawClientAPIs != nullptr) {
        absl::flat_hash_set<std::string_view> clientAPIs = absl::StrSplit(rawClientAPIs, " ");
        const char* targetAPI = (mApiEnum == EGL_OPENGL_API) ? "OpenGL" : "OpenGL_ES";
        DAWN_INVALID_IF(!clientAPIs.contains(targetAPI),
                        "EGL display does not support requested client API '%s' (supported: %s).",
                        targetAPI, rawClientAPIs);
    }

    return {};
}

EGLDisplay DisplayEGL::GetDisplay() const {
    return mDisplay;
}

EGLint DisplayEGL::GetAPIEnum() const {
    return mApiEnum;
}

EGLint DisplayEGL::GetAPIBit() const {
    return mApiBit;
}

absl::Span<const wgpu::TextureFormat> DisplayEGL::GetPotentialSurfaceFormats() const {
    static constexpr wgpu::TextureFormat kFormatWhenConfigRequired[] = {
        wgpu::TextureFormat::RGBA8Unorm};
    static constexpr wgpu::TextureFormat kFormatsWithNoConfigContext[] = {
        wgpu::TextureFormat::RGBA8Unorm, wgpu::TextureFormat::RGBA8UnormSrgb,
        wgpu::TextureFormat::RGB10A2Unorm, wgpu::TextureFormat::RGBA16Float};

    // Limit native Linux windows to the RGBA8 presentation path. In particular, advertising
    // EGL_KHR_gl_colorspace does not guarantee that a window config supports an sRGB surface.
    if (!UsesPlatformDisplay() && egl->HasExt(EGLExt::NoConfigContext)) {
        return {kFormatsWithNoConfigContext};
    }
    return {kFormatWhenConfigRequired};
}

EGLConfig DisplayEGL::ChooseConfig(EGLint surfaceType,
                                   wgpu::TextureFormat color,
                                   wgpu::TextureFormat depthStencil) const {
    if (mContextWindowConfig != kNoConfig && color == wgpu::TextureFormat::RGBA8Unorm &&
        depthStencil == wgpu::TextureFormat::Undefined &&
        (surfaceType == EGL_WINDOW_BIT ||
         (surfaceType == EGL_PBUFFER_BIT && !egl->HasExt(EGLExt::SurfacelessContext)))) {
        return mContextWindowConfig;
    }
    return ChooseConfigImpl(surfaceType, color, depthStencil, false);
}

EGLConfig DisplayEGL::ChooseConfigForSurface(const Surface* surface,
                                             wgpu::TextureFormat color) const {
    // Limit native Linux windows to the RGBA8 presentation path. In particular, advertising
    // EGL_KHR_gl_colorspace does not guarantee that a window config supports an sRGB surface.
    if (UsesPlatformDisplay() && color != wgpu::TextureFormat::RGBA8Unorm) {
        return kNoConfig;
    }

    switch (surface->GetType()) {
#if defined(DAWN_USE_X11)
        case Surface::Type::XlibWindow: {
            if (!UsesPlatformDisplay()) {
                // Preserve use of the legacy window API with default and proc-injected displays.
                return ChooseConfig(EGL_WINDOW_BIT, color);
            }
            if (mPlatform != EGL_PLATFORM_X11_KHR || mNativeDisplay != surface->GetXDisplay()) {
                return kNoConfig;
            }
            auto windowInfo = GetX11WindowInfo(surface);
            if (!windowInfo || windowInfo->screen != mX11Screen) {
                return kNoConfig;
            }
            if (mContextWindowConfig != kNoConfig) {
                EGLint visualId;
                if (!egl->GetConfigAttrib(mDisplay, mContextWindowConfig, EGL_NATIVE_VISUAL_ID,
                                          &visualId) ||
                    (!windowInfo->HasExactVisual(visualId) &&
                     !windowInfo->HasEquivalentVisual(visualId))) {
                    return kNoConfig;
                }
                return mContextWindowConfig;
            }
            return ChooseConfigImpl(EGL_WINDOW_BIT, color, wgpu::TextureFormat::Undefined, true,
                                    &*windowInfo);
        }
#endif
#if defined(DAWN_USE_WAYLAND)
        case Surface::Type::WaylandSurface:
            if (mPlatform != EGL_PLATFORM_WAYLAND_KHR ||
                mNativeDisplay != surface->GetWaylandDisplay()) {
                return kNoConfig;
            }
            if (mContextWindowConfig != kNoConfig) {
                return mContextWindowConfig;
            }
            return ChooseConfigImpl(EGL_WINDOW_BIT, color, wgpu::TextureFormat::Undefined, true);
#endif
#if DAWN_PLATFORM_IS(ANDROID)
        case Surface::Type::AndroidWindow:
            return ChooseConfig(EGL_WINDOW_BIT, color);
#endif
#if defined(DAWN_ENABLE_BACKEND_METAL)
        case Surface::Type::MetalLayer:
            return ChooseConfig(EGL_WINDOW_BIT, color);
#endif
#if DAWN_PLATFORM_IS(WIN32)
        case Surface::Type::WindowsHWND:
            return ChooseConfig(EGL_WINDOW_BIT, color);
#endif
        default:
            return kNoConfig;
    }
}

bool DisplayEGL::UsesPlatformDisplay() const {
    return mPlatform != EGL_NONE;
}

MaybeError DisplayEGL::CreatePlatformWindowSurface(EGLConfig config,
                                                   void* window,
                                                   std::span<const EGLint> attribs,
                                                   EGLSurface* surface) const {
    DAWN_ASSERT(UsesPlatformDisplay());
    if (mUsePlatformBaseEXT) {
        *surface = egl->CreatePlatformWindowSurfaceEXT(mDisplay, config, window, attribs.data());
        return CheckEGL(egl.get(), *surface != EGL_NO_SURFACE, "eglCreatePlatformWindowSurfaceEXT");
    }

    absl::InlinedVector<EGLAttrib, 3> convertedAttribs(attribs.begin(), attribs.end());
    *surface = egl->CreatePlatformWindowSurface(mDisplay, config, window, convertedAttribs.data());
    return CheckEGL(egl.get(), *surface != EGL_NO_SURFACE, "eglCreatePlatformWindowSurface");
}

#if defined(DAWN_USE_WAYLAND)
wl_egl_window* DisplayEGL::CreateWaylandWindow(wl_surface* surface, int width, int height) const {
    return mCreateWaylandWindow(surface, width, height);
}

void DisplayEGL::ResizeWaylandWindow(wl_egl_window* window, int width, int height) const {
    mResizeWaylandWindow(window, width, height, 0, 0);
}

void DisplayEGL::DestroyWaylandWindow(wl_egl_window* window) const {
    mDestroyWaylandWindow(window);
}
#endif

EGLConfig DisplayEGL::ChooseConfigImpl(EGLint surfaceType,
                                       wgpu::TextureFormat color,
                                       wgpu::TextureFormat depthStencil,
                                       bool nativeWindow,
                                       [[maybe_unused]] const X11WindowInfo* x11Window) const {
    absl::InlinedVector<EGLint, 20> attribs;
    auto AddAttrib = [&](EGLint attrib, EGLint value) {
        attribs.push_back(attrib);
        attribs.push_back(value);
    };

    AddAttrib(EGL_SURFACE_TYPE, surfaceType);
    AddAttrib(EGL_RENDERABLE_TYPE, mRenderableBit);
    AddAttrib(EGL_CONFORMANT, mRenderableBit);

    EGLint rgbBits;
    EGLint alphaBits;
    switch (color) {
        case wgpu::TextureFormat::RGBA8UnormSrgb:
            if (!egl->HasExt(EGLExt::GLColorSpace)) {
                return kNoConfig;
            }
            [[fallthrough]];
        case wgpu::TextureFormat::RGBA8Unorm:
            rgbBits = alphaBits = 8;
            break;

        case wgpu::TextureFormat::RGB10A2Unorm:
            rgbBits = 10;
            alphaBits = 2;
            break;

        case wgpu::TextureFormat::RGBA16Float:
            if (!egl->HasExt(EGLExt::PixelFormatFloat)) {
                return kNoConfig;
            }
            rgbBits = alphaBits = 16;
            AddAttrib(EGL_COLOR_COMPONENT_TYPE_EXT, EGL_COLOR_COMPONENT_TYPE_FLOAT_EXT);
            break;

        default:
            return kNoConfig;
    }

    // The intermediary WebGPU texture is RGBA, but opaque native windows can use an RGB config.
    AddAttrib(EGL_RED_SIZE, rgbBits);
    AddAttrib(EGL_BLUE_SIZE, rgbBits);
    AddAttrib(EGL_GREEN_SIZE, rgbBits);
    AddAttrib(EGL_ALPHA_SIZE, nativeWindow ? 0 : alphaBits);

    switch (depthStencil) {
        case wgpu::TextureFormat::Depth24PlusStencil8:
            AddAttrib(EGL_DEPTH_SIZE, 24);
            AddAttrib(EGL_STENCIL_SIZE, 8);
            break;
        case wgpu::TextureFormat::Depth16Unorm:
            AddAttrib(EGL_DEPTH_SIZE, 16);
            break;
        case wgpu::TextureFormat::Undefined:
            break;

        default:
            return kNoConfig;
    }

    // The attrib list is finished with an EGL_NONE tag.
    attribs.push_back(EGL_NONE);

    EGLint numConfigs = 0;
    if (!nativeWindow) {
        EGLConfig config = kNoConfig;
        if (!egl->ChooseConfig(mDisplay, attribs.data(), &config, 1, &numConfigs) ||
            numConfigs == 0) {
            return kNoConfig;
        }
        return config;
    }

    // eglChooseConfig treats channel sizes as minimums and does not filter by native visual ID.
    // Inspect all candidates to find one matching the window and the presentation blit exactly.
    if (!egl->ChooseConfig(mDisplay, attribs.data(), nullptr, 0, &numConfigs) || numConfigs == 0) {
        return kNoConfig;
    }
    std::vector<EGLConfig> configs(numConfigs);
    if (!egl->ChooseConfig(mDisplay, attribs.data(), configs.data(), numConfigs, &numConfigs)) {
        return kNoConfig;
    }

    EGLConfig equivalentVisualConfig = kNoConfig;
    for (EGLint i = 0; i < numConfigs; ++i) {
        EGLConfig config = configs[i];
        auto Matches = [&](EGLint attrib, EGLint expected) {
            EGLint value;
            return egl->GetConfigAttrib(mDisplay, config, attrib, &value) && value == expected;
        };
        if (!(Matches(EGL_RED_SIZE, rgbBits) && Matches(EGL_GREEN_SIZE, rgbBits) &&
              Matches(EGL_BLUE_SIZE, rgbBits) && Matches(EGL_SAMPLE_BUFFERS, 0) &&
              (Matches(EGL_ALPHA_SIZE, alphaBits) || Matches(EGL_ALPHA_SIZE, 0)))) {
            continue;
        }
#if defined(DAWN_USE_X11)
        if (x11Window != nullptr) {
            EGLint visualId;
            if (!egl->GetConfigAttrib(mDisplay, config, EGL_NATIVE_VISUAL_ID, &visualId)) {
                continue;
            }
            if (x11Window->HasExactVisual(visualId)) {
                return config;
            }
            if (equivalentVisualConfig == kNoConfig && x11Window->HasEquivalentVisual(visualId)) {
                equivalentVisualConfig = config;
            }
            continue;
        }
#endif
        return config;
    }
    return equivalentVisualConfig;
}

}  // namespace dawn::native::opengl
