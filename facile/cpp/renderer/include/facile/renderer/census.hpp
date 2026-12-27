#pragma once

// Renderer memory/status report contract from gfx/census.rs.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace facile::renderer {

struct CensusSection {
  std::uint64_t solid_slots = 0;
  bool translucent = false;
};

struct CensusLodTile {
  std::uint8_t level = 0;
  std::uint32_t solid_quads = 0;
  std::uint32_t translucent_quads = 0;
  CensusSection mesh;
};

struct CensusNamedBytes {
  std::string_view name;
  std::uint64_t bytes = 0;
};

struct RendererCensusInput {
  std::uint64_t terrain_vertex_stride = 0;
  std::vector<CensusSection> resident_sections;
  std::vector<CensusSection> held_sections;
  std::vector<CensusLodTile> lod_tiles;
  std::uint64_t section_arena_bytes = 0;
  std::uint64_t translucent_arena_bytes = 0;
  std::uint64_t sorted_index_bytes = 0;
  std::uint64_t quad_index_bytes = 0;
  std::uint64_t sprite_texture_bytes = 0;
  std::uint64_t pbr_texture_bytes = 0;
  std::uint64_t flat_draw_bytes = 0;
  std::uint64_t visibility_buffer_bytes = 0;
  std::array<std::size_t, 4> cpu_bookkeeping_bytes{};
  bool packed_quads = false;
  bool far_packing = false;
};

struct RendererCensus {
  [[nodiscard]] static std::uint64_t section_vertices(const CensusSection& section,
                                                       std::uint64_t stride) {
    const std::uint64_t vertices = section.solid_slots + (section.translucent ? 4ULL : 0ULL);
    return vertices * stride;
  }

  [[nodiscard]] static std::size_t resident_sections(const RendererCensusInput& input) {
    return input.resident_sections.size();
  }

  [[nodiscard]] static std::uint64_t lod_quads(const RendererCensusInput& input) {
    std::uint64_t total = 0;
    for (const auto& tile : input.lod_tiles)
      total += static_cast<std::uint64_t>(tile.solid_quads) + tile.translucent_quads;
    return total;
  }

  [[nodiscard]] static std::vector<std::array<std::uint64_t, 2>> lod_levels(
      const RendererCensusInput& input) {
    std::vector<std::array<std::uint64_t, 2>> levels;
    for (const auto& tile : input.lod_tiles) {
      const auto level = static_cast<std::size_t>(tile.level);
      if (levels.size() <= level) levels.resize(level + 1, {0, 0});
      ++levels[level][0];
      levels[level][1] += static_cast<std::uint64_t>(tile.solid_quads) + tile.translucent_quads;
    }
    return levels;
  }

  [[nodiscard]] static std::array<bool, 2> packed_layout(const RendererCensusInput& input) {
    return {input.packed_quads, input.far_packing};
  }

  [[nodiscard]] static std::array<std::uint64_t, 2> vertex_bytes_split(
      const RendererCensusInput& input) {
    std::uint64_t near = 0;
    std::uint64_t far = 0;
    for (const auto& section : input.resident_sections)
      near += section_vertices(section, input.terrain_vertex_stride);
    for (const auto& tile : input.lod_tiles)
      far += section_vertices(tile.mesh, input.terrain_vertex_stride);
    return {near, far};
  }

  [[nodiscard]] static std::array<std::uint64_t, 2> section_vertex_bytes(
      const RendererCensusInput& input) {
    const auto split = vertex_bytes_split(input);
    return {input.section_arena_bytes + input.translucent_arena_bytes, split[0] + split[1]};
  }

  [[nodiscard]] static std::vector<CensusNamedBytes> gpu_census(
      const RendererCensusInput& input) {
    const auto split = vertex_bytes_split(input);
    std::uint64_t held = 0;
    for (const auto& section : input.held_sections)
      held += section_vertices(section, input.terrain_vertex_stride);
    return {
        {"section_arena_pages", input.section_arena_bytes},
        {"translucent_arena_pages", input.translucent_arena_bytes},
        {"sorted_index_pages", input.sorted_index_bytes},
        {"near_section_vertices", split[0]},
        {"held_section_vertices", held},
        {"far_tile_vertices", split[1]},
        {"quad_indices", input.quad_index_bytes},
        {"block_sprites", input.sprite_texture_bytes},
        {"pbr_maps", input.pbr_texture_bytes},
        {"flat_draws", input.flat_draw_bytes},
        {"visibility_buffer", input.visibility_buffer_bytes},
    };
  }

  [[nodiscard]] static std::array<CensusNamedBytes, 4> cpu_census(
      const RendererCensusInput& input) {
    return {{{"resident_sections", input.cpu_bookkeeping_bytes[0]},
             {"far_tiles", input.cpu_bookkeeping_bytes[1]},
             {"block_entities", input.cpu_bookkeeping_bytes[2]},
             {"light_sources", input.cpu_bookkeeping_bytes[3]}}};
  }

  [[nodiscard]] static std::vector<std::pair<std::string, std::uint64_t>> sort_allocator_labels(
      std::vector<std::pair<std::string, std::uint64_t>> labels) {
    std::sort(labels.begin(), labels.end(), [](const auto& a, const auto& b) {
      return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return labels;
  }
};

} // namespace facile::renderer
