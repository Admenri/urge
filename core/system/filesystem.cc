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

#include "core/system/filesystem.h"

#include <limits>
#include <mutex>

#include "SDL3/SDL_error.h"
#include "SDL3/SDL_system.h"
#include "physfs.h"

#include "core/common/exception.h"
#include "core/system/archive.h"
#include "core/system/urge_bundle.h"

#if __ANDROID__
#include <jni.h>
#endif

#if defined(OS_EMSCRIPTEN)
#include <emscripten.h>

EM_JS(int, emjs_resolve_path, (const char* file_path, char* buffer, int capacity), {
  const resolved = window.resolveAsyncPath(UTF8ToString(file_path));
  if (!resolved) return 0;
  const bytes = new TextEncoder().encode(resolved);
  if (capacity < bytes.length + 1) return bytes.length + 1;
  HEAPU8.set(bytes, buffer);
  HEAPU8[buffer + bytes.length] = 0;
  return bytes.length + 1;
});

EM_JS(int, emjs_list_dir, (const char* dir_path, char* buffer, int capacity), {
  const children = window.listAsyncDir(UTF8ToString(dir_path));
  if (!children) return 0;
  const bytes = new TextEncoder().encode(children.join("\n"));
  if (capacity < bytes.length + 1) return bytes.length + 1;
  HEAPU8.set(bytes, buffer);
  HEAPU8[buffer + bytes.length] = 0;
  return bytes.length + 1;
});

EM_JS(bool, emjs_is_file_cached, (const char* file_path), {
  return window.isAsyncFileCached(UTF8ToString(file_path));
});

EM_JS(void, emjs_load_file_async, (const char* file_path), {
  Asyncify.handleSleep((wake_up) => {
    window.fetchLazyAsset(UTF8ToString(file_path), wake_up);
  });
});
#endif

