#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace facile::renderer::pack_images {

enum class ImageKind : std::uint8_t { Color, Custom, ColorBefore, CustomBefore, StandIn };
struct ImageRef { ImageKind kind{}; std::uint8_t index = 0; };

// Mirrors pack_post::befores: bitsets of resources copied before a dispatch.
struct BeforeMasks { std::uint16_t colors = 0; std::uint64_t customs = 0; };
[[nodiscard]] inline BeforeMasks befores(const std::vector<std::pair<std::uint32_t, ImageRef>>& images) {
  BeforeMasks out;
  for (const auto& entry : images) {
    const auto image = entry.second;
    if (image.kind == ImageKind::ColorBefore) out.colors |= static_cast<std::uint16_t>(1u << image.index);
    if (image.kind == ImageKind::CustomBefore) out.customs |= std::uint64_t{1} << image.index;
  }
  return out;
}

[[nodiscard]] inline std::uint16_t image_buffers(const std::vector<ImageRef>& images) {
  std::uint16_t mask = 0;
  for (const auto image : images)
    if (image.kind == ImageKind::Color) mask |= static_cast<std::uint16_t>(1u << image.index);
  return mask;
}

} // namespace facile::renderer::pack_images
