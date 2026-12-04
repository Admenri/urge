// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#ifndef SRC_DAWN_NATIVE_OPENGL_CONTEXTWGL_H_
#define SRC_DAWN_NATIVE_OPENGL_CONTEXTWGL_H_

#include <memory>

#include "src/dawn/native/opengl/ContextGL.h"
#include "src/dawn/native/opengl/opengl_platform.h"
#include "src/utils/windows_with_undefs.h"
#include <GL/wgl.h>

namespace dawn::native::opengl {

class ContextWGL final : public ContextGL {
  public:
    static ResultOrError<std::unique_ptr<ContextWGL>> Create(POINT origin,
                                                             int pixelFormat,
                                                             bool robust);
    static AnyGLProc KHRONOS_APIENTRY GetProc(const char* name);
    ~ContextWGL() override;

    int GetPixelFormat() const;
    bool HasSwapControl() const;
    MaybeError SetSwapInterval(int interval);
    ResultOrError<ScopedMakeCurrent> MakeCurrentWithDC(HDC dc);

  private:
    ContextWGL();
    MaybeError Initialize(POINT origin, int pixelFormat, bool robust);
    State GetCurrentState() const override;
    State GetOffscreenState() const override;
    MaybeError ApplyState(const State& state) override;

    int mPixelFormat = 0;
    HPBUFFERARB mPbuffer = nullptr;
    HDC mPbufferDC = nullptr;
    HGLRC mContext = nullptr;
    PFNWGLRELEASEPBUFFERDCARBPROC mReleasePbufferDC = nullptr;
    PFNWGLDESTROYPBUFFERARBPROC mDestroyPbuffer = nullptr;
    bool mHasSwapControl = false;
};

MaybeError CheckWGL(bool result, const char* operation);

}  // namespace dawn::native::opengl

#endif  // SRC_DAWN_NATIVE_OPENGL_CONTEXTWGL_H_
