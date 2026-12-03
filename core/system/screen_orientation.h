// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT

#pragma once

#include <optional>
#include <string_view>

namespace urge {

enum class ScreenOrientation { kAuto, kLandscape, kPortrait };

std::optional<ScreenOrientation> ParseScreenOrientation(std::string_view value);
const char* ScreenOrientationName(ScreenOrientation orientation);

// Sets SDL's orientation policy before window creation on Android. Auto leaves
// the existing SDL defaults and hints alone.
void SetScreenOrientationHint(ScreenOrientation orientation);

// Reports whether a request for landscape or portrait was queued.
bool RequestScreenOrientation(ScreenOrientation orientation);

}  // namespace urge