namespace urge {

namespace {

void ToLower(std::string& str) {
  for (size_t i = 0; i < str.size(); ++i)
    str[i] = tolower(static_cast<unsigned char>(str[i]));
}

const char* FindFileExtName(const char* filename) {
  for (size_t i = strlen(filename); i > 0; --i) {
    if (filename[i] == '/')
      break;
    if (filename[i] == '.')
      return filename + i + 1;
  }

  return nullptr;
}

#if defined(OS_EMSCRIPTEN)
std::string ResolveAsyncPath(const std::string& path) {
  const int needed = emjs_resolve_path(path.c_str(), nullptr, 0);
  if (needed <= 0)
    return path;

  std::string buffer(needed, '\0');
  emjs_resolve_path(path.c_str(), buffer.data(), needed);
  buffer.pop_back();
  return buffer;
}

void EnsureAsyncFile(const std::string& path) {
  if (!emjs_is_file_cached(path.c_str()))
    emjs_load_file_async(path.c_str());
}

bool SameFileName(const std::string& lhs, const std::string& rhs) {
  if (lhs.size() != rhs.size())
    return false;

  for (size_t i = 0; i < lhs.size(); ++i)
    if (tolower(static_cast<unsigned char>(lhs[i])) !=
        tolower(static_cast<unsigned char>(rhs[i])))
      return false;

  return true;
}

void AppendAsyncDir(const std::string& dir, std::vector<std::string>& files) {
  const int needed = emjs_list_dir(dir.c_str(), nullptr, 0);
  if (needed <= 0)
    return;

  std::string buffer(needed, '\0');
  emjs_list_dir(dir.c_str(), buffer.data(), needed);
  buffer.pop_back();

  size_t begin = 0;
  while (begin < buffer.size()) {
    size_t end = buffer.find('\n', begin);
    if (end == std::string::npos)
      end = buffer.size();

    std::string name = buffer.substr(begin, end - begin);
    begin = end + 1;
    if (name.empty())
      continue;

    bool known = false;
    for (const auto& existing : files)
      if (SameFileName(existing, name)) {
        known = true;
        break;
      }

    if (!known)
      files.push_back(std::move(name));
  }
}
#endif

bool SetPhysFSError() {
  return SDL_SetError("%s", PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()));
}

// SDL destroys its stream even on a close error, but PhysFS keeps a file
// open if flushing the write failed. Keep only the raw handles until the
// next write attempt, and refuse to open more files while the error persists.
std::mutex pending_close_mutex;
std::vector<PHYSFS_File*> pending_closes;
bool retrying_closes = false;

bool CloseFile(PHYSFS_File* file) {
  if (PHYSFS_close(file))
    return true;

  SetPhysFSError();
  std::lock_guard lock(pending_close_mutex);
  pending_closes.push_back(file);
  return false;
}

bool RetryPendingCloses() {
  // PhysFS can call back into IOService while holding its own lock. Don't
  // hold our mutex across a call into PhysFS.
  std::vector<PHYSFS_File*> files;
  {
    std::lock_guard lock(pending_close_mutex);
    if (retrying_closes)
      return SDL_SetError("Previous writes are still being flushed");
    if (pending_closes.empty())
      return true;
    retrying_closes = true;
    files.swap(pending_closes);
  }

  bool ok = true;
  for (auto* file : files) {
    if (!CloseFile(file))
      ok = false;
  }

  std::lock_guard lock(pending_close_mutex);
  retrying_closes = false;
  return ok;
}

SDL_IOStream* WrapperRWops(PHYSFS_File* handle) {
  SDL_IOStreamInterface iface;
  SDL_INIT_INTERFACE(&iface);
  iface.size = [](void* userdata) -> Sint64 {
    auto* file = static_cast<PHYSFS_File*>(userdata);
    const auto size = PHYSFS_fileLength(file);
    if (size < 0)
      SetPhysFSError();
    return size;
  };
  iface.seek = [](void* userdata, Sint64 offset, SDL_IOWhence whence) -> Sint64 {
    auto* file = static_cast<PHYSFS_File*>(userdata);
    Sint64 base = 0;
    switch (whence) {
      case SDL_IO_SEEK_SET:
        break;
      case SDL_IO_SEEK_CUR:
        base = PHYSFS_tell(file);
        break;
      case SDL_IO_SEEK_END:
        base = PHYSFS_fileLength(file);
        break;
      default:
        SDL_SetError("invalid seek origin");
        return -1;
    }
    if (base < 0) {
      SetPhysFSError();
      return -1;
    }
    if (offset < -base || offset > std::numeric_limits<Sint64>::max() - base) {
      SDL_SetError("seek position is out of range");
      return -1;
    }
    const auto position = base + offset;
    if (!PHYSFS_seek(file, position)) {
      SetPhysFSError();
      return -1;
    }
    return position;
  };
  iface.read = [](void* userdata, void* buffer, size_t size,
                  SDL_IOStatus* status) -> size_t {
    auto* file = static_cast<PHYSFS_File*>(userdata);
    const auto read = PHYSFS_readBytes(file, buffer, size);
    if (read < 0) {
      *status = SDL_IO_STATUS_ERROR;
      SetPhysFSError();
      return 0;
    }
    if (static_cast<size_t>(read) < size && PHYSFS_eof(file))
      *status = SDL_IO_STATUS_EOF;
    return static_cast<size_t>(read);
  };
  iface.write = [](void* userdata, const void* buffer, size_t size,
                   SDL_IOStatus* status) -> size_t {
    auto* file = static_cast<PHYSFS_File*>(userdata);
    const auto written = PHYSFS_writeBytes(file, buffer, size);
    if (written < 0) {
      *status = SDL_IO_STATUS_ERROR;
      SetPhysFSError();
      return 0;
    }
    return static_cast<size_t>(written);
  };
  iface.flush = [](void* userdata, SDL_IOStatus*) {
    return PHYSFS_flush(static_cast<PHYSFS_File*>(userdata)) || SetPhysFSError();
  };
  iface.close = [](void* userdata) {
    return CloseFile(static_cast<PHYSFS_File*>(userdata));
  };

  auto* stream = SDL_OpenIO(&iface, handle);
  if (!stream)
    CloseFile(handle);
  return stream;
}

struct OpenReadEnumData {
  IOService::OpenCallback callback;
  std::string full_path;
  std::string dir_path;
  std::string file_name;
  size_t last_dot = std::string::npos;

