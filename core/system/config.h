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

#include <string>
#include <utility>
#include <vector>

#include "core/common/definition.h"
#include "core/common/inirw.h"
#include "core/common/object.h"
#include "core/input/key_sym.h"
#include "core/system/screen_orientation.h"

namespace urge {

enum class WindowResizable {
  kNone,
  kFree,
  kRatio,
};

URGE_BINDING()
class Config : public Singleton<Config> {
 public:
  Config(URGE_EXCEPT, std::string inifile);

  URGE_BINDING()
  std::string GetValue(std::string section,
                       std::string key,
                       std::string defval = {});

  URGE_BINDING()
  void SetValue(std::string section, std::string key, std::string value);

  void SetCommandLine(int argc, char* argv[]);

  bool HasCommandLine(const std::string& token) const;

  struct {
    int32_t rgss = 0;
    std::string scripts = "Data/Scripts.rxdata";
    std::string title = "(*^▽^*)";
    std::string rtp;
    std::string rtp1;
    std::string rtp2;
    std::string rtp3;
  } game;

  struct {
    bool win_console = false;
  } platform;

  struct {
    std::string midi_soundfont;
    int32_t master_volume = 100;
    int32_t bgm_volume = 100;
    int32_t bgs_volume = 100;
    int32_t me_volume = 100;
    int32_t se_volume = 100;
    std::string output_device;
  } audio;

  struct {
    int32_t width = 640;
    int32_t height = 480;
    bool vsync = false;
    bool fullscreen = false;
    bool frame_skip = false;
    bool background_running = false;
    ScreenOrientation orientation = ScreenOrientation::kAuto;
    WindowResizable resizable = WindowResizable::kNone;
  } display;

  struct {
    std::string backend = {};
    bool sprite_batch = true;
    std::string present_sampler = "nearest";
    std::string upscaler = "off";
  } gfx;

  struct {
    bool pad_bindings = false;
    bool disable_f1 = false;
    bool disable_f2 = false;
  } input;

  std::vector<KeySym> key_bindings;

  std::vector<std::string> command_line;

 public:
  bool xp() const { return game.rgss == 1; }
  bool vx() const { return game.rgss == 2; }
  bool vxa() const { return game.rgss == 3; }

  // Writes back the fields that moved away from their loaded value; see
  // UpdateBaseline().
  void Save(URGE_EXCEPT);

  // Win32 profile APIs share the live parser so an external-style INI write
  // cannot be overwritten by the next configuration save.
  const std::string& filename() const { return inifile_; }
  std::string ReadProfileValue(std::string section,
                               std::string key,
                               const std::string& fallback) const;
  void WriteProfileValue(URGE_EXCEPT,
                         std::string section,
                         const std::string* key,
                         const std::string* value);

 private:
  void Load();
  void WriteIni(URGE_EXCEPT);
  // Captures every mapped field right after loading.  Save() writes a field
  // only when it differs from this snapshot, so values that Load() derived or
  // normalized stay out of the file, while explicit later changes are kept.
  void UpdateBaseline();

  std::string inifile_;
  ini::IniFile parser_;
  std::string encoding_ = "UTF-8";
  std::string bom_;
  std::string original_bytes_;
  std::string original_text_;
  bool save_enabled_ = false;
  std::vector<std::string> baseline_;
};

}
