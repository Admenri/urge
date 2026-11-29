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

#include "core/audio/decoders/decoder.h"

#include <algorithm>
#include <limits>

#define DR_MP3_NO_STDIO
#define DR_MP3_FLOAT_OUTPUT
#define DR_MP3_IMPLEMENTATION
#include "third_party/dr_mp3/dr_mp3.h"

namespace urge::audioformat {
namespace {
struct FrameHeader {
  uint32_t rate = 0, channels = 0, frames = 0;
  size_t bytes = 0, minimumBytes = 0, sideInfoBytes = 0;
  bool crc = false;
};

bool ParseHeader(std::span<const uint8_t> bytes, FrameHeader& header) {
  if (bytes.size() < 4 || bytes[0] != 0xff || (bytes[1] & 0xe0) != 0xe0)
    return false;
  unsigned version = (bytes[1] >> 3) & 3;
  unsigned layer = (bytes[1] >> 1) & 3;
  unsigned bitrate = bytes[2] >> 4;
  unsigned rate = (bytes[2] >> 2) & 3;
  // Free-format and other MPEG layers remain available through miniaudio.
  if (version == 1 || layer != 1 || bitrate == 0 || bitrate == 15 ||
      rate == 3 || (bytes[3] & 3) == 2)
    return false;
  constexpr uint32_t kRates[] = {44100, 48000, 32000};
  constexpr uint32_t kMPEG1Rates[] = {0,   32,  40,  48,  56,  64,  80,  96,
                                     112, 128, 160, 192, 224, 256, 320};
  constexpr uint32_t kMPEG2Rates[] = {0,  8,  16, 24, 32, 40, 48, 56,
                                     64, 80, 96, 112, 128, 144, 160};
  bool mpeg1 = version == 3;
  uint32_t coefficient = mpeg1 ? 144000 : 72000;
  header.rate = kRates[rate] / (mpeg1 ? 1 : version == 2 ? 2 : 4);
  header.channels = (bytes[3] >> 6) == 3 ? 1 : 2;
  header.frames = mpeg1 ? 1152 : 576;
  header.bytes = coefficient * (mpeg1 ? kMPEG1Rates[bitrate]
                                       : kMPEG2Rates[bitrate]) /
                     header.rate +
                 ((bytes[2] >> 1) & 1);
  header.minimumBytes = coefficient * (mpeg1 ? 32 : 8) / header.rate;
  header.sideInfoBytes = mpeg1 ? (header.channels == 1 ? 17 : 32)
                              : (header.channels == 1 ? 9 : 17);
  header.crc = (bytes[1] & 1) == 0;
  return true;
}

bool AudioOffset(std::span<const uint8_t> bytes, size_t& offset) {
  offset = 0;
  if (bytes.size() < 3 || bytes[0] != 'I' || bytes[1] != 'D' ||
      bytes[2] != '3')
    return true;
  if (bytes.size() < 10 || bytes[3] < 2 || bytes[3] > 4 || bytes[4] == 255 ||
      ((bytes[6] | bytes[7] | bytes[8] | bytes[9]) & 0x80))
    return false;
  size_t tagBytes = (size_t(bytes[6]) << 21) | (size_t(bytes[7]) << 14) |
                    (size_t(bytes[8]) << 7) | bytes[9];
  offset = 10 + tagBytes + ((bytes[5] & 0x10) ? 10 : 0);
  return offset <= bytes.size();
}

uint32_t BigEndian32(std::span<const uint8_t> bytes) {
  return (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16) |
         (uint32_t(bytes[2]) << 8) | bytes[3];
}

// Reject implausible/truncated metadata before trusting the fast length path.
// Delay and padding themselves are interpreted exclusively by dr_mp3.
bool ValidateXing(std::span<const uint8_t> bytes,
                  const FrameHeader& header,
                  bool& tagged) {
  tagged = false;
  size_t offset = 4 + (header.crc ? 2 : 0) + header.sideInfoBytes;
  auto frame = bytes.first(header.bytes);
  if (offset + 4 > frame.size())
    return true;
  auto tag = frame.subspan(offset);
  tagged = (tag[0] == 'X' && tag[1] == 'i' && tag[2] == 'n' && tag[3] == 'g') ||
           (tag[0] == 'I' && tag[1] == 'n' && tag[2] == 'f' && tag[3] == 'o');
  if (!tagged)
    return true;
  if (tag.size() < 8)
    return false;
  uint32_t flags = BigEndian32(tag.subspan(4));
  if (flags & ~uint32_t(15))
    return false;
  tag = tag.subspan(8);
  if (flags & 1) {
    if (tag.size() < 4)
      return false;
    uint32_t frames = BigEndian32(tag);
    // The Xing/Info frame is not included in its advertised audio frame count.
    if (frames == 0 || frames == 0xffffffff ||
        uint64_t(frames) + 1 > bytes.size() / header.minimumBytes)
      return false;
    tag = tag.subspan(4);
  }
  if (flags & 2) {
    if (tag.size() < 4)
      return false;
    uint32_t length = BigEndian32(tag);
    if (length < header.bytes || length > bytes.size())
      return false;
    tag = tag.subspan(4);
  }
  if (flags & 4) {
    if (tag.size() < 100)
      return false;
    tag = tag.subspan(100);
  }
  if (flags & 8) {
    if (tag.size() < 4)
      return false;
    tag = tag.subspan(4);
  }
  if (tag.empty())
    return false;
  if (tag[0]) {
    // dr_mp3 treats a nonzero encoder field as the LAME extension. Require a
    // complete, printable encoder identifier before using its trimming data.
    if (tag.size() < 36)
      return false;
    for (size_t i = 0; i < 9; ++i) {
      if (tag[i] && (tag[i] < 32 || tag[i] > 126))
        return false;
    }
  }
  return true;
}

class MP3Decoder final : public Decoder {
 public:
  ~MP3Decoder() override {
    if (initialized_)
      drmp3_uninit(&mp3_);
  }

