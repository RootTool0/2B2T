#pragma once

// Sunrise/sunset fan geometry and ray normals from gfx/sunrise_fan.rs.

#include <array>
#include <cmath>
#include <cstddef>

namespace facile::renderer::sunrise_fan {

inline constexpr std::size_t kTriangles = 16;
inline constexpr std::size_t kVertices = kTriangles * 3;

struct Vec3 {
  float x = 0.0F;
  float y = 0.0F;
  float z = 0.0F;
};

struct Vertex {
  Vec3 position{};
  float apex_weight = 0.0F;
};

[[nodiscard]] constexpr Vec3 add(Vec3 a, Vec3 b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}

[[nodiscard]] constexpr Vec3 cross(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] constexpr float dot(Vec3 a, Vec3 b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr Vec3 extend_rotation(Vec3 v) {
  return {v.x, -v.z, v.y};
}

struct FanVertices {
  Vec3 apex{};
  std::array<Vec3, kTriangles> rim{};
};

[[nodiscard]] inline FanVertices vertices(float alpha, Vec3 sun) {
  // Rust: sin(sunAngle) < 0 flips the fan to the opposite horizon; sun.z is
  // -sin(sunAngle).
  const float flip = -sun.z < 0.0F ? 180.0F : 0.0F;
  const float angle = (flip + 90.0F) * 3.14159265358979323846F / 180.0F;
  const float s = std::sin(angle);
  const float c = std::cos(angle);
  FanVertices out;
  out.apex = extend_rotation({-100.0F * s, 100.0F * c, 0.0F});
  for (std::size_t i = 0; i < kTriangles; ++i) {
    const float a = static_cast<float>(i) * 6.28318530717958647692F /
                    static_cast<float>(kTriangles);
    const Vec3 local{std::sin(a) * 120.0F, std::cos(a) * 120.0F,
                     -std::cos(a) * 40.0F * alpha};
    out.rim[i] = extend_rotation({local.x * c - local.y * s,
                                  local.x * s + local.y * c, local.z});
  }
  return out;
}

[[nodiscard]] inline std::array<Vertex, kVertices> mesh(float alpha, Vec3 sun) {
  const FanVertices fan = vertices(alpha, sun);
  std::array<Vertex, kVertices> out{};
  for (std::size_t i = 0; i < kTriangles; ++i) {
    out[i * 3] = {fan.apex, 1.0F};
    out[i * 3 + 1] = {fan.rim[i], 0.0F};
    out[i * 3 + 2] = {fan.rim[(i + 1) % kTriangles], 0.0F};
  }
  return out;
}

// First 16 entries are r0 × r1 plus the apex dot product. The remaining 16
// entries are r0 × apex, matching the shader's sunrise_weight inputs.
[[nodiscard]] inline std::array<std::array<float, 4>, 2 * kTriangles> normals(
    float alpha, Vec3 sun) {
  const FanVertices fan = vertices(alpha, sun);
  std::array<std::array<float, 4>, 2 * kTriangles> out{};
  for (std::size_t i = 0; i < kTriangles; ++i) {
    const Vec3 normal = cross(fan.rim[i], fan.rim[(i + 1) % kTriangles]);
    const Vec3 rim_normal = cross(fan.rim[i], fan.apex);
    out[i] = {normal.x, normal.y, normal.z, dot(fan.apex, normal)};
    out[kTriangles + i] = {rim_normal.x, rim_normal.y, rim_normal.z, 0.0F};
  }
  return out;
}

} // namespace facile::renderer::sunrise_fan
