#pragma once

// Chunk fade timing and terrain instance encoding from gfx/section_fade.rs.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>

namespace facile::renderer {

inline constexpr float kTerrainUvSteps = 32768.0F;
inline constexpr float kChunkVisibilityThreshold = 0.3F;

[[nodiscard]] inline std::array<float, 4> section_instance(
    std::array<float, 3> origin, std::uint32_t fade, float visibility) {
  const float step = 1.0F / kTerrainUvSteps;
  float encoded = 0.0F;
  if (fade == 0) {
    const float clamped = std::clamp((1.0F - visibility) * 8388608.0F,
                                     0.0F, 8388607.0F);
    const auto faded = static_cast<std::uint32_t>(std::lround(clamped));
    std::uint32_t step_bits = 0;
    std::memcpy(&step_bits, &step, sizeof(step_bits));
    const std::uint32_t encoded_bits = step_bits | faded;
    std::memcpy(&encoded, &encoded_bits, sizeof(encoded));
  } else {
    encoded = -(static_cast<float>(fade) + step);
  }
  return {origin[0], origin[1], origin[2], encoded};
}

[[nodiscard]] inline float chunk_visibility(std::uint64_t elapsed_ms,
                                            std::uint64_t fade_ms) {
  if (elapsed_ms >= fade_ms) return 1.0F;
  // Rust's branch returns elapsed/fade as f32. Keep the zero-duration branch
  // in the completed case above, matching the comparison semantics.
  return static_cast<float>(elapsed_ms) / static_cast<float>(fade_ms);
}

[[nodiscard]] inline std::uint64_t fade_millis(float seconds) {
  return static_cast<std::uint64_t>(std::max(0.0, std::floor(static_cast<double>(seconds) * 1000.0)));
}

using FadeClock = std::chrono::steady_clock;

[[nodiscard]] inline float section_visibility(
    const std::optional<FadeClock::time_point>& uploaded,
    std::uint64_t fade_ms, FadeClock::time_point now) {
  if (!uploaded.has_value()) return 1.0F;
  const auto elapsed = now >= *uploaded
                           ? std::chrono::duration_cast<std::chrono::milliseconds>(now - *uploaded).count()
                           : 0;
  return chunk_visibility(static_cast<std::uint64_t>(elapsed), fade_ms);
}

} // namespace facile::renderer
