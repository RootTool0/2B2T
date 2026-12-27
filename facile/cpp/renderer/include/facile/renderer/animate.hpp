#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include <span>
#include <optional>

namespace facile::renderer::animate {

inline constexpr std::uint32_t kJobBytes = 20;
inline constexpr std::uint32_t kWorkgroupEdge = 8;
struct Job {
  std::array<std::uint32_t, 5> words{}; // layer, current, next, millis, edge
};
struct GroupKey { std::uint32_t array = 0; std::size_t buffer = 0; };
[[nodiscard]] constexpr GroupKey group_key(std::uint32_t layer, std::uint32_t split,
                                           std::size_t buffer) {
  return {layer / split, buffer};
}
[[nodiscard]] constexpr std::uint32_t local_layer(std::uint32_t layer,
                                                  std::uint32_t split) {
  return layer % split;
}
[[nodiscard]] constexpr bool frame_buffer_fits(std::uint64_t used,
                                               std::uint64_t addition,
                                               std::uint64_t limit) {
  return addition <= limit && used <= limit - addition;
}
[[nodiscard]] constexpr std::uint32_t frame_word_offset(std::size_t byte_size) {
  return static_cast<std::uint32_t>(byte_size / 4u);
}
struct Blend { std::uint32_t frame = 0, next = 0, millis = 0; };
struct ModeInputs {
  std::int64_t day_time = 0;
  float weather = 0.0F;
  std::optional<std::uint64_t> screen;
  std::int64_t screen_time = 0;
};
inline void set_mode_inputs(ModeInputs& state, std::int64_t day_time,
                            float rain, float thunder,
                            std::optional<std::uint64_t> screen) {
  state.screen_time = screen && state.screen && *screen == *state.screen
      ? state.screen_time + 1 : 0;
  state.screen = screen;
  state.day_time = day_time;
  state.weather = rain + thunder;
}
struct SpriteState { bool shown = false; Blend blend{}; };
// collect's frame-change predicate: an unseen sprite always queues, a shown
// sprite queues only when one of the three blend fields changes.
[[nodiscard]] constexpr bool needs_job(const SpriteState& state, Blend blend) {
  return !state.shown || state.blend.frame != blend.frame ||
         state.blend.next != blend.next || state.blend.millis != blend.millis;
}
[[nodiscard]] inline std::array<std::uint8_t, kJobBytes> encode_job(const Job& job) {
  std::array<std::uint8_t, kJobBytes> bytes{};
  for (std::size_t i = 0; i < job.words.size(); ++i)
    for (unsigned b = 0; b < 4; ++b)
      bytes[i * 4 + b] = static_cast<std::uint8_t>(job.words[i] >> (b * 8));
  return bytes;
}

[[nodiscard]] constexpr std::size_t active_layer_words(std::size_t layer_count) {
  return (layer_count + 63u) / 64u;
}
[[nodiscard]] constexpr bool layer_active(const std::uint64_t* words, std::size_t count,
                                          std::uint32_t layer) {
  const auto word = static_cast<std::size_t>(layer / 64u);
  return word < count && (words[word] & (std::uint64_t{1} << (layer % 64u))) != 0;
}
[[nodiscard]] constexpr bool compute_supported(bool compute_shaders,
                                               std::uint32_t storage_textures,
                                               std::uint32_t storage_buffers) {
  return compute_shaders && storage_textures >= 1 && storage_buffers >= 2;
}

[[nodiscard]] constexpr std::uint32_t source_edge(std::uint32_t native_size,
                                                  std::uint32_t array_size) {
  const bool power_of_two = native_size != 0 && (native_size & (native_size - 1)) == 0;
  return power_of_two && native_size < array_size ? native_size : array_size;
}

// Integer channel interpolation from gfx/animate.wgsl. The +500 rounds
// half values upward identically on CPU and GPU.
[[nodiscard]] constexpr std::uint32_t mix_rgba8(std::uint32_t current,
                                                std::uint32_t next,
                                                std::uint32_t millis) {
  if (millis == 0) return current;
  const std::uint32_t inverse = 1000u - millis;
  std::uint32_t result = 0;
  for (unsigned shift : {0u, 8u, 16u, 24u}) {
    const auto a = (current >> shift) & 0xffu;
    const auto b = (next >> shift) & 0xffu;
    result |= ((a * inverse + b * millis + 500u) / 1000u) << shift;
  }
  return result;
}

[[nodiscard]] constexpr std::uint32_t mip_texel(std::uint32_t x, std::uint32_t y,
                                                std::uint32_t size, std::uint32_t edge) {
  if (size >= edge) {
    const auto scale = size / edge;
    return y / scale * edge + x / scale;
  }
  return 4u * (edge * edge - size * size) / 3u + y * size + x;
}

} // namespace facile::renderer::animate
