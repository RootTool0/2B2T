#pragma once

// Port of crates/horizon-client-render/src/gfx/view.rs.

#include "facile/renderer/camera.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace facile::renderer::gfx {

inline constexpr std::size_t kMaxViews = 2;
inline constexpr float kNearPlane = 0.05F;

// Title panorama projection from gfx/panorama.rs: perspective_rh(85°, aspect, 0.05, 10).
[[nodiscard]] inline camera::GlmMat4 panorama_projection(float aspect, float yaw_degrees,
                                                        float pitch_degrees) {
  aspect = std::max(aspect, std::numeric_limits<float>::min());
  constexpr float near_plane = 0.05F;
  constexpr float far_plane = 10.0F;
  const float tan_half = std::tan(85.0F * camera::kDegToRad * 0.5F);
  camera::GlmMat4 out{};
  out.m = {1.0F / (aspect * tan_half), 0, 0, 0,
           0, 1.0F / tan_half, 0, 0,
           0, 0, far_plane / (near_plane - far_plane), -1,
           0, 0, far_plane * near_plane / (near_plane - far_plane), 0};
  const auto flip = camera::glm_from_axis_angle({1, 0, 0}, camera::kPi);
  const auto pitch = camera::glm_from_axis_angle({1, 0, 0}, pitch_degrees * camera::kDegToRad);
  const auto yaw = camera::glm_from_axis_angle({0, 1, 0}, yaw_degrees * camera::kDegToRad);
  return camera::glm_mul(camera::glm_mul(camera::glm_mul(out, flip), pitch), yaw);
}

// The menu shader applies projection after rotation. Store its four nontrivial
// coefficients in the unused translation column of the rotation matrix.
[[nodiscard]] inline camera::GlmMat4 menu_panorama(float aspect, float yaw, float pitch) {
  auto view = camera::joml::Mat4::identity();
  view.rotate_x(camera::kPi);
  view.rotate_x(pitch * camera::kDegToRad);
  view.rotate_y(yaw * camera::kDegToRad);
  camera::GlmMat4 matrix{};
  matrix.m = view.m;
  const float tan_half = static_cast<float>(std::tan(double(85.F * camera::kDegToRad * .5F)));
  constexpr float near_z = .05F, far_z = 10.F;
  matrix.m[12] = 1.F / (aspect * tan_half);
  matrix.m[13] = 1.F / tan_half;
  matrix.m[14] = far_z / (near_z - far_z);
  matrix.m[15] = near_z * far_z / (near_z - far_z);
  return matrix;
}

// glam::Mat4::perspective_rh with the reversed near/far arguments used by
// Horizon. The resulting depth is 1 at the near plane and 0 at the far plane.
[[nodiscard]] inline camera::GlmMat4 world_projection(float fov_degrees, float aspect, float far) {
  const float tan_half = std::tan(fov_degrees * camera::kDegToRad * 0.5F);
  camera::GlmMat4 out{};
  out.m = {
      1.0F / (aspect * tan_half), 0.0F, 0.0F, 0.0F,
      0.0F, 1.0F / tan_half, 0.0F, 0.0F,
      0.0F, 0.0F, kNearPlane / (far - kNearPlane), -1.0F,
      0.0F, 0.0F, (far * kNearPlane) / (far - kNearPlane), 0.0F,
  };
  return out;
}

struct View {
  camera::GlmMat4 view;
  camera::GlmMat4 projection;
  float aspect = 1.0F;
  float tan_half_fov = 0.0F;

  [[nodiscard]] static View screen(float yaw, float pitch, float fov_degrees,
                                   float aspect, float far) {
    return View{
        camera::view_matrix(yaw, pitch),
        world_projection(fov_degrees, aspect, far),
        aspect,
        std::tan(fov_degrees * camera::kDegToRad * 0.5F),
    };
  }

  [[nodiscard]] camera::GlmMat4 view_proj(const camera::GlmMat4& pose) const {
    return camera::glm_mul(camera::glm_mul(projection, pose), view);
  }
};

struct ViewSet {
  std::array<View, kMaxViews> views{};
  std::size_t len = 0;
  View cull{};

  [[nodiscard]] static ViewSet single(const View& view) {
    ViewSet set;
    set.views.fill(view);
    set.len = 1;
    set.cull = view;
    return set;
  }

  [[nodiscard]] const View& primary() const { return views[0]; }
  [[nodiscard]] std::span<const View> active_views() const { return {views.data(), len}; }
  [[nodiscard]] const View& cull_view() const { return cull; }
};

} // namespace facile::renderer::gfx
