#pragma once

#include "facile/core/traversal.hpp"
#include "facile/renderer/block_item.hpp"

namespace facile::renderer::player {
using block_item::Model;
using block_item::SkinBox;
using camera::joml::Mat4;
using camera::kDegToRad;
using camera::kPi;

// The view can move independently of the eye used for interaction and movement.
template<class Solid>
Camera perspective(Camera eye, camera::CameraType type, const Solid& solid) {
  if (camera::is_first_person(type)) return eye;
  camera::CameraEntity entity;
  entity.position = entity.previous = {eye.x, eye.y, eye.z};
  entity.x_rot = eye.pitch / kDegToRad;
  entity.y_rot = eye.yaw / kDegToRad;
  camera::Camera view;
  using Point = std::array<double, 3>;
  view.align_with_entity(entity, 1, type, [&](Point a, Point b) -> std::optional<Point> {
    const core::Vec3 from{a[0],a[1],a[2]}, to{b[0],b[1],b[2]};
    return core::traverse_blocks<Point>(from, to, 32, [&](core::BlockPos pos) -> std::optional<Point> {
      if (!solid(pos)) return {};
      const auto cube = core::AABB{0,0,0,1,1,1}.offset(pos.x,pos.y,pos.z);
      if (const auto hit = cube.clip(from, to)) {
        // Keep the near plane on the player's side of the face, even head-on.
        const double distance = std::hypot(hit->x-from.x, hit->y-from.y, hit->z-from.z);
        const double back = std::max(0., distance - .01);
        return Point{eye.x - back*view.forwards[0], eye.y - back*view.forwards[1],
                     eye.z - back*view.forwards[2]};
      }
      if (pos == core::block_pos_containing(from)) return entity.position;
      return {};
    });
  });
  eye.x = float(view.position[0]);
  eye.y = float(view.position[1]);
  eye.z = float(view.position[2]);
  eye.yaw = view.y_rot * kDegToRad;
  eye.pitch = view.x_rot * kDegToRad;
  return eye;
}

struct Animation {
  float body = 0, old_body = 0, speed = 0, old_speed = 0, phase = 0;

