// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT

#pragma once

#include "SDL3/SDL_platform.h"

namespace urge {

#if defined(SDL_PLATFORM_ANDROID)
extern "C" void urge_android_on_thread_stack(void (*call)(void*), void* arg);
#endif

// JNI entry requires the original thread stack even on the SDL main thread.
// The callback is synchronous and must not enter Ruby or throw across stacks.
template <typename F>
auto OnAndroidThreadStack(F call) {
#if defined(SDL_PLATFORM_ANDROID)
  struct Request {
    F& invoke;
    decltype(call()) result;
  } request{call, {}};
  urge_android_on_thread_stack([](void* data) {
    auto& request = *static_cast<Request*>(data);
    request.result = request.invoke();
  }, &request);
  return request.result;
#else
  return call();
#endif
}

}  // namespace urge
