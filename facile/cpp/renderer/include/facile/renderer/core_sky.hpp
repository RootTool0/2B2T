#pragma once

// CPU geometry and uniform packing from gfx/core_sky.rs.

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "facile/renderer/camera.hpp"

namespace facile::renderer {

inline constexpr std::array<std::uint64_t, 4> kCoreSkyBlockOffsets{0, 256, 512, 768};
inline constexpr std::array<std::uint64_t, 4> kCoreSkyBlockSizes{48, 64, 160, 48};
using CoreSkyUniformBytes = std::array<std::uint8_t, 1024>;

// SkyRenderer.buildSkyDisc(16): eight 45 degree triangles, with the fan point
// sixteen blocks above the camera and a 512 block rim.
[[nodiscard]] inline std::vector<std::array<float, 3>> core_sky_disc_triangles() {
  std::vector<std::array<float, 3>> rim;
  rim.reserve(9);
  for (int degrees = -180; degrees <= 180; degrees += 45) {
    const float angle = static_cast<float>(degrees) * 3.14159265358979323846F / 180.0F;
    rim.push_back({512.0F * std::cos(angle), 16.0F, 512.0F * std::sin(angle)});
  }

  std::vector<std::array<float, 3>> triangles;
  triangles.reserve(24);
  for (std::size_t i = 0; i + 1 < rim.size(); ++i) {
    triangles.push_back({0.0F, 16.0F, 0.0F});
    triangles.push_back(rim[i]);
    triangles.push_back(rim[i + 1]);
  }
  return triangles;
}

[[nodiscard]] inline CoreSkyUniformBytes core_sky_uniforms(
    const std::array<std::uint8_t, 48>& globals,
    const camera::GlmMat4& projection,
    const camera::GlmMat4& model_view,
    std::array<float, 4> color,
    std::array<float, 4> fog_color,
    std::array<float, 6> fog) {
  CoreSkyUniformBytes bytes{};
  const camera::GlmMat4 identity = camera::GlmMat4::identity();
  const std::array<float, 4> color_copy = color;
  std::memcpy(bytes.data(), globals.data(), globals.size());
  std::memcpy(bytes.data() + 256, projection.m.data(), sizeof(projection.m));
  std::memcpy(bytes.data() + 512, model_view.m.data(), sizeof(model_view.m));
  std::memcpy(bytes.data() + 576, identity.m.data(), sizeof(identity.m));
  std::memcpy(bytes.data() + 640, color_copy.data(), sizeof(color_copy));
  std::memcpy(bytes.data() + 768, fog_color.data(), sizeof(fog_color));
  std::memcpy(bytes.data() + 784, fog.data(), sizeof(fog));
  return bytes;
}

} // namespace facile::renderer
