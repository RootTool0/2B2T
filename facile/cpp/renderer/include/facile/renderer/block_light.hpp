#pragma once

// CPU grid construction from crates/horizon-client-render/src/gfx/block_light.rs.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace facile::renderer {

inline constexpr std::uint32_t kBlockLightSize = 64;
inline constexpr float kBlockLightCell = 2.0F;
inline constexpr std::int32_t kBlockLightStep = 16;
inline constexpr std::size_t kBlockLightMaxSources = 2048;
inline constexpr float kBlockLightColorRange = 4.0F;
// Java 26.3's world minimum Y is -64, so section coordinates are offset by -4.
inline constexpr std::int32_t kBlockLightSectionYOffset = -4;

struct BlockLightSectionKey {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  friend bool operator==(const BlockLightSectionKey&, const BlockLightSectionKey&) = default;
};

struct BlockLightSectionKeyHash {
  std::size_t operator()(const BlockLightSectionKey& key) const noexcept {
    std::size_t h = std::hash<std::int32_t>{}(key.x);
    h ^= std::hash<std::int32_t>{}(key.y) + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
    h ^= std::hash<std::int32_t>{}(key.z) + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
    return h;
  }
};

struct BlockLightSource {
  std::array<std::int32_t, 3> position{};
  std::uint32_t state = 0;
};

struct BlockLightProperties {
  std::array<float, 3> color{};
  std::uint8_t level = 0;
};

using BlockLightTable = std::unordered_map<std::uint32_t, BlockLightProperties>;
using BlockLightSections =
    std::unordered_map<BlockLightSectionKey, std::vector<BlockLightSource>, BlockLightSectionKeyHash>;

struct BlockLightGrid {
  std::array<float, 4> corner{};
  std::vector<std::uint8_t> cells;

  [[nodiscard]] static std::vector<std::uint8_t> build(
      const BlockLightTable& table, const std::array<std::int32_t, 3>& origin,
      const std::array<double, 3>& camera, const BlockLightSections& sections) {
    constexpr std::size_t n = kBlockLightSize;
    std::vector<std::uint8_t> cells(n * n * n * 4U, 0);
    if (table.empty()) return cells;

    const std::int32_t span = static_cast<std::int32_t>(kBlockLightSize * kBlockLightCell);
    const auto div_floor = [](std::int32_t value, std::int32_t divisor) {
      const std::int32_t quotient = value / divisor;
      const std::int32_t remainder = value % divisor;
      return quotient - ((remainder < 0) ? 1 : 0);
    };
    std::array<std::int32_t, 3> low{};
    std::array<std::int32_t, 3> high{};
    for (int i = 0; i < 3; ++i) {
      low[i] = div_floor(origin[i] - 15, 16);
      high[i] = div_floor(origin[i] + span + 15, 16);
    }

    struct Source {
      std::array<float, 3> local{};
      std::array<float, 3> color{};
      float reach = 0.0F;
      double distance_squared = 0.0;
    };
    std::vector<Source> sources;
    for (const auto& [raw_key, lights] : sections) {
      const BlockLightSectionKey key{raw_key.x, raw_key.y + kBlockLightSectionYOffset, raw_key.z};
      if (key.x < low[0] || key.x > high[0] || key.y < low[1] || key.y > high[1] ||
          key.z < low[2] || key.z > high[2]) {
        continue;
      }
      for (const auto& light : lights) {
        const auto found = table.find(light.state);
        if (found == table.end()) continue;
        const auto& properties = found->second;
        const std::array<double, 3> center{
            static_cast<double>(light.position[0]) + 0.5,
            static_cast<double>(light.position[1]) + 0.5,
            static_cast<double>(light.position[2]) + 0.5,
        };
        Source source;
        for (int i = 0; i < 3; ++i) {
          source.local[i] = static_cast<float>(center[i] - static_cast<double>(origin[i]));
          const double delta = center[i] - camera[i];
          source.distance_squared += delta * delta;
          source.color[i] = properties.color[i];
        }
        source.reach = static_cast<float>(properties.level);
        sources.push_back(source);
      }
    }
    if (sources.size() > kBlockLightMaxSources) {
      std::nth_element(sources.begin(), sources.begin() + kBlockLightMaxSources, sources.end(),
                       [](const Source& a, const Source& b) {
                         return a.distance_squared < b.distance_squared;
                       });
      sources.resize(kBlockLightMaxSources);
    }

    std::vector<std::array<float, 4>> sums(n * n * n);
    for (const Source& source : sources) {
      std::array<std::int32_t, 3> first{};
      std::array<std::int32_t, 3> last{};
      for (int i = 0; i < 3; ++i) {
        first[i] = std::clamp(static_cast<std::int32_t>(std::floor(
                           (source.local[i] - source.reach) / kBlockLightCell)), 0,
                              static_cast<std::int32_t>(n - 1));
        last[i] = std::clamp(static_cast<std::int32_t>(std::ceil(
                          (source.local[i] + source.reach) / kBlockLightCell)), 0,
                             static_cast<std::int32_t>(n - 1));
      }
      for (std::int32_t z = first[2]; z <= last[2]; ++z) {
        for (std::int32_t y = first[1]; y <= last[1]; ++y) {
          for (std::int32_t x = first[0]; x <= last[0]; ++x) {
            const std::array<float, 3> cell{
                (static_cast<float>(x) + 0.5F) * kBlockLightCell,
                (static_cast<float>(y) + 0.5F) * kBlockLightCell,
                (static_cast<float>(z) + 0.5F) * kBlockLightCell,
            };
            const float dx = cell[0] - source.local[0];
            const float dy = cell[1] - source.local[1];
            const float dz = cell[2] - source.local[2];
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (distance >= source.reach) continue;
            const float weight = std::pow(1.0F - distance / source.reach, 2.0F);
            auto& sum = sums[static_cast<std::size_t>(x) + n *
                              (static_cast<std::size_t>(y) + n * static_cast<std::size_t>(z))];
            sum[0] += source.color[0] * weight;
            sum[1] += source.color[1] * weight;
            sum[2] += source.color[2] * weight;
            sum[3] += weight;
          }
        }
      }
    }
    const auto byte = [](float value) {
      return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
    };
    for (std::size_t i = 0; i < sums.size(); ++i) {
      const auto& sum = sums[i];
      if (sum[3] <= 0.0F) continue;
      for (int channel = 0; channel < 3; ++channel)
        cells[i * 4U + static_cast<std::size_t>(channel)] =
            byte(sum[channel] / sum[3] / kBlockLightColorRange);
      cells[i * 4U + 3U] = byte(sum[3]);
    }
    return cells;
  }
};

} // namespace facile::renderer