  bool Open(std::span<const uint8_t> bytes) {
    size_t offset;
    FrameHeader header;
    // dr_mp3's memory decoder passes the remaining byte count through an int.
    if (bytes.size() > std::numeric_limits<int>::max() ||
        !AudioOffset(bytes, offset) ||
        !ParseHeader(bytes.subspan(offset), header) ||
        header.bytes > bytes.size() - offset)
      return false;
    bool tagged;
    if (!ValidateXing(bytes.subspan(offset), header, tagged) ||
        !drmp3_init_memory(&mp3_, bytes.data(), bytes.size(), nullptr))
      return false;
    initialized_ = true;
    if (mp3_.channels != header.channels || mp3_.sampleRate != header.rate ||
        mp3_.memory.currentReadPos != offset + header.bytes ||
        mp3_.streamStartOffset != offset + (tagged ? header.bytes : 0))
      return false;
    if (mp3_.totalPCMFrameCount == DRMP3_UINT64_MAX) {
      // Untagged files need one frame scan during initialization. Cache its
      // result in dr_mp3 too, so reads and Length share the same trimmed bounds.
      drmp3_uint64 rawFrames = 0;
      if (!drmp3_get_mp3_and_pcm_frame_count(&mp3_, nullptr, &rawFrames))
        return false;
      mp3_.totalPCMFrameCount = rawFrames;
    }
    uint64_t trim = uint64_t(mp3_.delayInPCMFrames) + mp3_.paddingInPCMFrames;
    if (mp3_.totalPCMFrameCount <= trim)
      return false;
    length_ = drmp3_get_pcm_frame_count(&mp3_);
    return length_ > 0;
  }

  size_t Read(float* output, size_t frames) override {
    uint64_t wanted = std::min<uint64_t>(frames, length_ - cursor_);
    wanted = std::min<uint64_t>(
        wanted, std::numeric_limits<size_t>::max() / sizeof(float) / Channels());
    size_t done = static_cast<size_t>(
        drmp3_read_pcm_frames_f32(&mp3_, wanted, output));
    cursor_ += done;
    return done;
  }

  bool Seek(uint64_t frame) override {
    if (frame > length_)
      return false;
    bool success = drmp3_seek_to_pcm_frame(&mp3_, frame) != 0;
    // Also report the actual cursor if a damaged stream stopped a seek early.
    cursor_ = mp3_.currentPCMFrame > mp3_.delayInPCMFrames
                  ? std::min<uint64_t>(length_, mp3_.currentPCMFrame -
                                                   mp3_.delayInPCMFrames)
                  : 0;
    return success;
  }

  uint64_t Cursor() const override { return cursor_; }
  uint64_t Length() const override { return length_; }
  uint32_t Rate() const override { return mp3_.sampleRate; }
  uint32_t Channels() const override { return mp3_.channels; }

 private:
  drmp3 mp3_{};
  uint64_t cursor_ = 0, length_ = 0;
  bool initialized_ = false;
};
}  // namespace

bool IsMP3(std::span<const uint8_t> bytes) {
  if (bytes.size() >= 3 && bytes[0] == 'I' && bytes[1] == 'D' && bytes[2] == '3')
    return true;
  FrameHeader header;
  return ParseHeader(bytes, header);
}

std::unique_ptr<Decoder> OpenMP3(std::span<const uint8_t> bytes,
                                 std::string& error) {
  auto decoder = std::make_unique<MP3Decoder>();
  if (!decoder->Open(bytes)) {
    error = "unsupported or invalid MP3 stream";
    return nullptr;
  }
  return decoder;
}
}  // namespace urge::audioformat
