#include "facile/renderer/draw_list.hpp"
#include "facile/renderer/block_item.hpp"
#include "facile/renderer/player.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

bool near(float a, float b) { return std::abs(a - b) < 1.0e-5F; }

bool perspectives() {
  using namespace facile::renderer;
  using camera::CameraType;
  Camera eye;
  eye.x = .5F; eye.y = 65.62F; eye.z = .5F;
  const auto clear = [](facile::core::BlockPos) { return false; };
  auto mode = camera::cycle(CameraType::FirstPerson);
  const auto back = player::perspective(eye,mode,clear);
  if (!near(back.z,-3.5F) || !near(back.y,eye.y)) return false;
  const auto wall = player::perspective(eye,mode,[](auto p) { return p.z == -2; });
  if (wall.z < -.91F || wall.z > -.85F) return false;
  mode = camera::cycle(mode);
  const auto front = player::perspective(eye,mode,clear);
  if (!near(front.z,4.5F) || !near(front.yaw,camera::kPi) ||
      camera::cycle(mode) != CameraType::FirstPerson) return false;
  eye.yaw = .9F; eye.pitch = .6F;
  const auto rotated = player::perspective(eye,mode,clear);
  const auto vp = camera_view_projection(rotated,1.6F);
  for (int row : {0,1}) {
    const float center = vp.m[row]*(eye.x-rotated.x) + vp.m[4+row]*(eye.y-rotated.y) +
                         vp.m[8+row]*(eye.z-rotated.z);
    if (std::abs(center) > .0001F) return false;
  }
  return rotated.x < eye.x && rotated.y < eye.y && rotated.z > eye.z;
}

bool player_model() {
  using namespace facile::renderer;
  Camera eye;
  eye.y = 1.62F;
  player::Animation pose;
  std::vector<WorldVertex> mesh;
  player::model(mesh,eye,pose,1,0,0,block_item::Model::Empty);
  bool face = false, boot = false, sleeve = false;
  for (const auto& v : mesh) {
    if (v.u < 0 || v.u > 1 || v.v < 0 || v.v > 1 || v.material != -15) return false;
    if (near(v.y,1.875F) && v.z > 0 && near(v.u,8.F/64) && near(v.v,8.F/64)) face = true;
    if (near(v.y,0) && v.x > 0 && near(v.v,1)) boot = true;
    if (v.x < -.3F && near(v.u,44.F/64) && near(v.v,20.F/64)) sleeve = true;
  }
  if (!face || !boot || !sleeve) return false;
  mesh.clear();
  pose.tick(0,0,.2F,false);
  player::model(mesh,eye,pose,1,1,.25F,block_item::Model::Stone);
  return std::any_of(mesh.begin(),mesh.end(),[](auto v) { return v.material == -4 && v.z > .5F; });
}

bool block_items() {
  using namespace facile::renderer::block_item;
  facile::renderer::UiDrawList icons;
  inventory(icons, Model::Empty, 0, 0, 16, 16);
  if (!icons.vertices.empty()) return false;
  inventory(icons, Model::Grass, 0, 0, 16, 16);
  if (icons.vertices.size() != 18) return false;
  int tops = 0, sides = 0;
  for (std::size_t i = 0; i < icons.vertices.size(); i += 6) {
    const auto& v = icons.vertices[i];
    if (near(v.uv[1], 0) && near(v.color[0], 1)) ++tops;
    if (near(v.uv[1], 1.F / kBlockStripLayers) && v.color[0] < 1) ++sides;
  }
  if (tops != 1 || sides != 2) return false;
  if (block_layer(Model::CoalOre, 0) != 11 || block_layer(Model::IronOre, 0) != 12) return false;
  for (const auto& v : icons.vertices)
    if (std::abs(v.position[0]) > 1 || std::abs(v.position[1]) > 1) return false;

  for (auto held : {Model::Empty, Model::Stone}) {
    for (int frame = 0; frame <= 30; ++frame) {
      facile::renderer::UiDrawList hand;
      first_person(hand, held, 16.F/9, frame/30.F, 0);
      if (hand.batches.size() != 1 ||
          hand.batches.front().texture_id != (held == Model::Empty ? kArmSlot : kBlockSlot)) return false;
      for (const auto& v : hand.vertices)
        if (!(v.clip_w > .05F && std::isfinite(v.position[0]) && std::isfinite(v.position[1])))
          return false;
    }
  }
  for (auto held : {Model::WoodenPickaxe, Model::StoneAxe, Model::WoodenSword, Model::StoneSword}) {
    facile::renderer::UiDrawList hand;
    first_person(hand, held, 16.F/9, .4F, 0);
    if (hand.vertices.size() <= 18 || hand.batches.size() != 1 ||
        hand.batches.front().texture_id != kBlockSlot) return false;
    inventory(hand, held, 0, 0, 16, 16);
    if (hand.vertices.size() <= 36) return false;
  }
  return true;
}

} // namespace