  int match_count = 0;
  std::string physfs_error;

  OpenReadEnumData() = default;
};

PHYSFS_EnumerateCallbackResult OpenReadEnumCallback(void* data,
                                                    const char* origdir,
                                                    const char* fname) {
  OpenReadEnumData* enum_data = static_cast<OpenReadEnumData*>(data);
  std::string filename(fname);

  ToLower(filename);

  if (filename != enum_data->file_name) {
    std::string filename_noext = filename.substr(0, filename.rfind('.'));
    if (filename_noext != enum_data->file_name) {
      return PHYSFS_ENUM_OK;
    }
  }

  std::string fullpath;
  if (*origdir) {
    fullpath += std::string(origdir);
    fullpath += "/";
  }
  fullpath += fname;

  PHYSFS_File* file = PHYSFS_openRead(fullpath.c_str());
  if (!file) {
    enum_data->physfs_error = PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode());
    return PHYSFS_ENUM_ERROR;
  }

  SDL_IOStream* ops = WrapperRWops(file);
  if (!ops) {
    enum_data->physfs_error = std::format("could not open {}: {}", fullpath,
                                         SDL_GetError());
    return PHYSFS_ENUM_ERROR;
  }
  if (enum_data->callback(ops, FindFileExtName(filename.c_str()))) {
    enum_data->match_count++;
    return PHYSFS_ENUM_STOP;
  }

  return PHYSFS_ENUM_OK;
}

}

IOService::IOService(URGE_EXCEPT, const std::string& argv0) {
  const char* init_data = argv0.c_str();

#if defined(OS_ANDROID)
  PHYSFS_AndroidInit ainit;
  ainit.jnienv = SDL_GetAndroidJNIEnv();
  ainit.context = SDL_GetAndroidActivity();
  init_data = (const char*)&ainit;
#endif

  if (!PHYSFS_init(init_data)) {
    exception_state.Throw(ExceptionState::kIOError, "failed to init PHYSFS.");
    return;
  }
  archive::Register();
  if (!rgss_archive::Register())
    exception_state.Throw(ExceptionState::kIOError, "failed to register RGSS archivers.");
  if (!urge_bundle::Register())
    exception_state.Throw(ExceptionState::kIOError, "failed to register EDB archiver.");
}

IOService::~IOService() {
  archive::Unregister();
  RetryPendingCloses();
  // deinit takes over all remaining handles, even on a partial shutdown.
  pending_closes.clear();
  PHYSFS_deinit();
  urge_bundle::SetPassword("");
}

bool IOService::SetWritePath(const std::string& path) {
  return RetryPendingCloses() && PHYSFS_setWriteDir(path.c_str());
}

int32_t IOService::AddLoadPath(const std::string& new_path,
                               const std::string& mount_point,
                               bool append) {
  return PHYSFS_mount(new_path.c_str(), mount_point.c_str(), append);
}

bool IOService::MountArchive(const std::string& path, bool prepend) {
  if (rgss_archive::SupportsPath(path))
    return rgss_archive::Mount(path, prepend);
  return archive::Mount(path, prepend);
}

bool IOService::Exists(const std::string& filename) {
#if defined(OS_EMSCRIPTEN)
  return PHYSFS_exists(ResolveAsyncPath(filename).c_str());
#else
  return PHYSFS_exists(filename.c_str());
#endif
}

