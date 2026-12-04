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

#include "core/render/device.h"

#include <string>
#include <string_view>
#include <utility>

#include "SDL3/SDL_cpuinfo.h"
#include "SDL3/SDL_platform_defines.h"
#if defined(SDL_PLATFORM_MACOS)
#include "SDL3/SDL_metal.h"
#endif

#include "core/common/exception.h"
#include "core/common/logger.h"

namespace urge {

namespace {

wgpu::BackendType FromGFXBackend(std::string backend) {
  if (backend == "d3d11")
    return wgpu::BackendType::D3D11;
  if (backend == "d3d12")
    return wgpu::BackendType::D3D12;
  if (backend == "metal")
    return wgpu::BackendType::Metal;
  if (backend == "vulkan")
    return wgpu::BackendType::Vulkan;
  if (backend == "opengl")
    return wgpu::BackendType::OpenGL;
  if (backend == "opengles")
    return wgpu::BackendType::OpenGLES;
  return wgpu::BackendType::Undefined;
}

bool BackendAvailable(wgpu::BackendType backend) {
  switch (backend) {
    case wgpu::BackendType::Undefined:
#if defined(URGE_DAWN_D3D11)
    case wgpu::BackendType::D3D11:
#endif
#if defined(URGE_DAWN_D3D12)
    case wgpu::BackendType::D3D12:
#endif
#if defined(URGE_DAWN_METAL)
    case wgpu::BackendType::Metal:
#endif
#if defined(URGE_DAWN_VULKAN)
    case wgpu::BackendType::Vulkan:
#endif
#if defined(URGE_DAWN_DESKTOP_GL)
    case wgpu::BackendType::OpenGL:
#endif
#if defined(URGE_DAWN_OPENGLES)
    case wgpu::BackendType::OpenGLES:
#endif
#if defined(OS_EMSCRIPTEN)
    case wgpu::BackendType::WebGPU:
#endif
      return true;
    default:
      return false;
  }
}

std::string BackendName(wgpu::BackendType backend) {
  switch (backend) {
    case wgpu::BackendType::Null:
      return "Null";
    case wgpu::BackendType::WebGPU:
      return "WebGPU";
    case wgpu::BackendType::D3D11:
      return "D3D11";
    case wgpu::BackendType::D3D12:
      return "D3D12";
    case wgpu::BackendType::Metal:
      return "Metal";
    case wgpu::BackendType::Vulkan:
      return "Vulkan";
    case wgpu::BackendType::OpenGL:
      return "OpenGL";
    case wgpu::BackendType::OpenGLES:
      return "OpenGL ES";
    default:
      return "Unknown";
  }
}

}  // namespace

DeviceInfo QueryDeviceInfo(const wgpu::Adapter& adapter) {
  DeviceInfo info;

  wgpu::AdapterInfo adapter_info;
  adapter.GetInfo(&adapter_info);
  info.adapter_device = std::string_view(adapter_info.device);
  info.adapter_vendor = std::string_view(adapter_info.vendor);
  info.adapter_architecture = std::string_view(adapter_info.architecture);
  info.adapter_description = std::string_view(adapter_info.description);
  info.backend = BackendName(adapter_info.backendType);
  info.vendor_id = adapter_info.vendorID;
  info.device_id = adapter_info.deviceID;

  info.cpu_cores = SDL_GetNumLogicalCPUCores();
  info.system_ram_mb = static_cast<uint64_t>(SDL_GetSystemRAM());

  return info;
}

GPUDevice::GPUDevice(URGE_EXCEPT, SDL_Window* window, std::string backend) {
  // Emscripten yields to the browser while a timed WebGPU wait is pending.
  constexpr auto kTimedWaitAny = wgpu::InstanceFeatureName::TimedWaitAny;
  wgpu::InstanceDescriptor instance_desc;
  instance_desc.requiredFeatureCount = 1;
  instance_desc.requiredFeatures = &kTimedWaitAny;
  instance_ = wgpu::CreateInstance(&instance_desc);

  if (!instance_) {
    exception_state.Throw(ExceptionState::kGPUError,
                          "cannot create the WebGPU instance");
    return;
  }

  window_ = window;
  if (window_ != nullptr) {
    const char* driver = SDL_GetCurrentVideoDriver();
    LOGGER_INFO("[GPU] SDL video driver: {}", driver ? driver : "unavailable");
    if (!CreateSurfaceFromWindow()) {
      exception_state.Throw(ExceptionState::kGPUError,
                            "cannot create a WebGPU surface for SDL driver '{}'",
                            driver ? driver : "unavailable");
      return;
    }
  }

  CreateDevice(exception_state, backend);
}

GPUDevice::~GPUDevice() {
#if defined(SDL_PLATFORM_MACOS)
  // The surface retains the layer; release it before destroying SDL's view.
  surface_ = nullptr;
  if (metal_view_)
    SDL_Metal_DestroyView(metal_view_);
#endif
}

bool GPUDevice::CreateSurfaceFromWindow() {
  if (!window_)
    return false;

  wgpu::SurfaceDescriptor surface_desc;
#if defined(SDL_PLATFORM_EMSCRIPTEN)
  wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector canvas_source;
  canvas_source.selector = "#canvas";
  surface_desc.nextInChain = &canvas_source;
#elif defined(SDL_PLATFORM_WIN32)
  SDL_PropertiesID window_prop = SDL_GetWindowProperties(window_);
  wgpu::SurfaceSourceWindowsHWND win_hwnd;
  win_hwnd.hinstance = SDL_GetPointerProperty(
      window_prop, SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER, nullptr);
  win_hwnd.hwnd = SDL_GetPointerProperty(
      window_prop, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
  surface_desc.nextInChain = &win_hwnd;
#elif defined(SDL_PLATFORM_ANDROID)
  void* native =
      SDL_GetPointerProperty(SDL_GetWindowProperties(window_),
                             SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
  if (!native)
    return false;

  wgpu::SurfaceSourceAndroidNativeWindow android_source;
  android_source.window = native;
  surface_desc.nextInChain = &android_source;
  native_window_ = native;
#elif defined(SDL_PLATFORM_MACOS)
  if (!metal_view_)
    metal_view_ = SDL_Metal_CreateView(window_);
  if (!metal_view_)
    return false;
  wgpu::SurfaceSourceMetalLayer metal_source;
  metal_source.layer = SDL_Metal_GetLayer(metal_view_);
  if (!metal_source.layer)
    return false;
  surface_desc.nextInChain = &metal_source;
#elif defined(SDL_PLATFORM_LINUX)
  const SDL_PropertiesID window_prop = SDL_GetWindowProperties(window_);
  const char* driver = SDL_GetCurrentVideoDriver();
  // Keep both descriptors alive until CreateSurface below has consumed the
  // chain. Native handles are obtained from SDL, with no direct X11/Wayland
  // calls and no assumptions about which desktop session owns the window.
  wgpu::SurfaceSourceXlibWindow xlib_source;
  wgpu::SurfaceSourceWaylandSurface wayland_source;
  if (driver && SDL_strcmp(driver, "x11") == 0) {
    xlib_source.display = SDL_GetPointerProperty(
        window_prop, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    xlib_source.window = static_cast<uint64_t>(SDL_GetNumberProperty(
        window_prop, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
    if (!xlib_source.display || !xlib_source.window)
      return false;
    surface_desc.nextInChain = &xlib_source;
  } else if (driver && SDL_strcmp(driver, "wayland") == 0) {
    wayland_source.display = SDL_GetPointerProperty(
        window_prop, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    wayland_source.surface = SDL_GetPointerProperty(
        window_prop, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
    if (!wayland_source.display || !wayland_source.surface)
      return false;
    surface_desc.nextInChain = &wayland_source;
  } else {
    return false;
  }
#else
#error not support
#endif

  surface_ = instance_.CreateSurface(&surface_desc);
  if (surface_ != nullptr)
    ++surface_generation_;
  return surface_ != nullptr;
}

bool GPUDevice::RefreshSurface() {
#if defined(SDL_PLATFORM_ANDROID)
  void* native =
      SDL_GetPointerProperty(SDL_GetWindowProperties(window_),
                             SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);

  if (!native)
    return false;

  if (native == native_window_ && surface_)
    return true;

  LOGGER_INFO("[GPU] the window was replaced; rebuilding the swapchain");
  surface_ = nullptr;
  return CreateSurfaceFromWindow();
#else
  return true;
#endif
}

bool GPUDevice::WaitAny(wgpu::Future future) {
  return future.id &&
         instance_.WaitAny(future, UINT64_MAX) == wgpu::WaitStatus::Success;
}

void GPUDevice::CreateDevice(URGE_EXCEPT, std::string backend) {
  wgpu::BackendType requested = FromGFXBackend(backend);
  if (!BackendAvailable(requested)) {
    LOGGER_WARN(
        "[GPU] backend '{}' does not exist on this platform; "
        "using the default one",
        backend);
    requested = wgpu::BackendType::Undefined;
  }

  wgpu::RequestAdapterOptions adapter_request;
  adapter_request.backendType = requested;
  adapter_request.compatibleSurface = surface_;
  auto request_adapter = [&](wgpu::FeatureLevel level) {
    adapter_request.featureLevel = level;
    return WaitAny(instance_.RequestAdapter(
        &adapter_request, wgpu::CallbackMode::WaitAnyOnly,
        [this](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter,
               wgpu::StringView message) {
          if (status == wgpu::RequestAdapterStatus::Success) {
            adapter_ = std::move(adapter);
          } else if (status != wgpu::RequestAdapterStatus::CallbackCancelled) {
            LOGGER_WARN("[GPU] adapter request failed (status {}): {}",
                        static_cast<uint32_t>(status), std::string_view(message));
          }
        })) && adapter_ != nullptr;
  };

  // Dawn exposes OpenGL/ES adapters only in compatibility mode. Native auto
  // selection prefers a core adapter, then tries compatibility if necessary.
  const bool needs_compatibility = requested == wgpu::BackendType::OpenGL ||
                                   requested == wgpu::BackendType::OpenGLES;
  bool have_adapter = request_adapter(needs_compatibility
                                          ? wgpu::FeatureLevel::Compatibility
                                          : wgpu::FeatureLevel::Core);
#if !defined(OS_EMSCRIPTEN)
  if (!have_adapter && !needs_compatibility)
    have_adapter = request_adapter(wgpu::FeatureLevel::Compatibility);
#endif
  if (!have_adapter) {
    exception_state.Throw(ExceptionState::kGPUError,
                          "no WebGPU adapter is available on this device");
    return;
  }

  wgpu::Limits adapter_limits;
#if !defined(OS_EMSCRIPTEN)
  wgpu::CompatibilityModeLimits adapter_compat_limits;
  const bool compatibility = needs_compatibility ||
      !adapter_.HasFeature(wgpu::FeatureName::CoreFeaturesAndLimits);
  if (compatibility)
    adapter_limits.nextInChain = &adapter_compat_limits;
#endif
  if (adapter_.GetLimits(&adapter_limits) != wgpu::Status::Success ||
      !adapter_limits.maxTextureDimension2D) {
    exception_state.Throw(ExceptionState::kGPUError,
                          "could not query the GPU texture limits.");
    return;
  }

  // WebGPU otherwise enables only its default limit, even when the adapter
  // supports larger textures (e.g. tall RGSS pictures used for scrolling).
  wgpu::Limits required_limits;
  required_limits.maxTextureDimension2D = adapter_limits.maxTextureDimension2D;
#if !defined(OS_EMSCRIPTEN)
  wgpu::CompatibilityModeLimits required_compat_limits;
  // Sprite batching and Scene3D skinning each read one storage buffer in the
  // vertex shader. Compatibility devices default to zero even on capable GPUs.
  if (compatibility &&
      adapter_compat_limits.maxStorageBuffersInVertexStage != wgpu::kLimitU32Undefined &&
      adapter_compat_limits.maxStorageBuffersInVertexStage >= 1) {
    required_compat_limits.maxStorageBuffersInVertexStage = 1;
    required_limits.nextInChain = &required_compat_limits;
  }
#endif
  wgpu::DeviceDescriptor device_desc;
  device_desc.requiredLimits = &required_limits;
  // Callbacks can run on a GPU worker: record diagnostics without calling Ruby.
  device_desc.SetUncapturedErrorCallback(
      [](const wgpu::Device&, wgpu::ErrorType type, wgpu::StringView message) {
        LOGGER_ERROR("[GPU] validation/device error ({}): {}",
                     static_cast<uint32_t>(type), std::string_view(message));
      });
  device_desc.SetDeviceLostCallback(
      wgpu::CallbackMode::AllowSpontaneous,
      [](const wgpu::Device&, wgpu::DeviceLostReason reason,
         wgpu::StringView message) {
        if (reason == wgpu::DeviceLostReason::Destroyed ||
            reason == wgpu::DeviceLostReason::CallbackCancelled)
          return;
        LOGGER_ERROR("[GPU] device lost (reason {}): {}",
                     static_cast<uint32_t>(reason), std::string_view(message));
      });
  const bool device_ready = WaitAny(adapter_.RequestDevice(
      &device_desc, wgpu::CallbackMode::WaitAnyOnly,
      [this](wgpu::RequestDeviceStatus status, wgpu::Device device,
             wgpu::StringView message) {
        if (status == wgpu::RequestDeviceStatus::Success) {
          device_ = std::move(device);
        } else if (status != wgpu::RequestDeviceStatus::CallbackCancelled) {
          LOGGER_ERROR("[GPU] device request failed (status {}): {}",
                       static_cast<uint32_t>(status), std::string_view(message));
        }
      }));

  wgpu::Limits device_limits;
  if (!device_ready || !device_ ||
      device_.GetLimits(&device_limits) != wgpu::Status::Success ||
      !device_limits.maxTextureDimension2D) {
    exception_state.Throw(
        ExceptionState::kGPUError,
        "could not create the GPU device or query its limits.");
    return;
  }
  limits_ = device_limits;
  max_texture_dimension_2d_ = device_limits.maxTextureDimension2D;
  LOGGER_INFO("[GPU] Maximum 2D texture dimension: {} (adapter: {})",
              max_texture_dimension_2d_, adapter_limits.maxTextureDimension2D);

#if !defined(OS_EMSCRIPTEN)
  device_.SetLoggingCallback([](wgpu::LoggingType type, wgpu::StringView message) {
    if (type == wgpu::LoggingType::Error)
      LOGGER_ERROR("[Dawn] {}", std::string_view(message));
    else if (type == wgpu::LoggingType::Warning)
      LOGGER_WARN("[Dawn] {}", std::string_view(message));
  });
#endif
  info_ = QueryDeviceInfo(adapter_);
  LOGGER_INFO("[GPU] Device: {} ({:#X})", info_.adapter_device, info_.device_id);
  LOGGER_INFO("[GPU] Vendor: {} ({:#X})", info_.adapter_vendor, info_.vendor_id);
  LOGGER_INFO("[GPU] Backend: {}", info_.backend);

  queue_ = device_.GetQueue();
}

}  // namespace urge
