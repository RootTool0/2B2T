#pragma once

// Shader-pack line input contract from gfx/pack_lines.rs.

#include <array>
#include <cstdint>
#include <string_view>

namespace facile::renderer::pack_lines {

struct Edge {
  std::array<float, 3> start{};
  std::array<float, 3> end{};
  std::uint32_t argb = 0;
  float width = 0.0F;
};
static_assert(sizeof(Edge) == 32);

// The pack pipeline draws two triangles per edge: corners 0,1,2 and 2,1,3.
[[nodiscard]] constexpr std::uint32_t corner_for_vertex(std::uint32_t vertex) {
  return vertex < 3 ? vertex : vertex == 3 ? 2 : vertex == 4 ? 1 : 3;
}

// ARGB is stored as a little-endian u32. The shader receives the normalized
// RGBA order after the Rust source's `.zyxw` swizzle.
[[nodiscard]] constexpr std::array<std::uint8_t, 4> rgba_bytes(std::uint32_t argb) {
  return {static_cast<std::uint8_t>((argb >> 16) & 0xffu),
          static_cast<std::uint8_t>((argb >> 8) & 0xffu),
          static_cast<std::uint8_t>(argb & 0xffu),
          static_cast<std::uint8_t>((argb >> 24) & 0xffu)};
}

inline constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kAttributes{{
    {"vaPosition", "hz_Vertex.xyz"},
    {"vaColor", "hz_Color"},
    {"vaNormal", "hz_Normal"},
}};

inline constexpr std::string_view kDeclarations =
    "layout(location = 0) in vec3 hz_l_start;\n"
    "layout(location = 1) in vec3 hz_l_end;\n"
    "layout(location = 2) in vec4 hz_l_argb;\n"
    "layout(location = 3) in float hz_l_width;\n"
    "int hz_l_c;\n";

inline constexpr std::string_view kVertexBody =
    "int hz_l_v = int(gl_VertexIndex);\n"
    "hz_l_c = hz_l_v < 3 ? hz_l_v : hz_l_v == 3 ? 2 : hz_l_v == 4 ? 1 : 3;\n"
    "hz_Vertex = vec4(hz_l_c >= 2 ? hz_l_end : hz_l_start, 1.0);\n"
    "hz_Color = hz_l_argb.zyxw;\n"
    "hz_Normal = normalize(hz_l_end - hz_l_start);\n"
    "hz_MultiTexCoord0 = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "hz_MultiTexCoord1 = vec4(240.0, 240.0, 0.0, 1.0);\n"
    "hz_MultiTexCoord2 = hz_MultiTexCoord1;\n";

inline constexpr std::string_view kAfterVertex =
    "vec4 hz_l_a = hz_ModelViewProjectionMatrix * vec4(hz_l_start, 1.0);\n"
    "vec4 hz_l_b = hz_ModelViewProjectionMatrix * vec4(hz_l_end, 1.0);\n"
    "vec2 hz_l_d = (hz_l_b.xy / hz_l_b.w - hz_l_a.xy / hz_l_a.w) * hz_target.xy;\n"
    "hz_l_d = dot(hz_l_d, hz_l_d) > 1e-12 ? normalize(hz_l_d) : vec2(1.0, 0.0);\n"
    "vec2 hz_l_o = vec2(-hz_l_d.y, hz_l_d.x) * hz_l_width / hz_target.xy;\n"
    "if (hz_l_o.x < 0.0) hz_l_o = -hz_l_o;\n"
    "if ((hz_l_c & 1) != 0) hz_l_o = -hz_l_o;\n"
    "gl_Position.xy += hz_l_o * gl_Position.w;\n";

} // namespace facile::renderer::pack_lines
