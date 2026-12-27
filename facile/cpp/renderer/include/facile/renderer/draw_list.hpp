#pragma once

#include "facile/core/terrain_vertex.hpp"
#include "facile/core/position.hpp"
#include "facile/renderer/view.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace facile::renderer {

// GPU-independent presentation types. Draw lists are built from snapshots on
// the presentation thread and handed to the renderer without touching sim state.
// position is world-space (or NDC with z=0 when using identity MVP).
struct DrawVertex {
  float position[3]{0.0F, 0.0F, 0.0F};
  float color[3]{0.0F, 0.0F, 0.0F};
};

struct ChunkView {
  std::int32_t x = 0;
  std::int32_t z = 0;
  std::uint64_t hash = 0;
  float average_height = 0.0F; // 0 keeps the legacy hash-only color
  std::span<const facile::core::TerrainVertex> mesh;
  std::uint64_t mesh_hash = 0;
  std::uint32_t revision = 0;
};

struct Camera {
  float x = 0.0F;
  float z = 0.0F;
  float y = 64.0F;
  float yaw = 0.0F;
  float pitch = 0.0F;
  float zoom = 32.0F;           // top-down vertical half-extent in world blocks
  float view_distance = 128.0F; // world-space cull distance
  float fov_y_degrees = 70.0F;
  std::optional<core::BlockPos> target;
  std::optional<std::int32_t> water_vision_ticks;
};

struct Mat4 {
  float m[16]{}; // column-major, Vulkan clip
};

[[nodiscard]] inline Mat4 identity_mat4() {
  Mat4 r{};
  r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0F;
  return r;
}

[[nodiscard]] inline Mat4 mat4_mul(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int c = 0; c < 4; ++c)
    for (int row = 0; row < 4; ++row)
      for (int k = 0; k < 4; ++k)
        r.m[c * 4 + row] += a.m[k * 4 + row] * b.m[c * 4 + k];
  return r;
}

[[nodiscard]] inline Mat4 perspective_vulkan(float fov_y_rad, float aspect, float z_near, float z_far) {
  const float tan_half = std::tan(fov_y_rad * 0.5F);
  Mat4 r{};
  r.m[0] = 1.0F / (aspect * tan_half);
  r.m[5] = -1.0F / tan_half; // Vulkan Y down in NDC
  r.m[10] = z_far / (z_near - z_far);
  r.m[11] = -1.0F;
  r.m[14] = (z_far * z_near) / (z_near - z_far);
  return r;
}

// Right-handed view matrix matching the game's yaw/pitch convention:
// yaw=0 looks along +Z, pitch>0 looks up.
[[nodiscard]] inline Mat4 camera_view_matrix(const Camera& cam) {
  const float cy = std::cos(cam.yaw);
  const float sy = std::sin(cam.yaw);
  const float cp = std::cos(cam.pitch);
  const float sp = std::sin(cam.pitch);
  const float fx = sy * cp, fy = sp, fz = cy * cp;
  const float rx = -cy, ry = 0.0F, rz = sy; // camera right = normalize(cross(forward, world_up))
  const float ux = -sy * sp, uy = cp, uz = -cy * sp;

  Mat4 r = identity_mat4();
  r.m[0] = rx;  r.m[4] = ry;  r.m[8]  = rz;
  r.m[1] = ux;  r.m[5] = uy;  r.m[9]  = uz;
  r.m[2] = -fx; r.m[6] = -fy; r.m[10] = -fz;
  r.m[12] = -(rx * cam.x + ry * cam.y + rz * cam.z);
  r.m[13] = -(ux * cam.x + uy * cam.y + uz * cam.z);
  r.m[14] = -(-fx * cam.x + -fy * cam.y + -fz * cam.z);
  return r;
}

[[nodiscard]] inline Mat4 camera_view_projection(const Camera& cam, float aspect) {
  const float safe_aspect = aspect > 0.01F ? aspect : 1.0F;
  const float degrees = 180.0F / 3.14159265358979323846F;
  const auto view = gfx::View::screen(
      cam.yaw * degrees, cam.pitch * degrees, cam.fov_y_degrees,
      safe_aspect, std::max(cam.view_distance, 64.0F));
  const auto matrix = view.view_proj(camera::GlmMat4::identity());
  Mat4 result{};
  for (std::size_t i = 0; i < 16; ++i) result.m[i] = matrix.m[i];
  return result;
}

struct DrawList {
  std::vector<DrawVertex> vertices;
  [[nodiscard]] std::size_t vertex_count() const { return vertices.size(); }
};

namespace detail {

[[nodiscard]] inline std::array<float, 3> chunk_color(std::uint64_t hash,
                                                      float average_height = 0.0F) {
  const auto byte = [hash](int shift) {
    return static_cast<float>((hash >> shift) & 0xFFU) / 255.0F;
  };
  const std::array<float, 3> base{0.18F + byte(8) * 0.45F, 0.20F + byte(16) * 0.45F,
                                  0.28F + byte(24) * 0.45F};
  if (average_height <= 0.0F)
    return base;
  const float t = std::clamp((average_height - 60.0F) / 30.0F, 0.0F, 1.0F) * 0.3F;
  return {base[0] * (1.0F - t) + 0.12F * t, base[1] * (1.0F - t) + 0.55F * t,
          base[2] * (1.0F - t) + 0.16F * t};
}

} // namespace detail

