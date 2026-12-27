#pragma once

#include "facile/core/position.hpp"

#include <cstdint>
#include <limits>

namespace facile::world {

// Port of horizon-world::worldgen::GenerationWriteZone. Coordinates use the
// same wrapping subtraction/abs behavior as Rust's i32 methods.
class GenerationWriteZone {
public:
  constexpr GenerationWriteZone(core::ChunkPos center, std::int32_t radius)
      : center_(center), radius_(radius) {}

  [[nodiscard]] constexpr bool contains_chunk(core::ChunkPos chunk) const {
    return within(center_.x, chunk.x) && within(center_.z, chunk.z);
  }

  [[nodiscard]] constexpr bool contains_block(core::BlockPos position) const {
    return contains_chunk(position.chunk());
  }

private:
  [[nodiscard]] constexpr bool within(std::int32_t center, std::int32_t value) const {
    const auto difference = static_cast<std::int32_t>(static_cast<std::uint32_t>(center) -
                                                       static_cast<std::uint32_t>(value));
    const auto magnitude = difference == std::numeric_limits<std::int32_t>::min()
                               ? difference
                               : (difference < 0 ? -difference : difference);
    return magnitude <= radius_;
  }

  core::ChunkPos center_;
  std::int32_t radius_;
};

// Vertical policy used while upgrading a chunk. Storage bounds are separate.
class UpgradeWriteHeight {
public:
  static constexpr UpgradeWriteHeight below_zero() { return UpgradeWriteHeight(-64, -1, Range{}); }

  constexpr UpgradeWriteHeight(std::int32_t min_y, std::int32_t height)
      : min_y_(min_y), max_y_(static_cast<std::int32_t>(
                                  static_cast<std::uint32_t>(min_y) +
                                  static_cast<std::uint32_t>(height) - 1U)) {}

  [[nodiscard]] constexpr bool contains(std::int32_t y) const {
    return y >= min_y_ && y <= max_y_;
  }

  [[nodiscard]] constexpr std::int32_t min_y() const { return min_y_; }
  [[nodiscard]] constexpr std::int32_t max_y() const { return max_y_; }

private:
  struct Range {};
  constexpr UpgradeWriteHeight(std::int32_t min_y, std::int32_t max_y, Range)
      : min_y_(min_y), max_y_(max_y) {}

  std::int32_t min_y_;
  std::int32_t max_y_;
};

} // namespace facile::world
