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

#include "core/scene3d/forward_pipeline3d.h"

#include <algorithm>
#include <optional>

#include "core/common/exception.h"

namespace urge {

namespace {

constexpr char kSceneColor[] = "__forward_scene_color";
constexpr char kOutputPass[] = "__forward_aa_output";

constexpr char kOutputVertex[] = R"(
@vertex
fn vs_main(@builtin(vertex_index) index: u32) -> @builtin(position) vec4<f32> {
  return urge_fullscreen_position(index);
}
)";

constexpr char kResolveFragment[] = R"(
@group(2) @binding(0) var u_scene_color: texture_2d<f32>;

@fragment
fn fs_main(@builtin(position) pos: vec4<f32>) -> @location(0) vec4<f32> {
  return textureLoad(u_scene_color, vec2<i32>(pos.xy), 0);
}
)";

constexpr char kFxaaFragment[] = R"(
@group(2) @binding(0) var u_scene_color: texture_2d<f32>;
@group(2) @binding(1) var u_scene_sampler: sampler;

fn luma(rgb: vec3<f32>) -> f32 {
  return dot(rgb, vec3<f32>(0.299, 0.587, 0.114));
}

fn luma_at(pixel: vec2<i32>, upper: vec2<i32>) -> f32 {
  return luma(textureLoad(u_scene_color, clamp(pixel, vec2<i32>(0), upper), 0).rgb);
}

fn sample_color(uv: vec2<f32>, texel: vec2<f32>) -> vec3<f32> {
  // Limit the repeat sampler to the centers of the outermost texels.
  let inset = 0.5 * texel;
  return textureSampleLevel(u_scene_color, u_scene_sampler,
                            clamp(uv, inset, vec2<f32>(1.0) - inset), 0.0).rgb;
}

@fragment
fn fs_main(@builtin(position) pos: vec4<f32>) -> @location(0) vec4<f32> {
  let size = textureDimensions(u_scene_color);
  let upper = vec2<i32>(size) - vec2<i32>(1);
  let pixel = vec2<i32>(pos.xy);
  let center = textureLoad(u_scene_color, pixel, 0);
  let mid = luma(center.rgb);
  let nw = luma_at(pixel + vec2<i32>(-1, -1), upper);
  let ne = luma_at(pixel + vec2<i32>( 1, -1), upper);
  let sw = luma_at(pixel + vec2<i32>(-1,  1), upper);
  let se = luma_at(pixel + vec2<i32>( 1,  1), upper);
  let low = min(mid, min(min(nw, ne), min(sw, se)));
  let high = max(mid, max(max(nw, ne), max(sw, se)));
  if (high - low < max(0.03125, high * 0.125)) {
    return center;
  }

  let texel = vec2<f32>(1.0) / vec2<f32>(size);
  let uv = pos.xy * texel;
  let tangent = vec2<f32>((sw + se) - (nw + ne), (nw + sw) - (ne + se));
  let reduction = max((nw + ne + sw + se) / 32.0, 1.0 / 128.0);
  let span = clamp(tangent / (min(abs(tangent.x), abs(tangent.y)) + reduction),
                   vec2<f32>(-8.0), vec2<f32>(8.0)) * texel;
  let inner = 0.5 * (sample_color(uv - span / 6.0, texel) +
                     sample_color(uv + span / 6.0, texel));
  let outer = 0.5 * inner + 0.25 * (sample_color(uv - span / 2.0, texel) +
                                    sample_color(uv + span / 2.0, texel));
  let outer_luma = luma(outer);
  let rgb = select(outer, inner, outer_luma < low || outer_luma > high);
  return vec4<f32>(rgb, center.a);
}
)";

}  // namespace