// Top-down chunk tiles sorted by distance so overlapping quads have stable order.
[[nodiscard]] inline DrawList build_draw_list(std::span<const ChunkView> chunks,
                                              const Camera& camera, float aspect) {
  struct Candidate {
    const ChunkView* view;
    float sx;
    float sy;
    float distance_sq;
  };

  const float safe_zoom = camera.zoom > 1.0F ? camera.zoom : 32.0F;
  const float safe_aspect = aspect > 0.01F ? aspect : 1.0F;
  const float c = std::cos(camera.yaw);
  const float s = std::sin(camera.yaw);
  const float half_tile = 8.0F / safe_zoom;
  const float max_distance_sq = camera.view_distance * camera.view_distance;

  std::vector<Candidate> visible;
  visible.reserve(chunks.size());
  for (const ChunkView& chunk : chunks) {
    const float dx = static_cast<float>(chunk.x) * 16.0F + 8.0F - camera.x;
    const float dz = static_cast<float>(chunk.z) * 16.0F + 8.0F - camera.z;
    const float distance_sq = dx * dx + dz * dz;
    if (distance_sq > max_distance_sq)
      continue;

    const float rx = dx * c - dz * s;
    const float rz = dx * s + dz * c;
    const float sx = rx / (safe_zoom * safe_aspect);
    const float sy = rz / safe_zoom;
    if (std::abs(sx) - half_tile > 1.0F || std::abs(sy) - half_tile > 1.0F)
      continue;
    visible.push_back(Candidate{&chunk, sx, sy, distance_sq});
  }

  std::stable_sort(visible.begin(), visible.end(), [](const Candidate& a, const Candidate& b) {
    return a.distance_sq < b.distance_sq;
  });

  DrawList list;
  list.vertices.reserve(visible.size() * 6U);
  for (const Candidate& candidate : visible) {
    const auto [r, g, b] =
        detail::chunk_color(candidate.view->hash, candidate.view->average_height);
    const float x = candidate.sx;
    const float y = candidate.sy;
    const float hw = half_tile / safe_aspect;
    const float hh = half_tile;
    const std::array<DrawVertex, 6> quad{{
        {{x - hw, y - hh, 0.0F}, {r, g, b}},
        {{x + hw, y - hh, 0.0F}, {r, g, b}},
        {{x - hw, y + hh, 0.0F}, {r, g, b}},
        {{x - hw, y + hh, 0.0F}, {r, g, b}},
        {{x + hw, y - hh, 0.0F}, {r, g, b}},
        {{x + hw, y + hh, 0.0F}, {r, g, b}},
    }};
    list.vertices.insert(list.vertices.end(), quad.begin(), quad.end());
  }
  return list;
}

// World coordinates stay resident across camera movement. Test the positive
// vertex of the chunk bounds against each plane of the Vulkan clip volume.
struct ChunkBounds {
  std::array<float, 3> low{}, high{};

  static ChunkBounds from(std::span<const facile::core::TerrainVertex> mesh) {
    if (mesh.empty()) return {};
    const auto& p = mesh.front();
    ChunkBounds bounds{{p.x, p.y, p.z}, {p.x, p.y, p.z}};
    for (const auto& v : mesh) {
      const float xyz[] = {v.x, v.y, v.z};
      for (int i = 0; i < 3; ++i) {
        bounds.low[i] = std::min(bounds.low[i], xyz[i]);
        bounds.high[i] = std::max(bounds.high[i], xyz[i]);
      }
    }
    return bounds;
  }

  [[nodiscard]] bool in_range(const Camera& eye) const {
    const float dx = std::clamp(eye.x, low[0], high[0]) - eye.x;
    const float dz = std::clamp(eye.z, low[2], high[2]) - eye.z;
    return dx * dx + dz * dz <= eye.view_distance * eye.view_distance;
  }

  [[nodiscard]] bool visible(const Camera& eye, const Mat4& vp) const {
    if (!in_range(eye)) return false;
    const float origin[] = {eye.x, eye.y, eye.z};
    for (int axis = 0; axis < 3; ++axis) {
      for (float sign : {-1.0F, 1.0F}) {
        const auto plane = [&](int column) {
          const auto* row = vp.m + column * 4;
          return (axis == 2 && sign > 0 ? 0.0F : row[3]) + sign * row[axis];
        };
        float distance = plane(3);
        for (int i = 0; i < 3; ++i) {
          const float n = plane(i);
          distance += n * ((n >= 0 ? high[i] : low[i]) - origin[i]);
        }
        if (distance < -0.001F) return false;
      }
    }
    return true;
  }
};

// CPU draw-list consumers use world-space positions. The live Vulkan path
// uploads each mesh revision once and uses the same bounds for visibility.
[[nodiscard]] inline DrawList build_terrain_draw_list(std::span<const ChunkView> chunks,
                                                      const Camera& camera, float aspect) {
  (void)aspect;
  DrawList list;
  for (const auto& chunk : chunks) {
    if (chunk.mesh.empty() || !ChunkBounds::from(chunk.mesh).in_range(camera)) continue;
    for (std::size_t i = 0; i + 2 < chunk.mesh.size(); i += 3) {
      const auto& a = chunk.mesh[i];
      const auto& b = chunk.mesh[i + 1];
      const auto& c = chunk.mesh[i + 2];
      const float shade = a.y == b.y && b.y == c.y ? 1.0F :
                          a.x == b.x && b.x == c.x ? 0.6F : 0.8F;
      for (auto& v : chunk.mesh.subspan(i, 3))
        list.vertices.push_back({{v.x, v.y, v.z}, {v.r * shade, v.g * shade, v.b * shade}});
    }
  }
  return list;
}

} // namespace facile::renderer