  // On-foot tickHeadTurn and WalkAnimationState.update from perspective.rs.
  void tick(float yaw, float dx, float dz, bool swinging) {
    const auto wrap = [](float a) { return std::remainder(a, 2*kPi); };
    old_body = body;
    float target = body;
    const float distance = std::hypot(dx,dz);
    if (distance > .05F) {
      target = std::atan2(-dx,dz);
      if (std::abs(wrap(yaw-target)) > 95*kDegToRad) target -= kPi;
    }
    body += wrap((swinging ? yaw : target) - body) * .3F;
    const float diff = wrap(yaw-body);
    body += diff - std::clamp(diff, -50*kDegToRad, 50*kDegToRad);
    old_speed = speed;
    speed += (std::min(distance*4,1.F)-speed) * .4F;
    phase += speed;
  }
};

constexpr float pixel = .9375F / 16;

inline void cuboid(std::vector<WorldVertex>& out, const Mat4& pose, SkinBox box, float inflate,
                   Model block = Model::Empty) {
  std::array<std::array<float,3>,8> points;
  for (int i = 0; i < 8; ++i) {
    points[i] = pose.transform_affine({(i&1 ? 1 : -1) * (box.w*.5F+inflate)*pixel,
                                       (i&2 ? 1 : -1) * (box.h*.5F+inflate)*pixel,
                                       (i&4 ? 1 : -1) * (box.d*.5F+inflate)*pixel, 1});
  }
  for (int i = 0; i < 6; ++i) {
    const auto f = block_item::faces[i];
    const int layer = block == Model::Empty ? Renderer::kSkinLayer : block_item::block_layer(block,i);
    const auto vertex = [&](int corner, float u, float v) {
      const auto [x,y,z] = points[corner];
      const auto uv = block == Model::Empty ? box.uv(i,u,v) : std::array{u,v};
      return WorldVertex{x,y,z,uv[0],uv[1],f.shade,-1.F-layer};
    };
    const auto a = vertex(f.tl,0,0), b = vertex(f.bl,0,1), c = vertex(f.tr,1,0);
    out.insert(out.end(), {a,b,c,c,b,vertex(f.br,1,1)});
  }
}

inline void held_tool(std::vector<WorldVertex>& out, const Mat4& pose, Model model) {
  const bool stone = model >= Model::StonePickaxe;
  const Model texture = stone ? Model::Stone : Model::Planks;
  const auto part = [&](float x, float y, float z, float w, float h, float d, Model material) {
    auto p = pose;
    p.translate(x * pixel, y * pixel, z * pixel);
    cuboid(out, p, {0, 0, w, h, d}, 0, material);
  };
  part(0, -1, 0, 1, 9, 1, Model::Planks);
  switch (model) {
  case Model::WoodenPickaxe:
  case Model::StonePickaxe:
    part(0, 4, 0, 8, 1, 1, texture);
    part(-3, 3, 0, 2, 2, 1, texture);
    part(3, 3, 0, 2, 2, 1, texture);
    break;
  case Model::WoodenAxe:
  case Model::StoneAxe:
    part(2, 3, 0, 3, 4, 1, texture);
    part(3, 5, 0, 2, 2, 1, texture);
    break;
  case Model::WoodenShovel:
  case Model::StoneShovel:
    part(0, 4, 0, 3, 4, 1, texture);
    break;
  case Model::WoodenSword:
  case Model::StoneSword:
    part(0, 5, 0, 2, 8, 1, texture);
    part(0, 0, 0, 5, 1, 1, texture);
    break;
  default: break;
  }
}

inline void model(std::vector<WorldVertex>& out, const Camera& eye, const Animation& anim,
                  float partial, float age, float swing, Model held) {
  const auto part = [&](const Mat4& pose, SkinBox box, float x, float y) {
    cuboid(out, pose, box, 0);
    box.x = x;
    box.y = y;
    cuboid(out, pose, box, box.h == 8 ? .5F : .25F);
  };
  const float yaw = std::lerp(anim.old_body,anim.body,partial);
  const float phase = anim.phase - (1-partial)*anim.speed;
  const float walk = std::cos(phase*.6662F) * std::lerp(anim.old_speed,anim.speed,partial);
  const float twist = std::sin(std::sqrt(swing)*2*kPi)*.2F;
  const float arc = std::sin(swing*kPi);
  auto root = Mat4::identity();
  root.translate(eye.x,eye.y-1.62F,eye.z);
  auto head = root;
  head.translate(0,24*pixel,0);
  head.rotate_y(-eye.yaw);
  head.rotate_x(eye.pitch);
  head.translate(0,4*pixel,0);
  part(head,{0,0,8,8,8},32,0);
  root.rotate_y(-yaw);
  auto chest = root;
  chest.rotate_y(twist);
  chest.translate(0,18*pixel,0);
  part(chest,{16,16,8,12,4},16,32);

  for (const float side : {-1.F,1.F}) {
    const bool right = side < 0;
    auto leg = root;
    leg.translate(side*2*pixel,12*pixel,0);
    leg.rotate_x(-side*walk*1.4F);
    leg.translate(0,-6*pixel,0);
    part(leg, right ? SkinBox{0,16,4,12,4} : SkinBox{16,48,4,12,4}, 0, right ? 32.F : 48.F);

    auto arm = chest;
    arm.translate(side*5*pixel,4*pixel,0);
    float pitch = side*walk;
    if (right && held != Model::Empty) pitch = pitch*.5F - kPi/10;
    if (right) {
      const float t = (1-swing)*(1-swing);
      pitch -= 1.2F*std::sin((1-t*t)*kPi) + arc*(.7F-eye.pitch)*.75F;
      arm.rotate_y(2*twist);
    } else pitch += twist;
    arm.rotate_z(side*(.05F+.05F*std::cos(age*.09F)) + (right ? .4F*arc : 0));
    arm.rotate_x(pitch - side*.05F*std::sin(age*.067F));
    arm.translate(side*pixel,-4*pixel,0);
    part(arm, right ? block_item::right_arm : SkinBox{32,48,4,12,4}, right ? 40.F : 48.F,
         right ? 32.F : 48.F);
    if (right && held != Model::Empty) {
      arm.translate(0,-4*pixel,4*pixel);
      arm.rotate_x(kPi/10);
      arm.rotate_y(kPi/4);
      if (block_item::is_tool(held)) held_tool(out, arm, held);
      else cuboid(out, arm, {0,0,6,6,6}, 0, held);
    }
  }
}
} // namespace facile::renderer::player
