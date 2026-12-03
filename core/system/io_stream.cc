// Licensed under the MIT License <http://opensource.org/licenses/MIT>.
// SPDX-License-Identifier: MIT

#include "core/system/io_stream.h"

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

#include "SDL3/SDL_error.h"
#include "SDL3/SDL_filesystem.h"
#include "SDL3/SDL_iostream.h"

#include "core/common/exception.h"
#include "core/system/filesystem.h"

namespace urge {
namespace {

bool ValidFilename(const std::string& filename) {
  return !filename.empty() && filename.find('\0') == std::string::npos;
}

bool IsNativeRooted(const std::string& filename) {
#if defined(_WIN32)
  const auto is_slash = [](char ch) { return ch == '/' || ch == '\\'; };
  return is_slash(filename.front()) ||
         (filename.size() >= 3 && filename[1] == ':' && is_slash(filename[2]));
#else
  return filename.front() == '/';
#endif
}

std::string VirtualPath(std::string filename) {
#if defined(_WIN32)
  std::replace(filename.begin(), filename.end(), '\\', '/');
#endif
  const std::string_view path(filename);
  size_t start = 0;
  while (start != std::string::npos && path.substr(start).starts_with("./"))
    start = path.find_first_not_of('/', start + 1);
  return start == std::string::npos ? std::string() : filename.substr(start);
}

void ReportSDLError(URGE_EXCEPT, const char* operation) {
  const char* error = SDL_GetError();
  exception_state.Throw(ExceptionState::kStreamError, "{}: {}", operation,
                        *error ? error : "I/O operation failed");
}

}  // namespace

IOStream::~IOStream() {
  if (stream_)
    SDL_CloseIO(stream_);
}

bool IOStream::Exists(std::string filename) {
  if (!ValidFilename(filename))
    return false;

  if (auto* io = IOService::TryGet(); io && !IsNativeRooted(filename)) {
    ExceptionState probe;
    const auto kind = io->StatReadPath(probe, VirtualPath(filename));
    if (probe.HadException() || kind != IOService::ReadPathKind::kMissing)
      return kind == IOService::ReadPathKind::kFile;
  }

  SDL_PathInfo info;
  return SDL_GetPathInfo(filename.c_str(), &info) &&
         info.type == SDL_PATHTYPE_FILE;
}

RefPtr<IOStream> IOStream::FromFile(URGE_EXCEPT,
                                   std::string filename,
                                   std::string mode) {
  if (!ValidFilename(filename)) {
    exception_state.Throw(ExceptionState::kInvalidArgument, "invalid filename");
    return {};
  }
  if (mode != "rb" && mode != "wb") {
    exception_state.Throw(ExceptionState::kInvalidArgument,
                          "mode must be rb or wb");
    return {};
  }

  RefPtr<IOStream> result(new IOStream);
  result->writable_ = mode == "wb";
  result->readable_ = !result->writable_;
  auto* io = IOService::TryGet();
  bool use_native = true;
  if (!IsNativeRooted(filename)) {
    if (result->writable_ && !io) {
      exception_state.Throw(ExceptionState::kStreamError,
                            "PhysFS write directory is unavailable");
      return {};
    }
    if (io) {
      const std::string path = VirtualPath(filename);
      ExceptionState open_state;
      if (result->writable_) {
        use_native = false;
        result->stream_ = io->OpenWrite(open_state, path);
      } else {
        const auto kind = io->StatReadPath(exception_state, path);
        if (exception_state.HadException())
          return {};
        if (kind == IOService::ReadPathKind::kOther) {
          exception_state.Throw(ExceptionState::kStreamError,
                                "{} is not a regular file", filename);
          return {};
        }
        if (kind == IOService::ReadPathKind::kFile) {
          use_native = false;
          result->stream_ = io->OpenReadRaw(open_state, path);
        }
      }
      if (open_state.HadException()) {
        exception_state.Throw(ExceptionState::kStreamError, open_state.message());
        return {};
      }
    }
  }
  if (use_native)
    result->stream_ = SDL_IOFromFile(filename.c_str(), mode.c_str());
  if (!result->stream_) {
    exception_state.Throw(ExceptionState::kStreamError, "cannot open {}: {}",
                          filename, SDL_GetError());
    return {};
  }
  return result;
}

RefPtr<IOStream> IOStream::FromMemory(URGE_EXCEPT, std::string data) {
  RefPtr<IOStream> result(new IOStream);
  result->writable_ = true;
  result->stream_ = SDL_IOFromDynamicMem();
  if (!result->stream_) {
    ReportSDLError(exception_state, "open memory stream");
    return {};
  }
  result->Write(exception_state, std::move(data));
  if (!exception_state.HadException())
    result->Seek(exception_state, 0);
  return exception_state.HadException() ? RefPtr<IOStream>() : result;
}

bool IOStream::CheckOpen(URGE_EXCEPT) const {
  if (stream_)
    return true;
  exception_state.Throw(ExceptionState::kStreamError, "closed stream");
  return false;
}

int64_t IOStream::Seek(URGE_EXCEPT, int64_t offset, int32_t whence) {
  const int64_t length = Length(exception_state);
  if (length < 0)
    return -1;

  int64_t base;
  switch (whence) {
    case kSeekSet:
      base = 0;
      break;
    case kSeekCur:
      base = Tell(exception_state);
      if (base < 0)
        return -1;
      break;
    case kSeekEnd:
      base = length;
      break;
    default:
      exception_state.Throw(ExceptionState::kInvalidArgument, "invalid seek origin");
      return -1;
  }
  // Check before adding and before SDL can clamp an out-of-bounds memory seek.
  if (offset < -base || offset > length - base) {
    exception_state.Throw(ExceptionState::kInvalidArgument,
                          "seek position is outside the stream");
    return -1;
  }
  SDL_ClearError();
  const auto position = SDL_SeekIO(stream_, base + offset, SDL_IO_SEEK_SET);
  if (position < 0)
    ReportSDLError(exception_state, "seek stream");
  return position;
}

int64_t IOStream::Tell(URGE_EXCEPT) {
  if (!CheckOpen(exception_state))
    return -1;
  SDL_ClearError();
  const auto position = SDL_TellIO(stream_);
  if (position < 0)
    ReportSDLError(exception_state, "tell stream position");
  return position;
}

int64_t IOStream::Length(URGE_EXCEPT) {
  if (!CheckOpen(exception_state))
    return -1;
  // SDL's native seek makes pending writes visible to the size query.
  if (!readable_ && Tell(exception_state) < 0)
    return -1;
  SDL_ClearError();
  const auto length = SDL_GetIOSize(stream_);
  if (length < 0)
    ReportSDLError(exception_state, "get stream length");
  return length;
}

std::string IOStream::Read(URGE_EXCEPT, int64_t length) {
  if (!CheckOpen(exception_state))
    return {};
  if (!readable_) {
    exception_state.Throw(ExceptionState::kStreamError, "stream is not readable");
    return {};
  }
  if (length < -1) {
    exception_state.Throw(ExceptionState::kInvalidArgument, "invalid read length");
    return {};
  }

  std::string bytes;
  char buffer[8192];
  while (length != 0) {
    const size_t count = length < 0 ? sizeof(buffer)
        : static_cast<size_t>(std::min<int64_t>(length, sizeof(buffer)));
    const size_t read = SDL_ReadIO(stream_, buffer, count);
    const auto status = SDL_GetIOStatus(stream_);
    if ((status != SDL_IO_STATUS_READY && status != SDL_IO_STATUS_EOF) ||
        (!read && status != SDL_IO_STATUS_EOF)) {
      ReportSDLError(exception_state, "read stream");
      return {};
    }
    // The CRuby binding passes lengths to rb_enc_str_new as a signed long.
    if (read > static_cast<size_t>(std::numeric_limits<long>::max()) - bytes.size()) {
      exception_state.Throw(ExceptionState::kStreamError,
                            "read result is too large; use smaller reads");
      return {};
    }
    bytes.append(buffer, read);
    if (status == SDL_IO_STATUS_EOF)
      break;
    if (length > 0)
      length -= static_cast<int64_t>(read);
  }
  return bytes;
}

int64_t IOStream::Write(URGE_EXCEPT, std::string data) {
  if (!CheckOpen(exception_state))
    return -1;
  if (!writable_) {
    exception_state.Throw(ExceptionState::kStreamError, "stream is not writable");
    return -1;
  }
  if (data.empty())
    return 0;
  const auto written = SDL_WriteIO(stream_, data.data(), data.size());
  if (readable_ && written)
    UpdateMemoryUsage(SDL_GetIOSize(stream_));
  if (written != data.size() || SDL_GetIOStatus(stream_) != SDL_IO_STATUS_READY) {
    ReportSDLError(exception_state, "write stream");
    return -1;
  }
  return static_cast<int64_t>(written);
}

void IOStream::Flush(URGE_EXCEPT) {
  if (CheckOpen(exception_state) && writable_ && !SDL_FlushIO(stream_))
    ReportSDLError(exception_state, "flush stream");
}

void IOStream::Close(URGE_EXCEPT) {
  if (auto* stream = std::exchange(stream_, nullptr)) {
    if (!SDL_CloseIO(stream))
      ReportSDLError(exception_state, "close stream");
    UpdateMemoryUsage(0);
  }
}

void IOStream::UpdateMemoryUsage(uint64_t size) {
  memory_bytes_ = size;
  memory_usage_.Set(size);
}

}  // namespace urge
