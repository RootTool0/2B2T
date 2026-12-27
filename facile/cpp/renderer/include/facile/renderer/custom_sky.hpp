#pragma once

// Custom sky layer data and static mesh from gfx/custom_sky.rs.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan.h>

namespace facile::renderer::custom_sky {

enum class Blend : std::uint8_t { Add, Subtract, Multiply, Dodge, Burn, Screen, Replace, Overlay, Alpha };
inline constexpr std::array<Blend, 9> kModes{Blend::Add, Blend::Subtract, Blend::Multiply, Blend::Dodge, Blend::Burn, Blend::Screen, Blend::Replace, Blend::Overlay, Blend::Alpha};
inline constexpr std::size_t kMaxDraws = 32;
inline constexpr std::uint64_t kUniformStride = 256;

struct BlendComponent { VkBlendFactor src_factor = VK_BLEND_FACTOR_ONE; VkBlendFactor dst_factor = VK_BLEND_FACTOR_ZERO; VkBlendOp operation = VK_BLEND_OP_ADD; };

[[nodiscard]] constexpr BlendComponent blend(Blend mode) {
  switch (mode) {
    case Blend::Add: return {VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD};
    case Blend::Subtract: return {VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_REVERSE_SUBTRACT};
    case Blend::Multiply: return {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_OP_ADD};
    case Blend::Dodge: return {VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD};
    case Blend::Burn: return {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_OP_ADD};
    case Blend::Screen: return {VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_OP_ADD};
    case Blend::Replace: return {VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD};
    case Blend::Overlay: return {VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_OP_ADD};
    case Blend::Alpha: return {VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD};
  }
  return {};
}

struct Uniform {
  std::array<float, 16> clip_from_sky{};
  float brightness = 0.0F;
  std::uint32_t mode = 0;
  std::array<std::uint32_t, 2> pad{};
  std::array<float, 4> hdr_settings{};
  std::array<float, 4> hdr_gains{};
  std::array<float, 4> hdr_light{};
};
static_assert(sizeof(Uniform) == 128);

struct Vertex { std::array<float, 3> position{}; std::array<float, 2> uv{}; std::array<float, 4> cell{}; };
static_assert(sizeof(Vertex) == 36);

enum class Face : std::uint8_t { Bottom, Top, South, West, North, East };
inline constexpr std::array<Face, 6> kFaces{Face::Bottom, Face::Top, Face::South, Face::West, Face::North, Face::East};

[[nodiscard]] constexpr std::array<float, 4> cell(Face face) {
  int column = 0, row = 0;
  switch (face) {
    case Face::Bottom: column = 0; row = 0; break;
    case Face::Top: column = 1; row = 0; break;
    case Face::South: column = 2; row = 0; break;
    case Face::West: column = 0; row = 1; break;
    case Face::North: column = 1; row = 1; break;
    case Face::East: column = 2; row = 1; break;
  }
  const float u = static_cast<float>(column) / 3.0F;
  const float v = static_cast<float>(row) / 2.0F;
  return {u, v, u + 1.0F / 3.0F, v + 0.5F};
}

[[nodiscard]] constexpr std::array<std::array<float, 3>, 4> corners(Face face) {
  switch (face) {
    case Face::North: return {{{-1, 1, -1}, {1, 1, -1}, {1, -1, -1}, {-1, -1, -1}}};
    case Face::South: return {{{1, 1, 1}, {-1, 1, 1}, {-1, -1, 1}, {1, -1, 1}}};
    case Face::East: return {{{1, 1, -1}, {1, 1, 1}, {1, -1, 1}, {1, -1, -1}}};
    case Face::West: return {{{-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}, {-1, -1, 1}}};
    case Face::Top: return {{{-1, 1, 1}, {1, 1, 1}, {1, 1, -1}, {-1, 1, -1}}};
    case Face::Bottom: return {{{-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1}}};
  }
  return {};
}

[[nodiscard]] inline std::vector<Vertex> mesh() {
  std::vector<Vertex> out;
  out.reserve(36);
  for (Face face : kFaces) {
    const auto texture_cell = cell(face);
    const std::array<std::array<float, 2>, 4> uv{{{texture_cell[0], texture_cell[1]}, {texture_cell[2], texture_cell[1]}, {texture_cell[2], texture_cell[3]}, {texture_cell[0], texture_cell[3]}}};
    const auto face_corners = corners(face);
    for (std::size_t index : {0u, 1u, 2u, 0u, 2u, 3u}) out.push_back(Vertex{face_corners[index], uv[index], texture_cell});
  }
  return out;
}

} // namespace facile::renderer::custom_sky
