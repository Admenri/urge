// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#ifndef SRC_DAWN_NATIVE_OPENGL_CONTEXTGL_H_
#define SRC_DAWN_NATIVE_OPENGL_CONTEXTGL_H_

#include <mutex>
#include <thread>

#include "src/dawn/native/Error.h"
#include "src/utils/non_movable.h"

namespace dawn::native::opengl {

// Common locking and restoration for EGL and native desktop GL contexts.
class ContextGL : NonMovable {
  public:
    virtual ~ContextGL() = default;
    bool IsInScopedMakeCurrent() const;
    void DeprecatedMakeCurrent();
    virtual void RequestRequiredExtensionsExplicitly() {}

  protected:
    struct State {
        void* context = nullptr;
        void* draw = nullptr;
        void* read = nullptr;
        void* display = nullptr;
        bool operator==(const State&) const = default;
    };

  public:
    class ScopedMakeCurrent {
      public:
        ScopedMakeCurrent() = default;
        ScopedMakeCurrent(ScopedMakeCurrent&& other);
        ScopedMakeCurrent& operator=(ScopedMakeCurrent&& other);
        ~ScopedMakeCurrent();
        MaybeError End();

      private:
        friend class ContextGL;
        ContextGL* mContext = nullptr;
        ContextGL* mPreviousScope = nullptr;
        State mPreviousState;
        bool mRestore = false;
        std::unique_lock<std::mutex> mLock;
    };

    ResultOrError<ScopedMakeCurrent> MakeCurrent();

  protected:
    explicit ContextGL(bool bindOnlyDuringUse);
    // Use the window drawable without changing the ordinary offscreen binding.
    ResultOrError<ScopedMakeCurrent> MakeCurrentForPresentation(void* drawable);

  private:
    ResultOrError<ScopedMakeCurrent> MakeCurrentImpl(void* drawable);
    virtual State GetCurrentState() const = 0;
    virtual State GetOffscreenState() const = 0;
    virtual MaybeError ApplyState(const State& state) = 0;

    std::mutex mMutex;
    const bool mBindOnlyDuringUse;
#if defined(DAWN_ENABLE_ASSERTS)
    std::thread::id mCurrentThread;
#endif
};

}  // namespace dawn::native::opengl

#endif  // SRC_DAWN_NATIVE_OPENGL_CONTEXTGL_H_
