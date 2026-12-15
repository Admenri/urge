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

#include "core/scene/tilemap_xp.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/graphics/graphics.h"
#include "core/render/pipeline.h"

namespace urge {

namespace {

const glm::vec2 kAutotileSrcRegular[48][4] = {
    {{1.0f, 2.0f}, {1.5f, 2.0f}, {1.0f, 2.5f}, {1.5f, 2.5f}},
    {{2.0f, 0.0f}, {1.5f, 2.0f}, {1.0f, 2.5f}, {1.5f, 2.5f}},
    {{1.0f, 2.0f}, {2.5f, 0.0f}, {1.0f, 2.5f}, {1.5f, 2.5f}},
    {{2.0f, 0.0f}, {2.5f, 0.0f}, {1.0f, 2.5f}, {1.5f, 2.5f}},
    {{1.0f, 2.0f}, {1.5f, 2.0f}, {1.0f, 2.5f}, {2.5f, 0.5f}},
    {{2.0f, 0.0f}, {1.5f, 2.0f}, {1.0f, 2.5f}, {2.5f, 0.5f}},
    {{1.0f, 2.0f}, {2.5f, 0.0f}, {1.0f, 2.5f}, {2.5f, 0.5f}},
    {{2.0f, 0.0f}, {2.5f, 0.0f}, {1.0f, 2.5f}, {2.5f, 0.5f}},
    {{1.0f, 2.0f}, {1.5f, 2.0f}, {2.0f, 0.5f}, {1.5f, 2.5f}},
    {{2.0f, 0.0f}, {1.5f, 2.0f}, {2.0f, 0.5f}, {1.5f, 2.5f}},
    {{1.0f, 2.0f}, {2.5f, 0.0f}, {2.0f, 0.5f}, {1.5f, 2.5f}},
    {{2.0f, 0.0f}, {2.5f, 0.0f}, {2.0f, 0.5f}, {1.5f, 2.5f}},
    {{1.0f, 2.0f}, {1.5f, 2.0f}, {2.0f, 0.5f}, {2.5f, 0.5f}},
    {{2.0f, 0.0f}, {1.5f, 2.0f}, {2.0f, 0.5f}, {2.5f, 0.5f}},
    {{1.0f, 2.0f}, {2.5f, 0.0f}, {2.0f, 0.5f}, {2.5f, 0.5f}},
    {{2.0f, 0.0f}, {2.5f, 0.0f}, {2.0f, 0.5f}, {2.5f, 0.5f}},
    {{0.0f, 2.0f}, {0.5f, 2.0f}, {0.0f, 2.5f}, {0.5f, 2.5f}},
    {{0.0f, 2.0f}, {2.5f, 0.0f}, {0.0f, 2.5f}, {0.5f, 2.5f}},
    {{0.0f, 2.0f}, {0.5f, 2.0f}, {0.0f, 2.5f}, {2.5f, 0.5f}},
    {{0.0f, 2.0f}, {2.5f, 0.0f}, {0.0f, 2.5f}, {2.5f, 0.5f}},
    {{1.0f, 1.0f}, {1.5f, 1.0f}, {1.0f, 1.5f}, {1.5f, 1.5f}},
    {{1.0f, 1.0f}, {1.5f, 1.0f}, {1.0f, 1.5f}, {2.5f, 0.5f}},
    {{1.0f, 1.0f}, {1.5f, 1.0f}, {2.0f, 0.5f}, {1.5f, 1.5f}},
    {{1.0f, 1.0f}, {1.5f, 1.0f}, {2.0f, 0.5f}, {2.5f, 0.5f}},
    {{2.0f, 2.0f}, {2.5f, 2.0f}, {2.0f, 2.5f}, {2.5f, 2.5f}},
    {{2.0f, 2.0f}, {2.5f, 2.0f}, {2.0f, 0.5f}, {2.5f, 2.5f}},
    {{2.0f, 0.0f}, {2.5f, 2.0f}, {2.0f, 2.5f}, {2.5f, 2.5f}},
    {{2.0f, 0.0f}, {2.5f, 2.0f}, {2.0f, 0.5f}, {2.5f, 2.5f}},
    {{1.0f, 3.0f}, {1.5f, 3.0f}, {1.0f, 3.5f}, {1.5f, 3.5f}},
    {{2.0f, 0.0f}, {1.5f, 3.0f}, {1.0f, 3.5f}, {1.5f, 3.5f}},
    {{1.0f, 3.0f}, {2.5f, 0.0f}, {1.0f, 3.5f}, {1.5f, 3.5f}},
    {{2.0f, 0.0f}, {2.5f, 0.0f}, {1.0f, 3.5f}, {1.5f, 3.5f}},
    {{0.0f, 2.0f}, {2.5f, 2.0f}, {0.0f, 2.5f}, {2.5f, 2.5f}},
    {{1.0f, 1.0f}, {1.5f, 1.0f}, {1.0f, 3.5f}, {1.5f, 3.5f}},
    {{0.0f, 1.0f}, {0.5f, 1.0f}, {0.0f, 1.5f}, {0.5f, 1.5f}},
    {{0.0f, 1.0f}, {0.5f, 1.0f}, {0.0f, 1.5f}, {2.5f, 0.5f}},
    {{2.0f, 1.0f}, {2.5f, 1.0f}, {2.0f, 1.5f}, {2.5f, 1.5f}},
    {{2.0f, 1.0f}, {2.5f, 1.0f}, {2.0f, 0.5f}, {2.5f, 1.5f}},
    {{2.0f, 3.0f}, {2.5f, 3.0f}, {2.0f, 3.5f}, {2.5f, 3.5f}},
    {{2.0f, 0.0f}, {2.5f, 3.0f}, {2.0f, 3.5f}, {2.5f, 3.5f}},
    {{0.0f, 3.0f}, {0.5f, 3.0f}, {0.0f, 3.5f}, {0.5f, 3.5f}},
    {{0.0f, 3.0f}, {2.5f, 0.0f}, {0.0f, 3.5f}, {0.5f, 3.5f}},
    {{0.0f, 1.0f}, {2.5f, 1.0f}, {0.0f, 1.5f}, {2.5f, 1.5f}},
    {{0.0f, 1.0f}, {0.5f, 1.0f}, {0.0f, 3.5f}, {0.5f, 3.5f}},
    {{0.0f, 3.0f}, {2.5f, 3.0f}, {0.0f, 3.5f}, {2.5f, 3.5f}},
    {{2.0f, 1.0f}, {2.5f, 1.0f}, {2.0f, 3.5f}, {2.5f, 3.5f}},
    {{0.0f, 1.0f}, {2.5f, 1.0f}, {0.0f, 3.5f}, {2.5f, 3.5f}},
    {{0.0f, 0.0f}, {0.5f, 0.0f}, {0.0f, 0.5f}, {0.5f, 0.5f}},
};

}

TilemapXPAbove::TilemapXPAbove(TilemapXP* parent,
                               RefPtr<Node> draw_parent,
                               const ZValue& z,
                               int32_t id)
    : Node(draw_parent, z), parent_(parent), id_(id) {}

bool TilemapXPAbove::Prepare(DrawParam param) {
  return parent_ && parent_->HasAboveLayer(id_);
}

bool TilemapXPAbove::DoDraw(DrawParam param) {
  parent_->DrawAboveLayer(param, id_);
  return false;
}

TilemapXP::TilemapXP(RefPtr<Viewport> viewport, int32_t tilesize)
    : Node(viewport, ZValue()), tilesize_(tilesize) {
  Node::SetupTrait(this);
}

TilemapXP::~TilemapXP() {
  Disposable::Dispose();
}

void TilemapXP::Update() {
  int32_t max_anim_index = 1;
  for (auto& it : autotiles_)
    max_anim_index *= std::max(1, it.frames);
  anim_index_ = ++anim_index_ % (max_anim_index * 16);

  flash_timer_ = ++flash_timer_ % 32;
  flash_opacity_ = std::abs(16 - flash_timer_) * 8 + 32;
}

void TilemapXP::SetTileset(RefPtr<Bitmap> bitmap) {
  tileset_ = bitmap;
}

RefPtr<Bitmap> TilemapXP::GetTileset() {
  return tileset_;
}

void TilemapXP::SetAutotile(int32_t index, RefPtr<Bitmap> bitmap) {
  if (index < 0 || index >= 7)
    return;
  autotiles_[index].texture = bitmap;
  if (!bitmap) {
    autotiles_[index].frames = 0;
  } else if (bitmap->size().y > tilesize_) {
    autotiles_[index].frames = bitmap->size().x / (tilesize_ * 3);
  } else {
    autotiles_[index].frames = bitmap->size().x / tilesize_;
  }
}

RefPtr<Bitmap> TilemapXP::GetAutotile(int32_t index) {
  if (index < 0 || index >= 7)
    return nullptr;
  return autotiles_[index].texture;
}

ATTR_DEF(TilemapXP, RefPtr<Viewport>, Viewport) {
  auto parent_value = Node::Attr_Parent(value);
  if (parent_value.has_value()) {
    auto parent = *parent_value;
    Viewport* viewport = parent ? parent->TryCast<Viewport>() : nullptr;
    return RefPtr<Viewport>(viewport);
  } else {
    return std::nullopt;
  }
}

void TilemapXP::ParentChanged(const RefPtr<Node>& parent) {
  for (const auto& layer : aboves_)
    layer->Attr_Parent(parent);
}

ATTR_DEF(TilemapXP, bool, Visible) {
  if (value.has_value())
    for (auto& it : aboves_)
      it->Attr_Visible(*value);
  return Node::Attr_Visible(value);
}

ATTR_DEF(TilemapXP, int32_t, Z) {
  if (value.has_value())
    return std::nullopt;
  return Node::Attr_Z(value);
}

ATTR_DEF(TilemapXP, RefPtr<Table>, MapData) {
  if (value.has_value()) {
    map_data_ = *value;
    return std::nullopt;
  } else {
    return map_data_;
  }
}

ATTR_DEF(TilemapXP, RefPtr<Table>, FlashData) {
  if (value.has_value()) {
    flash_data_ = *value;
    return std::nullopt;
  } else {
    return flash_data_;
  }
}

ATTR_DEF(TilemapXP, RefPtr<Table>, Priorities) {
  if (value.has_value()) {
    priorities_ = *value;
    return std::nullopt;
  } else {
    return priorities_;
  }
}

ATTR_DEF(TilemapXP, int32_t, OX) {
  if (value.has_value()) {
    ox_ = *value;
    return std::nullopt;
  } else {
    return ox_;
  }
}

ATTR_DEF(TilemapXP, int32_t, OY) {
  if (value.has_value()) {
    oy_ = *value;
    return std::nullopt;
  } else {
    return oy_;
  }
}

void TilemapXP::DisposeObject() {
  Node::DisposeObject();

  // RGSS keeps autotiles readable after dispose, until the Tilemap is collected.
  tileset_.reset();
  map_data_.reset();
  flash_data_.reset();
  priorities_.reset();

  // Reset() retains the emitter's CPU vertex storage for reuse.
  std::vector<RefPtr<TilemapXPAbove>>().swap(aboves_);
  ground_layer_ = TileLayer{PrimitiveEmitter(0), {}};
  std::vector<TileLayer>().swap(above_layers_);
}

bool TilemapXP::Prepare(DrawParam param) {
  UpdateViewport();
  UpdateAboves();
  UpdateOrder();
  BuildLayers();

  const bool any_layer = ground_layer_.valid;
  bool any_above = false;
  for (const auto& layer : above_layers_)
    any_above = any_above || layer.valid;

  object_slot_ = {};
  if (any_layer || any_above) {
    UniformManager& uniforms = UniformManager::Get();
    const ObjectData object_data = {world_transform()};
    ExceptionState acquire_state;
    object_slot_ =
        uniforms.object_uniforms().Acquire(acquire_state, object_data);
  }

  return true;
}

bool TilemapXP::DoDraw(DrawParam param) {
  DrawLayer(param, ground_layer_);
  return false;
}

void TilemapXP::UpdateViewport() {
  auto viewport = Attr_Viewport();
  int32_t viewport_ox = 0, viewport_oy = 0;
  int32_t viewport_width = 0, viewport_height = 0;
  if (viewport.has_value() && viewport.value()) {
    auto rect = viewport.value()->Attr_Rect();
    viewport_ox = viewport.value()->Attr_OX().value();
    viewport_oy = viewport.value()->Attr_OY().value();
    viewport_width = rect.value()->data.width;
    viewport_height = rect.value()->data.height;
  } else {
    viewport_width = Graphics::Get().Width();
    viewport_height = Graphics::Get().Height();
  }

  const int32_t tilemap_real_ox = ox_ + viewport_ox;
  const int32_t tilemap_real_oy = oy_ + viewport_oy;

  render_viewport_.x = tilemap_real_ox / tilesize_;
  render_viewport_.y = tilemap_real_oy / tilesize_ - 1;
  render_viewport_.width =
      (viewport_width / tilesize_) + !!(viewport_width % tilesize_) + 1;
  render_viewport_.height =
      (viewport_height / tilesize_) + !!(viewport_height % tilesize_) + 2;

  render_offset_ = glm::vec2(
      static_cast<float>(-(tilemap_real_ox % tilesize_) + viewport_ox),
      static_cast<float>(-(tilemap_real_oy % tilesize_) + viewport_oy));
  render_offset_.y -= static_cast<float>(tilesize_);
}

void TilemapXP::UpdateAboves() {
  auto viewport = Attr_Viewport();
  int32_t viewport_height = 0;
  if (viewport.has_value() && viewport.value()) {
    viewport_height = viewport.value()->Attr_Rect().value()->data.height;
  } else {
    viewport_height = Graphics::Get().Height();
  }

  const int32_t above_layers_count = (viewport_height / tilesize_) +
                                     !!(viewport_height % tilesize_) + 2 +
                                     kMaxPriorities;
  if (above_layers_count == static_cast<int32_t>(aboves_.size()))
    return;

  aboves_.clear();
  aboves_.reserve(above_layers_count);
  const auto draw_parent = *Node::Attr_Parent();
  for (int32_t i = 0; i < above_layers_count; ++i) {
    auto above_node =
        MakeRefCounted<TilemapXPAbove>(this, draw_parent, ZValue(), i);
    aboves_.push_back(std::move(above_node));
  }
}

void TilemapXP::UpdateOrder() {
  for (int32_t i = 0; i < static_cast<int32_t>(aboves_.size()); ++i) {
    const int32_t layer_order = 32 * (render_viewport_.y + i + 1) - oy_;
    aboves_[i]->Attr_Z(layer_order);
  }
}

void TilemapXP::ParseTiles(std::vector<TileQuad>* ground,
                           std::vector<std::vector<TileQuad>>* aboves) {
  ground->clear();
  aboves->clear();
  aboves->resize(aboves_.size());

  auto push_quad = [](const RefPtr<Bitmap>& texture,
                      std::vector<TileQuad>* target, const RectF& source,
                      const RectF& destination, const glm::vec4& color) {
    TileQuad quad;
    quad.texture = texture;
    quad.source = source;
    quad.destination = destination;
    quad.color = color;
    target->push_back(std::move(quad));
  };

  auto set_autotile_pos = [&](RectF& pos, int32_t index) {
    switch (index) {
      case 0:
        break;
      case 1:
        pos.x += tilesize_ / 2.0f;
        break;
      case 2:
        pos.y += tilesize_ / 2.0f;
        break;
      case 3:
        pos.x += tilesize_ / 2.0f;
        pos.y += tilesize_ / 2.0f;
        break;
      default:
        break;
    }
  };

  auto get_priority = [&](int16_t tile_id) -> int32_t {
    if (!priorities_ || tile_id >= priorities_->Xsize())
      return 0;

    int16_t value = priorities_->Get(tile_id, 0, 0);
    if (value > kMaxPriorities)
      return -1;

    return value;
  };

  auto process_autotile = [&](int32_t x, int32_t y, int16_t tile_id,
                              const glm::vec4& color,
                              std::vector<TileQuad>* target) {
    const int32_t autotile_id = tile_id / 48 - 1;

    const int32_t pattern_id = tile_id % 48;

    if (autotile_id < 0 || autotile_id >= 7)
      return;

    const Autotile& autotile = autotiles_[autotile_id];
    if (!Disposable::Check(autotile.texture))
      return;

    const int32_t frames = std::max(1, autotile.frames);
    const int32_t frame = (anim_index_ / 16) % frames;

    if (autotile.texture->size().y >= tilesize_ * 4) {
      const glm::vec2* autotile_src_pos = kAutotileSrcRegular[pattern_id];
      for (int32_t i = 0; i < 4; ++i) {
        RectF tex_src;
        tex_src.x =
            frame * tilesize_ * 3 + autotile_src_pos[i].x * tilesize_ + 0.5f;
        tex_src.y = autotile_src_pos[i].y * tilesize_ + 0.5f;
        tex_src.width = 0.5f * tilesize_ - 1.0f;
        tex_src.height = 0.5f * tilesize_ - 1.0f;

        RectF chunk_pos(x * tilesize_, y * tilesize_, tilesize_ / 2.0f,
                        tilesize_ / 2.0f);
        set_autotile_pos(chunk_pos, i);

        push_quad(autotile.texture, target, tex_src, chunk_pos, color);
      }
    } else if (autotile.texture->size().y <= tilesize_) {
      const RectF single_tex(frame * tilesize_ + 0.5f, 0.5f, tilesize_ - 1.0f,
                             tilesize_ - 1.0f);
      const RectF single_pos(x * tilesize_, y * tilesize_, tilesize_,
                             tilesize_);

      push_quad(autotile.texture, target, single_tex, single_pos, color);
    }
  };

  auto value_wrap = [&](int32_t value, int32_t range) {
    int32_t res = value % range;
    return res < 0 ? res + range : res;
  };

  auto get_wrap_data = [&](RefPtr<Table> t, int32_t x, int32_t y,
                           int32_t z) -> int16_t {
    if (!t)
      return 0;

    auto tile_x = xrepeat_ ? value_wrap(x, t->Xsize()) : x;
    auto tile_y = yrepeat_ ? value_wrap(y, t->Ysize()) : y;

    if (!xrepeat_ && (x < 0 || x >= t->Xsize()))
      return 0;
    if (!yrepeat_ && (y < 0 || y >= t->Ysize()))
      return 0;

    return t->Get(tile_x, tile_y, z);
  };

  auto process_tile = [&](int32_t x, int32_t y, int32_t z) {
    const int16_t tile_id = get_wrap_data(map_data_, x + render_viewport_.x,
                                          y + render_viewport_.y, z);

    if (tile_id < 48)
      return;

    const int32_t priority = get_priority(tile_id);
    if (priority == -1)
      return;

    std::vector<TileQuad>* target;
    if (!priority) {
      target = ground;
    } else {
      const size_t index = static_cast<size_t>(y + priority);
      if (index >= aboves->size())
        return;
      target = &(*aboves)[index];
    }

    const int16_t flash_color = get_wrap_data(
        flash_data_, x + render_viewport_.x, y + render_viewport_.y, 0);

    glm::vec4 color(0.0f);
    if (flash_color) {
      color.b = ((flash_color & 0x000F) >> 0) / 15.0f;
      color.g = ((flash_color & 0x00F0) >> 4) / 15.0f;
      color.r = ((flash_color & 0x0F00) >> 8) / 15.0f;
      color.a = static_cast<float>(flash_opacity_) / 255.0f;
    }

    if (tile_id < 48 * 8)
      return process_autotile(x, y, tile_id, color, target);

    if (Disposable::Check(tileset_)) {
      const int32_t tileset_id = tile_id - 48 * 8;
      const int32_t tile_x = tileset_id % 8;
      const int32_t tile_y = tileset_id / 8;

      const RectF quad_tex(tile_x * tilesize_ + 0.5f, tile_y * tilesize_ + 0.5f,
                           tilesize_ - 1.0f, tilesize_ - 1.0f);
      const RectF quad_pos(x * tilesize_, y * tilesize_, tilesize_, tilesize_);

      push_quad(tileset_, target, quad_tex, quad_pos, color);
    }
  };

  if (!map_data_)
    return;

  for (int32_t x = 0; x < render_viewport_.width; ++x)
    for (int32_t y = 0; y < render_viewport_.height; ++y)
      for (int32_t z = 0; z < map_data_->Zsize(); ++z)
        process_tile(x, y, z);
}

void TilemapXP::BuildLayers() {
  std::vector<TileQuad> ground;
  std::vector<std::vector<TileQuad>> aboves;
  ParseTiles(&ground, &aboves);

  auto build = [&](const std::vector<TileQuad>& quads, TileLayer* layer) {
    layer->draws.clear();
    layer->valid = false;
    layer->primitive.Clear();

    size_t index = 0;
    while (index < quads.size()) {
      const RefPtr<Bitmap>& texture = quads[index].texture;

      if (!Disposable::Check(texture)) {
        ++index;
        continue;
      }

      const glm::vec2 texture_size(static_cast<float>(texture->size().x),
                                   static_cast<float>(texture->size().y));

      layer->primitive.BeginQuad();
      while (index < quads.size() && quads[index].texture == texture) {
        RectF dest = quads[index].destination;
        dest.x += render_offset_.x;
        dest.y += render_offset_.y;

        layer->primitive.Color4f(quads[index].color);
        layer->primitive.Rect(dest,
                              MakeNorm(quads[index].source, texture_size));
        ++index;
      }

      const PrimitiveEmitter::Slot run = layer->primitive.End();
      if (run.count) {
        TileDraw draw;
        draw.texture = texture;
        draw.slot = run;
        layer->draws.push_back(std::move(draw));
      }
    }

    if (layer->draws.empty())
      return;

    layer->primitive.Upload();
    layer->valid = layer->primitive.buffer() != nullptr;
    if (!layer->valid)
      layer->draws.clear();
  };

  build(ground, &ground_layer_);

  above_layers_.resize(aboves.size());
  for (size_t i = 0; i < aboves.size(); ++i)
    build(aboves[i], &above_layers_[i]);
}

void TilemapXP::DrawLayer(DrawParam param, const TileLayer& layer) {
  if (!layer.valid || layer.draws.empty() ||
      object_slot_.chunk == UniformBlockPool::kInvalidChunk)
    return;

  UniformManager& uniforms = UniformManager::Get();
  const UniformBlockPool::Chunk& object_chunk =
      uniforms.object_uniforms().chunk(object_slot_.chunk);

  param->pass.SetPipeline(ShaderSet::Get().state.tilemap.texture_flash);
  param->pass.SetBindGroup(0, param->scene, 0, nullptr);
  param->pass.SetBindGroup(1, object_chunk.group, 1, &object_slot_.offset);
  param->pass.SetVertexBuffer(0, layer.primitive.buffer(), 0, WGPU_WHOLE_SIZE);

  for (const TileDraw& draw : layer.draws) {
    param->pass.SetBindGroup(2, draw.texture->texture_group(), 0, nullptr);
    param->pass.Draw(draw.slot.count, 1, draw.slot.first, 0);
  }
}

void TilemapXP::DrawAboveLayer(DrawParam param, int32_t id) {
  if (id < 0 || static_cast<size_t>(id) >= above_layers_.size())
    return;
  DrawLayer(param, above_layers_[id]);
}

bool TilemapXP::HasAboveLayer(int32_t id) const {
  return id >= 0 && static_cast<size_t>(id) < above_layers_.size() &&
         above_layers_[id].valid;
}

}
