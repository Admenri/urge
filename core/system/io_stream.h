// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <string>

#include "core/common/definition.h"
#include "core/common/native_memory_usage.h"
#include "core/common/object.h"

struct SDL_IOStream;

namespace urge {

// Binary streams for Ruby. IOService still owns the shared virtual filesystem.
URGE_BINDING()
class IOStream final : public Object {
 public:
  ~IOStream() override;

  URGE_BINDING(Name : "exist?")
  static bool Exists(std::string filename);

  URGE_BINDING()
  static RefPtr<IOStream> FromFile(URGE_EXCEPT,
                                  std::string filename,
                                  std::string mode = "rb");

  // Owns a writable copy of the bytes, independent of the Ruby string.
  URGE_BINDING()
  static RefPtr<IOStream> FromMemory(URGE_EXCEPT, std::string data = "");

  URGE_BINDING()
  enum SeekOrigin : int32_t {
    kSeekSet = 0,
    kSeekCur = 1,
    kSeekEnd = 2,
  };

  URGE_BINDING()
  int64_t Seek(URGE_EXCEPT, int64_t offset, int32_t whence = kSeekSet);

  URGE_BINDING()
  int64_t Tell(URGE_EXCEPT);

  URGE_BINDING()
  int64_t Length(URGE_EXCEPT);

  // -1 reads to EOF. A short read at EOF is not an error.
  URGE_BINDING(Binary : true)
  std::string Read(URGE_EXCEPT, int64_t length = -1);

  URGE_BINDING()
  int64_t Write(URGE_EXCEPT, std::string data);

  URGE_BINDING()
  void Flush(URGE_EXCEPT);

  URGE_BINDING()
  void Close(URGE_EXCEPT);

  URGE_BINDING(Name : "closed?")
  bool Closed() const { return !stream_; }

  uint64_t OwnedResourceBytes() const { return memory_bytes_; }

 private:
  IOStream() = default;

  bool CheckOpen(URGE_EXCEPT) const;
  void UpdateMemoryUsage(uint64_t size);

  SDL_IOStream* stream_ = nullptr;
  // File streams are either read-only or write-only; memory supports both.
  bool readable_ = true;
  bool writable_ = false;
  uint64_t memory_bytes_ = 0;
  NativeMemoryUsage memory_usage_;
};

}
