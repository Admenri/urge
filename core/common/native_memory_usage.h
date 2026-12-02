#pragma once

#include <atomic>
#include <cstdint>

namespace urge {

// Counts resource payloads outside the Ruby allocator. An object can be
// owned by a Ruby wrapper, another native object, or a deferred draw.
class NativeMemoryUsage {
 public:
  NativeMemoryUsage() = default;
  ~NativeMemoryUsage() { Set(0); }

  NativeMemoryUsage(const NativeMemoryUsage&) = delete;
  NativeMemoryUsage& operator=(const NativeMemoryUsage&) = delete;

  void Set(std::uint64_t bytes) {
    if (bytes > bytes_)
      total_.fetch_add(bytes - bytes_, std::memory_order_relaxed);
    else if (bytes < bytes_)
      total_.fetch_sub(bytes_ - bytes, std::memory_order_relaxed);
    bytes_ = bytes;
  }

  static std::uint64_t Total() {
    return total_.load(std::memory_order_relaxed);
  }

 private:
  std::uint64_t bytes_ = 0;
  inline static std::atomic<std::uint64_t> total_{0};
};

}  // namespace urge
