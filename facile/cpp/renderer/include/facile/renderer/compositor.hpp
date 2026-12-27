#pragma once

// Splitscreen compositor geometry from gfx/compositor.rs.

#include <algorithm>
#include <array>
#include <cstdint>

namespace facile::renderer {

// Size of the part of an offscreen view that can be copied at `at` without
// writing beyond the compositor surface. The saturating subtraction matches
// Rust's u32::saturating_sub for views that are already outside the surface.
[[nodiscard]] constexpr std::array<std::uint32_t, 2> clipped_compositor_size(
    std::array<std::uint32_t, 2> view,
    std::array<std::uint32_t, 2> at,
    std::array<std::uint32_t, 2> surface) {
  const auto available = [](std::uint32_t extent, std::uint32_t offset) {
    return extent >= offset ? extent - offset : 0U;
  };
  return {std::min(view[0], available(surface[0], at[0])),
          std::min(view[1], available(surface[1], at[1]))};
}

struct CompositorView {
  std::array<std::uint32_t, 2> size{};
  std::array<std::uint32_t, 2> at{};
};

// Returns the copy extent for one view in a surface-sized compositor target.
[[nodiscard]] constexpr std::array<std::uint32_t, 2> compositor_copy_extent(
    CompositorView view, std::array<std::uint32_t, 2> surface) {
  return clipped_compositor_size(view.size, view.at, surface);
}

} // namespace facile::renderer
