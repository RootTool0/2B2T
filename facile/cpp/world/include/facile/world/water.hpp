#pragma once

#include "facile/core/vec3.hpp"
#include "facile/world/chunk_map.hpp"
#include <deque>
#include <unordered_set>

namespace facile::world {

// Only loaded cells may accept a flow. Missing neighbours act as walls.
BlockStateId water_neighbor(const ChunkMap& chunks, core::BlockPos p);
core::Vec3 water_current(const ChunkMap& chunks, core::BlockPos p);
float water_corner(const ChunkMap& chunks, core::BlockPos p, int dx, int dz);

struct WaterContact {
  double depth = 0;
  core::Vec3 impulse{};
};
WaterContact player_water(const ChunkMap& chunks, core::AABB box, core::Vec3 velocity);

class WaterTicks {
public:
  void changed(const ChunkMap& chunks, core::BlockPos p, std::uint64_t tick);
  std::vector<core::BlockPos> advance(ChunkMap& chunks, std::uint64_t tick);

private:
  struct Entry { core::BlockPos pos; std::uint64_t due; };
  std::deque<Entry> pending_;
  std::unordered_set<core::BlockPos> scheduled_;
};

} // namespace facile::world
