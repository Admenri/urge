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
#include <map>
#include <string>
#include <vector>

#include "core/audio/audio_stream.h"
#include "core/canvas/bitmap.h"
#include "core/common/definition.h"
#include "core/common/object.h"
#include "core/common/refptr.h"
#if URGE_ENABLE_VIDEO
#include "core/common/native_memory_usage.h"
#include "core/video/video_player.h"
#endif
namespace urge {

URGE_BINDING()
class Video : public Object {
 public:
  URGE_BINDING()
  Video(URGE_EXCEPT, std::string filename);
  ~Video() override;

  URGE_BINDING()
  void Play();
  URGE_BINDING()
  void Pause();
  URGE_BINDING()
  void Stop();

  URGE_BINDING(Name : "end?")
  bool End();
  URGE_BINDING(Name : "playing?")
  bool IsPlaying();

  URGE_BINDING()
  void Seek(float pos);
  URGE_BINDING()
  float Tell();
  URGE_BINDING()
  float Duration();

  URGE_BINDING(Name : "audio_stream")
  RefPtr<AudioStream> GetAudioStream();

  std::map<std::string, std::string> PlayerInfo();

  URGE_BINDING()
  void Update();
  URGE_BINDING()
  void Render(URGE_EXCEPT, RefPtr<Bitmap> target);

 private:
#if URGE_ENABLE_VIDEO
  void SyncAudio();
  VideoPlayer player_;
  RefPtr<AudioStream> audio_;
  std::vector<uint8_t> scaled_;
  NativeMemoryUsage scaled_memory_;
  bool audio_align_ = false;
#endif
};

}
