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

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#if !defined(OS_EMSCRIPTEN)
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

#include "miniaudio.h"

#include "core/common/native_memory_usage.h"

namespace urge {

namespace audioformat {
struct SoundBank;
}

class AudioService;

enum class AudioBus {
  kBGM,
  kBGS,
  kME,
  kSE,
};

class AudioClip {
 public:
  AudioClip() = default;
  ~AudioClip();

  AudioClip(const AudioClip&) = delete;
  AudioClip& operator=(const AudioClip&) = delete;

  bool Open(AudioService* service,
            AudioBus bus,
            const std::string& filename,
            float pos = 0.0f);
  bool OpenMemory(AudioService* service,
                  AudioBus bus,
                  std::vector<uint8_t> bytes);
  void Close();

  bool IsOpen() const { return open_; }

  // Only valid on the audio thread after the sound has been attached.
  ma_sound* sound() { return &sound_; }

  // Snapshots refreshed by the audio thread, safe to read from anywhere.
  ma_uint64 cursor_frames() const {
    return cursor_frames_.load(std::memory_order_relaxed);
  }
  ma_uint64 length_frames() const {
    return length_frames_.load(std::memory_order_relaxed);
  }
  bool playing() const { return playing_.load(std::memory_order_relaxed); }
  bool at_end() const { return at_end_.load(std::memory_order_relaxed); }

 private:
  friend class AudioService;

  bool LoadFile(AudioService* service, const std::string& filename);
  // The decoder is private to the caller until Prepare attaches its sound.
  bool InitializeDecoder(AudioService* service,
                         const std::string& label,
                         float pos = 0.0f);
  bool Prepare(AudioService* service, AudioBus bus, const std::string& label);
  // Only after detaching the sound, or while the decoder is still private.
  void ReleaseDecoder();
  void RefreshState();
  // Runs on the audio thread when the service is torn down; the owner still
  // holds the clip and will see it closed.
  void ShutdownFromService();

  AudioService* service_ = nullptr;
  std::vector<uint8_t> bytes_;
  NativeMemoryUsage memory_usage_;
  ma_decoder decoder_ = {};
  ma_sound sound_ = {};
  bool decoder_ready_ = false;
  bool open_ = false;
  ma_uint64 initial_frame_ = 0;

  std::atomic<ma_uint64> cursor_frames_{0};
  std::atomic<ma_uint64> length_frames_{0};
  std::atomic<bool> playing_{false};
  std::atomic<bool> at_end_{false};
};

class AudioService {
 public:
  ~AudioService();

  AudioService(const AudioService&) = delete;
  AudioService& operator=(const AudioService&) = delete;

  static AudioService* Create(const std::string& output = {},
                              const std::string& midi_soundfont = {});
  bool SetupMIDI();

  void SetMasterVolume(int32_t volume);

  void SetBusVolume(AudioBus bus, int32_t volume);

  bool SetOutputDevice(const std::string& name);
  const std::string& output_device() const { return output_device_; }
  static std::vector<std::string> OutputDevices();

  // Stops the SDL device without tearing it down: no callback runs, so the
  // miniaudio engine and every stream on top of it stay frozen in place.
  void SetPaused(bool paused);
  bool paused() const { return paused_.load(std::memory_order_relaxed); }

  void Play(AudioBus bus,
            const std::string& filename,
            int32_t volume,
            int32_t pitch,
            float pos = 0.0f);
  void Stop(AudioBus bus);
  void Fade(AudioBus bus, int32_t time);
  float Pos(AudioBus bus);

  // The engine belongs to the audio thread on everything that can run one.
  // Post() runs WORK there without waiting; RunSync() waits and runs inline
  // when it is already on that thread (or when the platform is single
  // threaded). Unpublished decoders are prepared on the loading caller;
  // attached sounds and all mixer calls go through these two.
  void Post(std::function<void()> work);
  void RunSync(const std::function<void()>& work);
  bool OnAudioThread() const;

  void RegisterClip(AudioClip* clip);
  void UnregisterClip(AudioClip* clip);
  void RefreshClips();

  static constexpr int32_t kEngineSampleRate = 48000;
  static constexpr int32_t kEngineChannels = 2;

 private:
  friend class AudioClip;

  struct Kernel;

  AudioService();

  bool OpenOutput(const std::string& name);
  void CloseOutput();
  void StartWorker();
  void StopWorker();
  void WorkerLoop();
  void MixToStream();
  void PlaySE(const std::string& filename,
              int32_t volume,
              int32_t pitch,
              float pos);
  void ResumeBGMIfMEEnded();

  // Audio thread only.
  ma_engine* engine();
  ma_sound_group* bus(AudioBus bus);

  Kernel* kernel_ = nullptr;
  std::string output_device_;
  std::string midi_soundfont_;
  std::shared_ptr<const audioformat::SoundBank> midi_font_;
  bool midi_attempted_ = false;
  std::atomic<bool> paused_{false};

  // Audio thread only.  The destructor touches it after the thread is joined.
  std::vector<AudioClip*> clips_;
  std::vector<float> mix_buffer_;

#if !defined(OS_EMSCRIPTEN)
  std::thread thread_;
  std::mutex command_mutex_;
  std::condition_variable command_cv_;
  std::deque<std::function<void()>> commands_;
  std::atomic<bool> running_{false};
#endif
};

}
