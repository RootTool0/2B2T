#pragma once

#include "facile/renderer/renderer.hpp"

namespace facile::renderer::block_item {
using camera::joml::Mat4;
using camera::kDegToRad;
using camera::kPi;

inline constexpr unsigned kBlockSlot = 11, kArmSlot = 12, kSpriteSlot = 13, kBlockStripLayers = 14;
enum class Model {
  Empty, Grass, Dirt, Stone, Wood, Leaves, Planks, CraftingTable, CoalOre, IronOre, Cobblestone,
  WoodenPickaxe, WoodenAxe, WoodenShovel, WoodenSword, StonePickaxe, StoneAxe, StoneShovel,
  StoneSword, Arm
};

struct Projection {
  float x, y, scale_x, scale_y;
  bool perspective;
};

struct Face {
  int tl, bl, tr, br;
  float shade;
};
// Corner bits select positive X, Y, Z. Each pair of faces shares one axis.
inline constexpr Face faces[]{{2, 0, 6, 4, .52F}, {7, 5, 3, 1, .52F},
                              {4, 0, 5, 1, .40F}, {2, 6, 3, 7, 1.F},
                              {3, 1, 2, 0, .76F}, {6, 4, 7, 5, .76F}};

struct SkinBox {
  float x, y, w, h, d;
  std::array<float, 2> uv(int face, float u, float v) const {
    const float start[]{0, d+w, d+w, d, 2*d+w, d};
    const float width = face < 2 ? d : w;
    const float row = face / 2 == 1 ? d*v : d + h*v;
    return {(x + start[face] + u*width)/64, (y + row)/64};
  }
};
inline constexpr SkinBox right_arm{40,16,4,12,4};
inline constexpr SkinBox right_sleeve{40,32,4,12,4};

inline int block_layer(Model model, int face) {
  if (model == Model::Stone) return 3;
  if (model == Model::Planks) return 7;
  if (model == Model::CraftingTable)
    return face == 3 ? 8 : face == 2 ? 7 : face == 5 ? 9 : 10;
  if (model == Model::CoalOre) return 11;
  if (model == Model::IronOre) return 12;
  if (model == Model::Cobblestone) return 13;
  if (model == Model::Wood) return face == 2 || face == 3 ? 5 : 4;
  if (model == Model::Leaves) return 6;
  return model == Model::Dirt || face == 2 ? 2 : face == 3 ? 0 : 1;
}

inline void box(UiDrawList& list, Model model, const Mat4& pose, float width, float height,
                const Projection& view, SkinBox skin = right_arm);

inline bool is_tool(Model model) {
  return model >= Model::WoodenPickaxe && model <= Model::StoneSword;
}

inline void tool(UiDrawList& list, Model model, const Mat4& pose, const Projection& view) {
  const bool stone = model >= Model::StonePickaxe;
  const Model material = stone ? Model::Stone : Model::Planks;
  const auto part = [&](float x, float y, float z, float w, float h, Model texture) {
    auto p = pose;
    p.translate(x, y, z);
    box(list, texture, p, w, h, view);
  };
  part(0, -0.05F, 0, .065F, .48F, Model::Planks);
  switch (model) {
  case Model::WoodenPickaxe:
  case Model::StonePickaxe:
    part(0, .22F, 0, .48F, .075F, material);
    part(-.19F, .16F, 0, .09F, .12F, material);
    part(.19F, .16F, 0, .09F, .12F, material);
    break;
  case Model::WoodenAxe:
  case Model::StoneAxe:
    part(.17F, .15F, 0, .20F, .22F, material);
    part(.25F, .23F, 0, .12F, .11F, material);
    break;
  case Model::WoodenShovel:
  case Model::StoneShovel:
    part(0, .25F, 0, .20F, .21F, material);
    part(0, .34F, 0, .12F, .09F, material);
    break;
  case Model::WoodenSword:
  case Model::StoneSword:
    part(0, .24F, 0, .11F, .45F, material);
    part(0, -.03F, 0, .29F, .07F, material);
    break;
  default: break;
  }
}

// A convex model needs only its front faces. This keeps the world depth buffer
// out of the HUD and lets the stack count and hover overlay follow the model.
inline void box(UiDrawList& list, Model model, const Mat4& pose, float width, float height,
                const Projection& view, SkinBox skin) {
  std::array<std::array<float, 3>, 8> points;
  for (int i = 0; i < 8; ++i) {
    points[i] = pose.transform_affine({(i & 1 ? .5F : -.5F) * width,
                                       (i & 2 ? .5F : -.5F) * height,
                                       (i & 4 ? .5F : -.5F) * width, 1});
  }
  const bool arm = model == Model::Arm;
  for (int i = 0; i < 6; ++i) {
    const auto& face = faces[i];
    const auto& p = points[face.tl];
    const int axis = i / 2;
    const float dot = view.perspective ? -(pose.get(axis, 0)*p[0] + pose.get(axis, 1)*p[1] +
                                           pose.get(axis, 2)*p[2]) : pose.get(axis, 2);
    if ((i & 1 ? dot : -dot) <= 0) continue;
    const int layer = block_layer(model, i);
    const auto vertex = [&](int corner, float u, float v) {
      const auto [x, y, z] = points[corner];
      const float w = view.perspective ? -z : 1;
      const float light = face.shade;
      const auto uv = arm ? skin.uv(i ^ (axis == 1), u, 1-v)
                          : std::array{u, (layer + v) / static_cast<float>(kBlockStripLayers)};
      return UiVertex{{view.x + x * view.scale_x / w, view.y - y * view.scale_y / w},
                      {uv[0], uv[1]}, {light, light, light, 1}, w};
    };
    list.quad(arm ? kArmSlot : kBlockSlot, vertex(face.tl, 0, 0), vertex(face.bl, 0, 1),
              vertex(face.tr, 1, 0), vertex(face.br, 1, 1));
  }
}

inline void inventory(UiDrawList& list, Model model, float x, float y, float w, float h) {
  if (model == Model::Empty) return;
  auto pose = Mat4::identity();
  pose.rotate_x(30 * kDegToRad);
  pose.rotate_y(45 * kDegToRad);
  const Projection view{2*(x+8)/w-1, 2*(y+8)/h-1, 2/w, 2/h, false};
  if (is_tool(model)) tool(list, model, pose, view);
  else box(list, model, pose, 10, 10, view);
}

// Right-hand Swing and player_arm_pose in horizon-client/src/first_person.rs.
inline Mat4 hand_pose(bool bare, float swing, float lowered) {
  const auto root = std::sqrt(swing) * kPi;
  const float arc = core::trig::sin(root), lift = core::trig::sin(2 * root);
  const float reach = core::trig::sin(swing * kPi), twist = core::trig::sin(swing * swing * kPi);
  auto pose = Mat4::identity();
  if (bare) {
    pose.translate(.64000005F - .3F*arc, -.6F - .6F*lowered + .4F*lift, -.71999997F - .4F*reach);
    pose.rotate_y((45 + 70*arc) * kDegToRad);
    pose.rotate_z(-20 * twist * kDegToRad);
    pose.translate(-1, 3.6F, 3.5F);
    pose.rotate_z(120 * kDegToRad);
    pose.rotate_x(200 * kDegToRad);
    pose.rotate_y(-135 * kDegToRad);
    pose.translate(5.6F - 5.F/16, 2.F/16, 0);
    pose.rotate_z(.1F);
    pose.translate(-1.F/16, 4.F/16, 0);
  } else {
    pose.translate(.56F - .4F*arc, -.52F - .6F*lowered + .2F*lift, -.72F - .2F*reach);
    pose.rotate_y((45 - 20*twist) * kDegToRad);
    pose.rotate_z(-20 * arc * kDegToRad);
    pose.rotate_x(-80 * arc * kDegToRad);
    pose.rotate_y(-45 * kDegToRad);
  }
  return pose;
}

inline void first_person(UiDrawList& list, Model held, float aspect, float swing, float lowered) {
  const float lens = 1 / std::tan(35 * kDegToRad);
  const Projection view{0, 0, lens / aspect, lens, true};
  auto pose = hand_pose(held == Model::Empty, swing, lowered);
  if (held == Model::Empty) {
    box(list, Model::Arm, pose, .25F, .75F, view);
    box(list, Model::Arm, pose, 4.5F/16, 12.5F/16, view, right_sleeve);
    return;
  }
  pose.rotate_y(45 * kDegToRad);
  if (is_tool(held)) tool(list, held, pose, view);
  else box(list, held, pose, .4F, .4F, view);
}

// Flat 2D item sprite held in the first-person hand (sticks, tools).
inline void flat_item(UiDrawList& list, std::array<float, 4> uv_rect, float aspect, float swing,
                      float lowered) {
  const float lens = 1 / std::tan(35 * kDegToRad);
  const Projection view{0, 0, lens / aspect, lens, true};
  auto pose = hand_pose(false, swing, lowered);
  pose.translate(0.F, 0.05F, 0.F);
  pose.rotate_x(20 * kDegToRad);
  const auto [u0, v0, u1, v1] = uv_rect;
  const auto vertex = [&](float x, float y, float u, float v) {
    const auto [px, py, pz] = pose.transform_affine({x, y, 0.F, 1.F});
    return UiVertex{{view.x + px * view.scale_x / -pz, view.y - py * view.scale_y / -pz},
                    {u, v}, {1, 1, 1, 1}, -pz};
  };
  list.quad(kSpriteSlot, vertex(-.28F, .28F, u0, v0), vertex(-.28F, -.28F, u0, v1),
            vertex(.28F, .28F, u1, v0), vertex(.28F, -.28F, u1, v1));
}
} // namespace facile::renderer::block_item
