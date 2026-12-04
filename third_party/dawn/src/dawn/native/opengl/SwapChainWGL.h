// Copyright 2026 The Dawn & Tint Authors
// SPDX-License-Identifier: BSD-3-Clause

#ifndef SRC_DAWN_NATIVE_OPENGL_SWAPCHAINWGL_H_
#define SRC_DAWN_NATIVE_OPENGL_SWAPCHAINWGL_H_

#include "src/dawn/native/SwapChain.h"
#include "src/dawn/native/opengl/Forward.h"

namespace dawn::native::opengl {

class SwapChainWGL final : public SwapChainBase {
  public:
    static ResultOrError<Ref<SwapChainWGL>> Create(Device* device,
                                                  Surface* surface,
                                                  SwapChainBase* previousSwapChain,
                                                  const SurfaceConfiguration* config);
    ~SwapChainWGL() override;

  private:
    SwapChainWGL(Device* device, Surface* surface, const SurfaceConfiguration* config);
    MaybeError Initialize(SwapChainBase* previousSwapChain);
    MaybeError PresentImpl() override;
    ResultOrError<SwapChainTextureInfo> GetCurrentTextureImpl() override;
    void DetachFromSurfaceImpl() override;

    Ref<Texture> mTexture;
    Ref<TextureView> mTextureView;
};

}  // namespace dawn::native::opengl

#endif  // SRC_DAWN_NATIVE_OPENGL_SWAPCHAINWGL_H_
