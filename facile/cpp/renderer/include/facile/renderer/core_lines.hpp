#pragma once

// Uniform packing for gfx/core_lines.rs. The shader creation path remains
// Vulkan-specific; this helper keeps the Rust std140 block layout exact.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "facile/renderer/view.hpp"

namespace facile::renderer {

inline constexpr std::array<std::uint64_t, 4> kCoreLineBlockOffsets{0, 256, 512, 768};
inline constexpr std::array<std::uint64_t, 4> kCoreLineBlockSizes{48, 64, 160, 48};

using CoreLineUniformBytes = std::array<std::uint8_t, 1024>;

[[nodiscard]] inline camera::GlmMat4 core_line_scaled_view(const camera::GlmMat4& view,
                                                          float layering) {
  camera::GlmMat4 result = view;
  // view * scale(layering): right multiplication scales each column.
  for (std::size_t column = 0; column < 3; ++column)
    for (std::size_t row = 0; row < 4; ++row)
      result.m[column * 4 + row] *= layering;
  return result;
}

[[nodiscard]] inline CoreLineUniformBytes core_line_uniforms(
    const std::array<std::uint8_t, 48>& globals,
    const gfx::View& view,
    const camera::GlmMat4& pose,
    const camera::GlmMat4& jitter,
    float layering,
    std::array<float, 4> fog_color,
    std::array<float, 6> fog) {
  CoreLineUniformBytes bytes{};
  const camera::GlmMat4 projection = camera::glm_mul(
      camera::glm_mul(jitter, view.projection), pose);
  const camera::GlmMat4 model_view = core_line_scaled_view(view.view, layering);
  const camera::GlmMat4 identity = camera::GlmMat4::identity();
  const std::array<float, 4> color_modulator{1.0F, 1.0F, 1.0F, 1.0F};

  std::memcpy(bytes.data(), globals.data(), globals.size());
  std::memcpy(bytes.data() + 256, projection.m.data(), sizeof(projection.m));
  std::memcpy(bytes.data() + 512, model_view.m.data(), sizeof(model_view.m));
  std::memcpy(bytes.data() + 576, identity.m.data(), sizeof(identity.m));
  std::memcpy(bytes.data() + 640, color_modulator.data(), sizeof(color_modulator));
  std::memcpy(bytes.data() + 768, fog_color.data(), sizeof(fog_color));
  std::memcpy(bytes.data() + 784, fog.data(), sizeof(fog));
  return bytes;
}

} // namespace facile::renderer