IOService::ReadPathKind IOService::StatReadPath(URGE_EXCEPT,
                                               const std::string& filename) {
#if defined(OS_EMSCRIPTEN)
  // An indexed lazy asset exists even before its bytes have been fetched.
  if (emjs_resolve_path(filename.c_str(), nullptr, 0) > 0)
    return ReadPathKind::kFile;
#endif
  (void)PHYSFS_getLastErrorCode();  // Clear any error left by an earlier operation.
  PHYSFS_Stat stat;
  if (PHYSFS_stat(filename.c_str(), &stat)) {
    return stat.filetype == PHYSFS_FILETYPE_REGULAR ? ReadPathKind::kFile
                                                   : ReadPathKind::kOther;
  }
  const auto error = PHYSFS_getLastErrorCode();
  // Native paths can contain syntax PhysicsFS does not support (e.g. '..').
  if (error == PHYSFS_ERR_OK || error == PHYSFS_ERR_NOT_FOUND ||
      error == PHYSFS_ERR_BAD_FILENAME)
    return ReadPathKind::kMissing;

  exception_state.Throw(ExceptionState::kStreamError, "{}: {}", filename,
                        PHYSFS_getErrorByCode(error));
  return ReadPathKind::kOther;
}

std::vector<std::string> IOService::EnumDir(const std::string& dir) {
  std::vector<std::string> files;

  PHYSFS_enumerate(
      dir.c_str(),
      [](void* data, const char* origdir,
         const char* fname) -> PHYSFS_EnumerateCallbackResult {
        std::vector<std::string>* files =
            static_cast<std::vector<std::string>*>(data);
        files->push_back(fname);
        return PHYSFS_ENUM_OK;
      },
      &files);

#if defined(OS_EMSCRIPTEN)
  AppendAsyncDir(dir, files);
#endif

  return files;
}

void IOService::OpenRead(URGE_EXCEPT, const std::string& file_path, OpenCallback callback) {
#if defined(OS_EMSCRIPTEN)
  const std::string resolved_path = ResolveAsyncPath(file_path);
  EnsureAsyncFile(resolved_path);
  const std::string& path = resolved_path;
#else
  const std::string& path = file_path;
#endif

  std::string dir, file;
  const size_t last_slash_pos = path.find_last_of('/');
  if (last_slash_pos != std::string::npos) {
    dir = path.substr(0, last_slash_pos);
    file = path.substr(last_slash_pos + 1);
  } else {
    file = path;
  }

  OpenReadEnumData data;
  data.callback = callback;
  data.full_path = path;
  data.dir_path = dir;
  data.file_name = file;
  ToLower(data.file_name);
  data.last_dot = file.rfind('.');

  PHYSFS_enumerate(dir.c_str(), OpenReadEnumCallback, &data);

  if (!data.physfs_error.empty()) {
    exception_state.Throw(ExceptionState::kIOError, data.physfs_error);
    return;
  }
  if (data.match_count <= 0) {
    exception_state.Throw(ExceptionState::kIOError,
                          "No file match: {}", file_path);
    return;
  }
}

SDL_IOStream* IOService::OpenReadRaw(URGE_EXCEPT, const std::string& filename) {
#if defined(OS_EMSCRIPTEN)
  const std::string resolved_path = ResolveAsyncPath(filename);
  EnsureAsyncFile(resolved_path);
  PHYSFS_File* file = PHYSFS_openRead(resolved_path.c_str());
#else
  PHYSFS_File* file = PHYSFS_openRead(filename.c_str());
#endif
  if (!file) {
    exception_state.Throw(ExceptionState::kIOError, "{}: {}",
                    PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()), filename);
    return {};
  }
  auto* stream = WrapperRWops(file);
  if (!stream)
    exception_state.Throw(ExceptionState::kIOError, "{}: {}", filename,
                          SDL_GetError());
  return stream;
}

SDL_IOStream* IOService::OpenWrite(URGE_EXCEPT, const std::string& filename) {
  if (!RetryPendingCloses()) {
    exception_state.Throw(ExceptionState::kStreamError,
                          "Cannot finish previous write: {}", SDL_GetError());
    return {};
  }
  PHYSFS_File* file = PHYSFS_openWrite(filename.c_str());
  if (!file) {
    exception_state.Throw(ExceptionState::kIOError, "{}: {}",
                    PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode()), filename);
    return {};
  }
  auto* stream = WrapperRWops(file);
  if (!stream)
    exception_state.Throw(ExceptionState::kIOError, "{}: {}", filename,
                          SDL_GetError());
  return stream;
}

}
