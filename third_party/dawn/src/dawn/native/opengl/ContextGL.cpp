// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#include "src/dawn/native/opengl/ContextGL.h"

#include <utility>

namespace dawn::native::opengl {

namespace {
thread_local ContextGL* gCurrentScope = nullptr;
}  // namespace

ContextGL::ContextGL(bool bindOnlyDuringUse) : mBindOnlyDuringUse(bindOnlyDuringUse) {}

bool ContextGL::IsInScopedMakeCurrent() const {
    return gCurrentScope == this;
}

void ContextGL::DeprecatedMakeCurrent() {
    const State state = GetOffscreenState();
    if (GetCurrentState() != state) {
        IgnoreErrors(ApplyState(state));
    }
}

ContextGL::ScopedMakeCurrent::ScopedMakeCurrent(ScopedMakeCurrent&& other) {
    *this = std::move(other);
}

ContextGL::ScopedMakeCurrent& ContextGL::ScopedMakeCurrent::operator=(ScopedMakeCurrent&& other) {
    DAWN_ASSERT(!mContext);
    mContext = std::exchange(other.mContext, nullptr);
    mPreviousScope = other.mPreviousScope;
    mPreviousState = other.mPreviousState;
    mRestore = other.mRestore;
    mLock = std::move(other.mLock);
    return *this;
}

ContextGL::ScopedMakeCurrent::~ScopedMakeCurrent() {
    auto result = End();
    DAWN_ASSERT(result.IsSuccess());
    IgnoreErrors(std::move(result));
}

MaybeError ContextGL::ScopedMakeCurrent::End() {
    if (!mContext) {
        return {};
    }
    MaybeError result;
    if (mRestore) {
        result = mContext->ApplyState(mPreviousState);
    }
#if defined(DAWN_ENABLE_ASSERTS)
    if (mContext->mBindOnlyDuringUse ||
        (mRestore && mPreviousState.context != mContext->GetOffscreenState().context)) {
        mContext->mCurrentThread = {};
    }
#endif
    gCurrentScope = mPreviousScope;
    mContext = nullptr;
    mLock.unlock();
    return result;
}

ResultOrError<ContextGL::ScopedMakeCurrent> ContextGL::MakeCurrent() {
    if (IsInScopedMakeCurrent()) {
        return ScopedMakeCurrent{};
    }
    return MakeCurrentImpl(nullptr);
}

ResultOrError<ContextGL::ScopedMakeCurrent> ContextGL::MakeCurrentForPresentation(void* drawable) {
    DAWN_ASSERT(drawable != nullptr);
    DAWN_INVALID_IF(IsInScopedMakeCurrent(), "Cannot change drawables inside an OpenGL context scope.");
    return MakeCurrentImpl(drawable);
}

ResultOrError<ContextGL::ScopedMakeCurrent> ContextGL::MakeCurrentImpl(void* drawable) {
    ScopedMakeCurrent scoped;
    scoped.mLock = std::unique_lock(mMutex);
#if defined(DAWN_ENABLE_ASSERTS)
    DAWN_ASSERT(mCurrentThread == std::thread::id() || mCurrentThread == std::this_thread::get_id());
#endif
    auto target = GetOffscreenState();
    if (drawable) {
        target.draw = target.read = drawable;
    }
    scoped.mPreviousState = GetCurrentState();
    if (scoped.mPreviousState != target) {
        DAWN_TRY(ApplyState(target));
        scoped.mRestore = mBindOnlyDuringUse || drawable || gCurrentScope != nullptr;
    }
#if defined(DAWN_ENABLE_ASSERTS)
    mCurrentThread = std::this_thread::get_id();
#endif
    scoped.mContext = this;
    scoped.mPreviousScope = gCurrentScope;
    gCurrentScope = this;
    return scoped;
}

}  // namespace dawn::native::opengl
