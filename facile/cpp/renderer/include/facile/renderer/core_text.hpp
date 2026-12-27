#pragma once

// CPU contracts from gfx/core_text.rs. Pipeline creation remains owned by the
// renderer's shader backend; the shared uniform packing is in core_lines.hpp.

#include <array>
#include <cstddef>
#include <cstdint>

namespace facile::renderer::core_text {

struct Attribute {
  const char* name;
  const char* type;
};

struct Glue {
  const Attribute* inputs;
  std::size_t input_count;
  const char* prelude;
  const char* setup;
  const char* finish;
  const char* vertex_id;
};

inline constexpr std::array<Attribute, 4> kWorldInputs{{
    {"Position", "vec3"}, {"Color", "vec4"}, {"UV0", "vec2"}, {"UV2", "ivec2"}}};
inline constexpr Glue kWorldGlue{
    kWorldInputs.data(), kWorldInputs.size(),
    "layout(location = 0) in vec3 hz_pos;\n"
    "layout(location = 1) in vec2 hz_uv;\n"
    "layout(location = 3) in vec4 hz_color;\n"
    "layout(location = 4) in uvec4 hz_light;",
    "Position = hz_pos; Color = hz_color; UV0 = hz_uv; UV2 = ivec2(hz_light.y, hz_light.x);",
    "", "int(gl_VertexIndex)"};

inline constexpr std::array<Attribute, 3> kSeeThroughInputs{{
    {"Position", "vec3"}, {"Color", "vec4"}, {"UV0", "vec2"}}};
inline constexpr Glue kSeeThroughGlue{
    kSeeThroughInputs.data(), kSeeThroughInputs.size(),
    "layout(location = 0) in vec3 hz_pos;\n"
    "layout(location = 1) in vec2 hz_uv;\n"
    "layout(location = 3) in vec4 hz_color;",
    "Position = hz_pos; Color = hz_color; UV0 = hz_uv;", "", "int(gl_VertexIndex)"};

inline constexpr std::array<std::uint64_t, 4> kBlockOffsets{0, 256, 512, 768};
inline constexpr std::array<std::uint64_t, 4> kBlockSizes{48, 64, 160, 48};

struct PackBlocks {
  std::array<std::uint8_t, 48> globals{};
  std::array<float, 6> fog{};
};

[[nodiscard]] inline PackBlocks pack_blocks(std::array<std::uint8_t, 48> globals,
                                            std::array<float, 4> fog,
                                            std::array<float, 2> ends) {
  return {globals, {fog[0], fog[1], fog[2], fog[3], ends[0], ends[1]}};
}

// The entity vertex stores light as sky then block; core text's UV2 expects
// block then sky. This is the exact swizzle performed by WORLD_GLUE.
[[nodiscard]] constexpr std::array<std::uint32_t, 2> uv2_from_sky_block(
    std::array<std::uint32_t, 2> sky_block) {
  return {sky_block[1], sky_block[0]};
}

} // namespace facile::renderer::core_text
