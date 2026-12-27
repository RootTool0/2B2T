#pragma once

#include "facile/world/chunk.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstdint>

namespace facile::world {

struct FluidStatus {
  std::int32_t level;
  BlockStateId state;

  [[nodiscard]] constexpr BlockStateId at(std::int32_t y, BlockStateId air) const {
    return y < level ? state : air;
  }
  friend constexpr bool operator==(FluidStatus, FluidStatus) = default;
};

// Horizon noise_based::similarity: positive values blend nearby fluid cells;
// distance differences are evaluated as signed 32-bit wrapping subtraction.
[[nodiscard]] constexpr double aquifer_similarity(std::int32_t first_distance,
                                                  std::int32_t second_distance) {
  const auto delta = static_cast<std::uint32_t>(second_distance) -
                     static_cast<std::uint32_t>(first_distance);
  const auto signed_delta = std::bit_cast<std::int32_t>(delta);
  return 1.0 - static_cast<double>(signed_delta) / 25.0;
}

// Port of worldgen::aquifer::GlobalFluidPicker from Horizon 26.3.
class GlobalFluidPicker {
public:
  constexpr GlobalFluidPicker(std::int32_t sea_level, BlockStateId default_fluid,
                              BlockStateId lava = kLavaState, BlockStateId air = kAirState,
                              bool disabled = false)
      : sea_level_(sea_level), default_fluid_(default_fluid), lava_(lava), air_(air),
        disabled_(disabled) {}

  [[nodiscard]] constexpr FluidStatus compute(std::array<std::int32_t, 3> position) const {
    if (disabled_) return {-4064, air_};
    if (position[1] < std::min(-54, sea_level_)) return {-54, lava_};
    return {sea_level_, default_fluid_};
  }
  [[nodiscard]] constexpr FluidStatus compute(std::int32_t y) const {
    return compute({0, y, 0});
  }

private:
  std::int32_t sea_level_;
  BlockStateId default_fluid_;
  BlockStateId lava_;
  BlockStateId air_;
  bool disabled_;
};

// A picker may use any world coordinate, matching Horizon's FluidPicker trait.
template <typename Picker>
concept FluidPicker = requires(const Picker& picker, std::array<std::int32_t, 3> position) {
  { picker.compute(position) } -> std::same_as<FluidStatus>;
};

// Horizon's DisabledAquifer returns no override for positive density and the
// selected picker's state otherwise.
template <FluidPicker Picker>
class DisabledAquifer {
public:
  constexpr DisabledAquifer(Picker picker, BlockStateId air = kAirState)
      : picker_(picker), air_(air) {}

  [[nodiscard]] constexpr bool compute_substance(std::array<std::int32_t, 3> position, double density,
                                                 BlockStateId& result) const {
    if (density > 0.0) return false;
    result = picker_.compute(position).at(position[1], air_);
    return true;
  }
  [[nodiscard]] constexpr bool compute_substance(std::int32_t y, double density,
                                                 BlockStateId& result) const {
    return compute_substance({0, y, 0}, density, result);
  }

  [[nodiscard]] constexpr bool should_schedule_fluid_update() const { return false; }

private:
  Picker picker_;
  BlockStateId air_;
};

} // namespace facile::world