ForwardPipeline3D::ForwardPipeline3D(URGE_EXCEPT) {
  Attr_ShadowSize(1024);

  shadow_pass_ = AddPass(exception_state, "shadow");
  shadow_pass_->Attr_DepthOnly(true);
  shadow_pass_->Attr_Cascades(4);
  shadow_pass_->SetColors({"shadow"});
  shadow_pass_->Attr_ClearFlags(3u);
  shadow_pass_->Attr_QueueMin(0);
  shadow_pass_->Attr_QueueMax(4000);
  shadow_pass_->Attr_Layers(0xFFFFFFFFu);

  opaque_pass_ = AddPass(exception_state, "opaque");
  opaque_pass_->SetTags({"opaque"});
  opaque_pass_->Attr_ClearFlags(3u);
  opaque_pass_->Attr_QueueMin(0);
  opaque_pass_->Attr_QueueMax(queue_split_ - 1);

  transparent_back_pass_ = AddPass(exception_state, "transparent_back");
  transparent_back_pass_->SetTags({"transparent"});
  transparent_back_pass_->Attr_ClearFlags(0u);
  transparent_back_pass_->Attr_QueueMin(queue_split_);
  transparent_back_pass_->Attr_QueueMax(4000);
  transparent_back_pass_->Attr_SortBackToFront(true);
  transparent_back_pass_->Attr_CullOverride(2);

  transparent_pass_ = AddPass(exception_state, "transparent");
  transparent_pass_->SetTags({"transparent"});
  transparent_pass_->Attr_ClearFlags(0u);
  transparent_pass_->Attr_QueueMin(queue_split_);
  transparent_pass_->Attr_QueueMax(4000);
  transparent_pass_->Attr_SortBackToFront(true);
  transparent_pass_->Attr_CullOverride(3);

  // Reserve this slot before any passes appended by a caller. Toggling AA
  // must not move the output pass after a later pass that draws to screen.
  aa_output_pass_ = AddPass(exception_state, kOutputPass);
  aa_output_pass_->Attr_Kind(
      static_cast<uint32_t>(RenderGraphPass3D::PassKind::Fullscreen));
  aa_output_pass_->BindTexture("u_scene_color", kSceneColor);
  aa_output_pass_->Attr_Enabled(false);
}

ForwardPipeline3D::~ForwardPipeline3D() = default;

void ForwardPipeline3D::SetAntialiasing(URGE_EXCEPT, uint32_t mode) {
  if (mode > static_cast<uint32_t>(Antialiasing::MSAA4X)) {
    exception_state.Throw(ExceptionState::kRGSSError,
                          "forward pipeline 3d: unknown antialiasing mode {}.",
                          mode);
    return;
  }

  const auto aa = static_cast<Antialiasing>(mode);
  if (aa == aa_)
    return;

  const bool enabled = aa != Antialiasing::Off;
  RefPtr<MaterialPass3D> output;
  if (enabled) {
    if (GetPass(kOutputPass).get() != aa_output_pass_.get() ||
        GetPass("opaque").get() != opaque_pass_.get()) {
      exception_state.Throw(ExceptionState::kRGSSError,
                            "forward pipeline 3d: antialiasing needs the "
                            "built-in opaque and AA output passes.");
      return;
    }
    output = MakeRefCounted<MaterialPass3D>(
        exception_state, kOutputPass, kOutputVertex,
        aa == Antialiasing::FXAA ? kFxaaFragment : kResolveFragment);
    if (exception_state.HadException())
      return;
    output->set_fullscreen(true);
    output->SetBlend("none");
    output->Attr_Cull(static_cast<uint32_t>(wgpu::CullMode::None));
    output->Attr_DepthTest(false);
    output->Attr_DepthWrite(false);
  }

  if (enabled)
    SetOutputColorTexture(kSceneColor, aa == Antialiasing::MSAA4X ? 4 : 1);
  else
    SetOutputColorTexture(kSceneColor, std::nullopt);
  const auto colors = enabled ? std::vector<std::string>{kSceneColor}
                              : std::vector<std::string>{};
  opaque_pass_->SetColors(colors);
  transparent_back_pass_->SetColors(colors);
  transparent_pass_->SetColors(colors);
  aa_output_pass_->SetMaterial(output);
  aa_output_pass_->Attr_Enabled(enabled);
  aa_ = aa;
}

void ForwardPipeline3D::SetCascades(int32_t count) {
  if (shadow_pass_)
    shadow_pass_->Attr_Cascades(count);
}

void ForwardPipeline3D::SetShadowDistance(float distance) {
  if (shadow_pass_)
    shadow_pass_->Attr_ShadowDistance(distance);
}

void ForwardPipeline3D::SetSplitLambda(float lambda) {
  if (shadow_pass_)
    shadow_pass_->Attr_SplitLambda(lambda);
}

void ForwardPipeline3D::SetCascadeFade(float fade) {
  if (shadow_pass_)
    shadow_pass_->Attr_CascadeFade(fade);
}

void ForwardPipeline3D::SetShadowEnabled(bool enabled) {
  if (shadow_pass_)
    shadow_pass_->Attr_Enabled(enabled);
}

void ForwardPipeline3D::SetQueueSplit(int32_t queue) {
  queue_split_ = std::max(1, queue);
  if (opaque_pass_)
    opaque_pass_->Attr_QueueMax(queue_split_ - 1);
  if (transparent_pass_)
    transparent_pass_->Attr_QueueMin(queue_split_);
  if (transparent_back_pass_)
    transparent_back_pass_->Attr_QueueMin(queue_split_);
}

}
