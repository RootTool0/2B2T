#include "facile/world/end_islands.hpp"

#include "facile/core/noise_simplex.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace facile::world {
namespace {
using namespace core::interpolation;
using Position = std::array<std::int32_t, 3>;

class EndIslands final : public DensitySampler {
public:
  explicit EndIslands(std::int64_t seed) : noise_(make_noise(seed)) {}
  DensityResult<float> sample_value(SamplerContext&, Position p) const override {
    return DensityResult<float>::ok(density(p[0], p[2]));
  }
  DensityResult<void> sample_volume(SamplerContext&, std::span<float> output,
                                    DensityVolume volume) const override {
    if (output.size() < volume.size())
      return DensityResult<void>::err(SampleError::from_volume(DensityError::BufferTooShort));
    const auto sizes = volume.sizes();
    const auto minimum = volume.minimum();
    const auto steps = volume.steps();
    const auto end = [&](std::size_t axis) -> std::optional<std::int32_t> {
      const auto value = static_cast<std::int64_t>(minimum[axis]) +
                        static_cast<std::int64_t>(sizes[axis] - 1) * steps[axis];
      if (value < INT32_MIN || value > INT32_MAX) return std::nullopt;
      return static_cast<std::int32_t>(value);
    };
    const auto end_x = end(0), end_z = end(2);
    const auto first_x = minimum[0] / 8 / 2 - 12;
    const auto first_z = minimum[2] / 8 / 2 - 12;
    const auto last_x = end_x ? *end_x / 8 / 2 + 12 : first_x + 64;
    const auto last_z = end_z ? *end_z / 8 / 2 + 12 : first_z + 64;
    std::vector<std::array<std::int32_t, 2>> islands;
    if (sizes[0] * sizes[2] >= 4 && last_x - first_x < 64 && last_z - first_z < 64) {
      for (auto x = first_x; x <= last_x; ++x) {
        for (auto z = first_z; z <= last_z; ++z) {
          const auto ix = static_cast<std::int64_t>(x), iz = static_cast<std::int64_t>(z);
          if (ix * ix + iz * iz <= 4096 || noise_.get2(x, z) >= -0.9F) continue;
          islands.push_back({x, z});
        }
      }
    }
    std::size_t index = 0;
    for (std::size_t z = 0; z < sizes[2]; ++z) {
      const auto bz = volume.coordinate(2, z);
      for (std::size_t x = 0; x < sizes[0]; ++x) {
        const auto bx = volume.coordinate(0, x);
        const float value = islands.empty() ? density(bx, bz) : density_from_islands(bx, bz, islands);
        for (std::size_t y = 0; y < sizes[1]; ++y) output[index++] = value;
      }
    }
    return DensityResult<void>::ok();
  }
private:
  float density(std::int32_t x, std::int32_t z) const {
    return (island_height(x / 8, z / 8) - 8.0F) / 128.0F;
  }
  float density_from_islands(std::int32_t x, std::int32_t z,
                             const std::vector<std::array<std::int32_t, 2>>& islands) const {
    x /= 8; z /= 8;
    const auto cx = x / 2, cz = z / 2;
    float height = -100.0F;
    for (const auto& island : islands) {
      const auto ox = island[0] - cx, oz = island[1] - cz;
      if (ox < -12 || ox > 12 || oz < -12 || oz > 12) continue;
      const float scale = std::fmod(std::abs(static_cast<float>(island[0])) * 3439.0F +
                                    std::abs(static_cast<float>(island[1])) * 147.0F, 13.0F) + 9.0F;
      const float dx = static_cast<float>(x % 2 - ox * 2), dz = static_cast<float>(z % 2 - oz * 2);
      const float candidate = std::clamp(100.0F - static_cast<float>(std::sqrt(
          static_cast<double>(dx * dx + dz * dz))) * scale, -100.0F, 80.0F);
      height = std::max(height, candidate);
    }
    return (height - 8.0F) / 128.0F;
  }
  static core::SimplexNoise make_noise(std::int64_t seed) {
    core::LegacyRandom random(seed);
    random.consume_count(17292);
    return core::SimplexNoise::with_skipped_offsets(random, true);
  }
  float island_height(std::int32_t x, std::int32_t z) const {
    const std::int32_t cx = x / 2, cz = z / 2;
    const std::int32_t lx = x % 2, lz = z % 2;
    float height = -100.0F;
    for (std::int32_t ox = -12; ox <= 12; ++ox) {
      for (std::int32_t oz = -12; oz <= 12; ++oz) {
        const auto ix = static_cast<std::int64_t>(cx) + ox;
        const auto iz = static_cast<std::int64_t>(cz) + oz;
        if (ix * ix + iz * iz <= 4096 || noise_.get2(static_cast<double>(ix), static_cast<double>(iz)) >= -0.9F)
          continue;
        const float scale = std::fmod(std::abs(static_cast<float>(ix)) * 3439.0F +
                                      std::abs(static_cast<float>(iz)) * 147.0F, 13.0F) + 9.0F;
        const float dx = static_cast<float>(lx - ox * 2), dz = static_cast<float>(lz - oz * 2);
        const float candidate = std::clamp(100.0F - static_cast<float>(std::sqrt(
            static_cast<double>(dx * dx + dz * dz))) * scale, -100.0F, 80.0F);
        height = std::max(height, candidate);
      }
    }
    return height;
  }
  core::SimplexNoise noise_;
};
} // namespace

std::shared_ptr<const core::interpolation::DensitySampler> make_end_islands(std::int64_t seed) {
  return std::make_shared<EndIslands>(seed);
}
} // namespace facile::world
