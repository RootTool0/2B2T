#pragma once

// CPU batch contract and upload preparation from gfx/world_primitives.rs.

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "facile/renderer/sky_vertex.hpp"

namespace facile::renderer::world_primitives {

struct Batch {
  std::span<const SkyVertex> quads{};
  std::span<const SkyVertex> quads_through{};
  std::span<const std::array<float, 8>> lines{};
  std::span<const std::array<float, 8>> lines_through{};

  [[nodiscard]] bool empty() const noexcept {
    return quads.empty() && quads_through.empty() && lines.empty() && lines_through.empty();
  }
};

// Matches Rust Globals: view_proj followed by viewport.
struct Globals {
  std::array<float, 16> view_proj{};
  std::array<float, 4> viewport{};
};
static_assert(sizeof(Globals) == 80);

struct Counts {
  std::uint32_t quads = 0;
  std::uint32_t quads_through = 0;
  std::uint32_t lines = 0;
  std::uint32_t lines_through = 0;
};

[[nodiscard]] inline Counts counts(const Batch& batch) noexcept {
  return {
      static_cast<std::uint32_t>(batch.quads.size() / 4),
      static_cast<std::uint32_t>(batch.quads_through.size() / 4),
      static_cast<std::uint32_t>(batch.lines.size()),
      static_cast<std::uint32_t>(batch.lines_through.size()),
  };
}

[[nodiscard]] inline std::vector<SkyVertex> collect_quads(const Batch& batch) {
  std::vector<SkyVertex> out;
  const Counts c = counts(batch);
  out.reserve(static_cast<std::size_t>(c.quads + c.quads_through) * 4);
  const auto append = [&out](std::span<const SkyVertex> vertices) {
    const std::size_t complete = vertices.size() / 4 * 4;
    out.insert(out.end(), vertices.begin(), vertices.begin() + static_cast<std::ptrdiff_t>(complete));
  };
  append(batch.quads);
  append(batch.quads_through);
  return out;
}

[[nodiscard]] inline std::vector<std::array<float, 8>> collect_lines(const Batch& batch) {
  std::vector<std::array<float, 8>> out;
  out.reserve(batch.lines.size() + batch.lines_through.size());
  out.insert(out.end(), batch.lines.begin(), batch.lines.end());
  out.insert(out.end(), batch.lines_through.begin(), batch.lines_through.end());
  return out;
}

// The index buffer used by the Rust renderer: two triangles for every quad,
// with the through-wall quads following the depth-tested quads.
[[nodiscard]] inline std::vector<std::uint32_t> quad_indices(std::uint32_t quad_count) {
  std::vector<std::uint32_t> out;
  out.reserve(static_cast<std::size_t>(quad_count) * 6);
  for (std::uint32_t quad = 0; quad < quad_count; ++quad) {
    const std::uint32_t base = quad * 4;
    out.insert(out.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
  }
  return out;
}

[[nodiscard]] inline Globals globals(const std::array<float, 16>& view_proj,
                                     std::array<std::uint32_t, 2> viewport) {
  return {view_proj, {static_cast<float>(viewport[0]), static_cast<float>(viewport[1]), 0.0F, 0.0F}};
}

} // namespace facile::renderer::world_primitives
