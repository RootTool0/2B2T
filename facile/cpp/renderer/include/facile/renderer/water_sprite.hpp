#pragma once

#include <array>
#include <cstdint>

namespace facile::renderer {

// One 256x256 layer, with the still and flow strips in its upper and lower halves.
struct WaterSprites {
  static constexpr unsigned side = 256, cell = 32, frames = 32;
  struct Clip {
    unsigned count = 1, ticks = 1;
    [[nodiscard]] unsigned frame(std::uint64_t tick) const {
      return static_cast<unsigned>((tick / ticks) % count);
    }
  };
  Clip still, flow;

  [[nodiscard]] std::array<float, 3> slots(std::uint64_t tick, unsigned layer) const {
    return {float(still.frame(tick)), float(frames + flow.frame(tick)), float(layer)};
  }
};

// The mesh starts each side at its bottom right. FluidRenderer starts at top left.
inline std::array<float, 2> water_uv(float u, float v, bool side, float dx, float dz) {
  if (side) return {(.5F - .5F * u), .5F * v};
  if (dx == 0 && dz == 0) return {u, v};
  const float x = u - .5F, z = v - .5F;
  return {.5F + .5F * (x * dz - z * dx), .5F + .5F * (x * dx + z * dz)};
}

} // namespace facile::renderer