int main() {
  using facile::renderer::ChunkView;
  if (!perspectives()) { std::cerr << "camera cycle or obstacle clipping failed\n"; return 12; }
  if (!player_model()) { std::cerr << "player skin or held block failed\n"; return 13; }
  if (!block_items()) {
    std::cerr << "inventory or first-person block geometry failed\n";
    return 11;
  }

  constexpr std::uint64_t kNearHash = 0x0102030405060708ULL;
  constexpr std::uint64_t kOtherHash = 0xAABBCCDDEEFF0011ULL;

  const std::vector<ChunkView> chunks{
      ChunkView{8, 0, 0xDEADBEEFULL}, // outside the view distance
      ChunkView{1, 0, kOtherHash},
      ChunkView{0, 0, kNearHash},
  };

  facile::renderer::Camera camera;
  camera.zoom = 32.0F;
  camera.view_distance = 128.0F;

  const auto list = facile::renderer::build_draw_list(chunks, camera, 1.0F);
  if (list.vertex_count() != 12) {
    std::cerr << "expected two visible chunk quads, got " << list.vertex_count() << " vertices\n";
    return 1;
  }

  const auto& first = list.vertices.front();
  const float expected_r = 0.18F + (static_cast<float>((kNearHash >> 8) & 0xFFU) / 255.0F) * 0.45F;
  const float expected_g = 0.20F + (static_cast<float>((kNearHash >> 16) & 0xFFU) / 255.0F) * 0.45F;
  const float expected_b = 0.28F + (static_cast<float>((kNearHash >> 24) & 0xFFU) / 255.0F) * 0.45F;
  if (!near(first.color[0], expected_r) || !near(first.color[1], expected_g) ||
      !near(first.color[2], expected_b)) {
    std::cerr << "nearest chunk color mismatch: got " << first.color[0] << "," << first.color[1]
              << "," << first.color[2] << " expected " << expected_r << "," << expected_g << ","
              << expected_b << "\n";
    return 2;
  }

  const auto elevated = chunks;
  std::vector<ChunkView> with_height{elevated};
  for (ChunkView& view : with_height) {
    view.average_height = 75.0F;
  }
  const auto green_list = facile::renderer::build_draw_list(with_height, camera, 1.0F);
  if (green_list.vertex_count() != list.vertex_count() ||
      !(green_list.vertices.front().color[1] > list.vertices.front().color[1])) {
    std::cerr << "generated height did not tint the nearest chunk\n";
    return 7;
  }

  const float first_quad_center_x =
      (list.vertices[0].position[0] + list.vertices[1].position[0]) * 0.5F;
  const float second_quad_center_x =
      (list.vertices[6].position[0] + list.vertices[7].position[0]) * 0.5F;
  if (!(first_quad_center_x < second_quad_center_x)) {
    std::cerr << "draw list is not ordered by distance\n";
    return 3;
  }

  const auto repeated = facile::renderer::build_draw_list(chunks, camera, 1.0F);
  if (repeated.vertex_count() != list.vertex_count())
    return 4;
  for (std::size_t i = 0; i < list.vertices.size(); ++i) {
    for (int j = 0; j < 2; ++j) {
      if (!near(list.vertices[i].position[j], repeated.vertices[i].position[j]))
        return 5;
    }
    for (int j = 0; j < 3; ++j) {
      if (!near(list.vertices[i].color[j], repeated.vertices[i].color[j]))
        return 6;
    }
  }

  {
    const auto quad = [](float y, float red) {
      std::vector<facile::core::TerrainVertex> mesh;
      const std::array<std::array<float, 3>, 6> points{{
          {{0.0F, y, 0.0F}},
          {{16.0F, y, 0.0F}},
          {{16.0F, y, 16.0F}},
          {{0.0F, y, 0.0F}},
          {{16.0F, y, 16.0F}},
          {{0.0F, y, 16.0F}},
      }};
      for (const auto& p : points) {
        mesh.push_back({p[0], p[1], p[2], red, 0.5F, 0.25F});
      }
      return mesh;
    };

    const auto mesh_a = quad(80.0F, 1.0F);
    const auto mesh_b = quad(60.0F, 0.1F);
    const std::vector<facile::renderer::ChunkView> terrain{
        {0, 0, 0, 80.0F,
         std::span<const facile::core::TerrainVertex>(mesh_a.data(), mesh_a.size())},
        {0, 1, 0, 60.0F,
         std::span<const facile::core::TerrainVertex>(mesh_b.data(), mesh_b.size())},
    };
    facile::renderer::Camera terrain_camera;
    terrain_camera.y = 64.0F;
    terrain_camera.view_distance = 192.0F;

    const auto list3d = facile::renderer::build_terrain_draw_list(terrain, terrain_camera, 1.0F);
    if (list3d.vertex_count() != 12) {
      std::cerr << "expected two terrain quads, got " << list3d.vertex_count() << " vertices\n";
      return 8;
    }
    // GPU projection path: vertices are world-space with shading applied.
    bool saw_high = false;
    bool saw_low = false;
    for (const auto& v : list3d.vertices) {
      if (v.position[1] > 70.0F) saw_high = true;
      if (v.position[1] < 70.0F) saw_low = true;
      if (v.color[0] < 0.0F || v.color[0] > 1.0F) return 9;
    }
    if (!saw_high || !saw_low) {
      std::cerr << "terrain world-space heights missing\n";
      return 10;
    }
  }

  std::cout << "ok vertices=" << list.vertex_count() << "\n";
  return 0;
}
