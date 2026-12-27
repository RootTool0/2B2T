#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

namespace facile::core {

enum class RoundMode { Floor, Round, Ceil, Truncate };

namespace density_rounding_detail {

// Rust's `f32 as i32` conversion: NaN -> 0, out of range saturates, otherwise
// truncates toward zero. A direct C++ cast is undefined outside that range.
[[nodiscard]] inline std::int32_t saturating_i32(float value) noexcept {
  if (std::isnan(value)) return 0;
  if (value >= 2147483648.0f) return std::numeric_limits<std::int32_t>::max();
  if (value <= -2147483648.0f) return std::numeric_limits<std::int32_t>::min();
  return static_cast<std::int32_t>(value);
}

}  // namespace density_rounding_detail

[[nodiscard]] inline float round_mode_integer(RoundMode mode, float value) noexcept {
  switch (mode) {
    case RoundMode::Floor:
      return static_cast<float>(std::floor(static_cast<double>(value)));
    case RoundMode::Ceil:
      return static_cast<float>(std::ceil(static_cast<double>(value)));
    case RoundMode::Truncate:
      // Zero (including -0.0) takes the ceil branch, as in the Rust `value > 0.0` test.
      return static_cast<float>(value > 0.0f ? std::floor(static_cast<double>(value))
                                             : std::ceil(static_cast<double>(value)));
    case RoundMode::Round: {
      // Java Math.round(float): ties toward +infinity, NaN -> 0, saturated i32.
      const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
      const std::int32_t shift = 149 - static_cast<std::int32_t>((bits >> 23) & 0xffu);
      std::int32_t rounded = 0;
      if (shift >= 0 && shift < 32) {
        std::int32_t significand =
            static_cast<std::int32_t>((bits & 0x7fffffu) | 0x800000u);
        if ((bits & 0x80000000u) != 0u) significand = -significand;
        rounded = ((significand >> shift) + 1) >> 1;
      } else {
        rounded = density_rounding_detail::saturating_i32(value);
      }
      return static_cast<float>(rounded);
    }
  }
  return 0.0f;
}

[[nodiscard]] inline float round_mode_apply(RoundMode mode, float input, float multiple) noexcept {
  if (multiple == 0.0f) return input;
  return round_mode_integer(mode, input / multiple) * multiple;
}

} // namespace facile::core
