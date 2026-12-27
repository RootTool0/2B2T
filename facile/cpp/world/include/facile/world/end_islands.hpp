#pragma once

#include <cstdint>
#include "facile/core/density_interpolation.hpp"

namespace facile::world {
[[nodiscard]] std::shared_ptr<const core::interpolation::DensitySampler> make_end_islands(std::int64_t seed);
}
