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

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/common/definition.h"
#include "core/common/object.h"
#include "core/common/refptr.h"

namespace urge {

class Image;
class Rect;

URGE_BINDING()
class URGE : public Singleton<URGE> {
 public:
  URGE();
  ~URGE();

  URGE_BINDING(Name : "platform")
  std::string GetPlatform();

  URGE_BINDING()
  void SetWindowTitle(std::string title);

  URGE_BINDING()
  void SetWindowIcon(RefPtr<Image> icon);

  URGE_BINDING()
  void MoveWindow(int32_t width, int32_t height);
  URGE_BINDING()
  void MoveWindow(int32_t x, int32_t y, int32_t width, int32_t height);

  URGE_BINDING()
  RefPtr<Rect> GetWindowRect();

  /* Requests landscape or portrait on supported mobile platforms. Returns
   * whether the request was submitted, not whether rotation has finished. */
  URGE_BINDING()
  bool SetScreenOrientation(std::string orientation);

  URGE_BINDING()
  void OpenURL(std::string url);

  // Empty mount names the VFS root. append=false gives the new path priority.
  URGE_BINDING()
  bool AddLoadPath(std::string path, std::string mount, bool append);

  URGE_BINDING()
  bool RemoveLoadPath(std::string path);

  // Set before mounting EDB. Empty clears the password for future mounts.
  URGE_BINDING()
  bool SetBundlePassword(std::string password);

  /* SDL message box flag values, for the `flags` argument of MessageBox. */
  URGE_BINDING()
  enum MessageBoxFlags : int32_t {
    MESSAGEBOX_ERROR = 0x00000010,
    MESSAGEBOX_WARNING = 0x00000020,
    MESSAGEBOX_INFORMATION = 0x00000040,
    MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT = 0x00000080,
    MESSAGEBOX_BUTTONS_RIGHT_TO_LEFT = 0x00000100,
  };

  /* `buttons` holds the button labels in display order; an empty list means
   * one "OK" button.  `default_button` / `escape_button` are indices into that
   * list, or -1 for none.  `flags` is an OR of MessageBoxFlags.  Returns the
   * index of the clicked button, or -1 when the dialog could not be shown.
   * The one-argument form uses the window title and a single OK button. */
  URGE_BINDING(Name : "message_box")
  int32_t ShowMessageBox(std::string message);

  URGE_BINDING(Name : "message_box")
  int32_t ShowMessageBox(std::string title,
                         std::string message,
                         std::vector<std::string> buttons = {},
                         int32_t default_button = 0,
                         int32_t escape_button = -1,
                         int32_t flags = 0);

  URGE_BINDING()
  ATTR(std::string, Clipboard);
};

}
