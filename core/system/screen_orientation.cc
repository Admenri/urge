// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT

#include "core/system/screen_orientation.h"

#include <initializer_list>

#include "SDL3/SDL_hints.h"
#include "SDL3/SDL_stdinc.h"
#include "SDL3/SDL_system.h"
#include "core/common/android_stack.h"

namespace urge {

#if defined(SDL_PLATFORM_ANDROID)
namespace {

// Keep the command and the mode values in sync with URGEActivity.java.
constexpr Uint32 kSetScreenOrientationCommand = 0x8000;
constexpr int kLandscapeMode = 1;
constexpr int kPortraitMode = 2;

}  // namespace
#endif

const char* ScreenOrientationName(ScreenOrientation orientation) {
  switch (orientation) {
    case ScreenOrientation::kLandscape:
      return "landscape";
    case ScreenOrientation::kPortrait:
      return "portrait";
    case ScreenOrientation::kAuto:
      return "auto";
  }
  return "auto";
}

std::optional<ScreenOrientation> ParseScreenOrientation(
    std::string_view value) {
  for (auto orientation :
       {ScreenOrientation::kAuto, ScreenOrientation::kLandscape,
        ScreenOrientation::kPortrait}) {
    const std::string_view name = ScreenOrientationName(orientation);
    if (value.size() == name.size() &&
        SDL_strncasecmp(value.data(), name.data(), name.size()) == 0)
      return orientation;
  }
  return std::nullopt;
}

void SetScreenOrientationHint(ScreenOrientation orientation) {
#if defined(SDL_PLATFORM_ANDROID)
  if (orientation == ScreenOrientation::kAuto)
    return;

  const char* hint = orientation == ScreenOrientation::kLandscape
                         ? "LandscapeLeft LandscapeRight"
                         : "Portrait PortraitUpsideDown";
  SDL_SetHintWithPriority(SDL_HINT_ORIENTATIONS, hint, SDL_HINT_OVERRIDE);
#else
  (void)orientation;
#endif
}

bool RequestScreenOrientation(ScreenOrientation orientation) {
#if defined(SDL_PLATFORM_ANDROID)
  if (orientation == ScreenOrientation::kAuto)
    return false;

  // Writing the hint alone only affects future SDL window operations.
  const int mode = orientation == ScreenOrientation::kLandscape ? kLandscapeMode
                                                                : kPortraitMode;
  if (!OnAndroidThreadStack([mode] {
        return SDL_SendAndroidMessage(kSetScreenOrientationCommand, mode);
      }))
    return false;

  // A later SDL resizability change must not restore the startup orientation.
  SetScreenOrientationHint(orientation);
  return true;
#else
  (void)orientation;
  return false;
#endif
}

}  // namespace urge
