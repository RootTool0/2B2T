#include "facile/world/water.hpp"
#include "facile/core/block_box_iter.hpp"
#include <algorithm>
#include <array>

namespace facile::world {
using core::BlockPos;
namespace {
constexpr BlockPos sides[]{{0,0,-1}, {0,0,1}, {-1,0,0}, {1,0,0}};
constexpr BlockPos beside(BlockPos p, BlockPos d) { return p.offset(d.x, 0, d.z); }
constexpr bool open(BlockStateId s) { return s == kAirState || is_water(s); }

int sources(const ChunkMap& chunks, BlockPos p) {
  int count = 0;
  for (auto d : sides) count += water_neighbor(chunks, beside(p,d)) == kWaterState;
  return count;
}

// FlowingFluid.getNewLiquid, for the full cubes and air in the local registry.
BlockStateId new_water(const ChunkMap& chunks, BlockPos p) {
  int highest = 0, count = 0;
  for (auto d : sides) {
    const auto state = water_neighbor(chunks, beside(p,d));
    highest = std::max(highest, water_amount(state));
    count += state == kWaterState;
  }
  const auto floor = water_neighbor(chunks, p.offset(0,-1,0));
  if (count >= 2 && (floor == kWaterState || heightmap_state(floor).blocks_motion_in_heightmap))
    return kWaterState;
  if (is_water(water_neighbor(chunks, p.offset(0,1,0)))) return kFallingWater;
  return highest > 1 ? kFallingWater - (highest - 1) : kAirState;
}

int slope(const ChunkMap& chunks, BlockPos p, BlockPos from, int distance) {
  if (open(water_neighbor(chunks, p.offset(0,-1,0)))) return distance;
  int best = 1000;
  if (distance < 4) for (auto d : sides) {
    const auto q = beside(p,d);
    if (q == from) continue;
    const auto state = water_neighbor(chunks, q);
    if (open(state) && state != kWaterState)
      best = std::min(best, slope(chunks, q, p, distance + 1));
  }
  return best;
}
} // namespace

BlockStateId water_neighbor(const ChunkMap& chunks, BlockPos p) {
  const auto chunk = chunks.get(p.chunk());
  return chunk && p.y >= chunk->min_y() ? chunk->get_block(p) : kStoneState;
}

void WaterTicks::changed(const ChunkMap& chunks, BlockPos p, std::uint64_t tick) {
  const auto schedule = [&](BlockPos q) {
    if (is_water(water_neighbor(chunks, q)) && scheduled_.insert(q).second)
      pending_.push_back({q, tick + 5});
  };
  schedule(p);
  for (auto d : sides) schedule(beside(p,d));
  schedule(p.offset(0,-1,0));
  schedule(p.offset(0,1,0));
}

std::vector<BlockPos> WaterTicks::advance(ChunkMap& chunks, std::uint64_t tick) {
  std::vector<BlockPos> edits;
  const auto write = [&](BlockPos q, BlockStateId state) {
    chunks.get(q.chunk())->set_block(q, state);
    edits.push_back(q);
    changed(chunks, q, tick);
  };
  while (!pending_.empty() && pending_.front().due <= tick) {
    const auto p = pending_.front().pos;
    pending_.pop_front();
    scheduled_.erase(p);
    auto state = water_neighbor(chunks, p);
    if (!is_water(state)) continue;
    if (state != kWaterState) {
      const auto next = new_water(chunks, p);
      if (state != next) write(p, next);
      if (!is_water(next)) continue;
      state = next;
    }
    const auto below = p.offset(0,-1,0);
    const auto floor = water_neighbor(chunks, below);
    if (floor == kAirState || floor == kLavaState) {
      write(below, floor == kLavaState ? kStoneState : new_water(chunks, below));
      if (sources(chunks, p) < 3) continue;
    } else if (is_water(floor) && state != kWaterState) continue;
    if (water_amount(state) <= 1) continue;
    // Compare every candidate before writing: equal shortest routes spread together.
    std::array<std::pair<BlockPos, BlockStateId>, 4> targets;
    int count = 0, best = 1000;
    for (auto d : sides) {
      const auto q = beside(p,d);
      const auto old = water_neighbor(chunks, q);
      if (!open(old) || old == kWaterState) continue;
      const int distance = slope(chunks, q, p, 0);
      if (distance > best) continue;
      if (distance < best) count = 0;
      best = distance;
      if (old == kAirState) targets[count++] = {q, new_water(chunks, q)};
    }
    for (int i = 0; i < count; ++i) write(targets[i].first, targets[i].second);
  }
  return edits;
}

core::Vec3 water_current(const ChunkMap& chunks, BlockPos p) {
  const auto state = water_neighbor(chunks, p);
  if (!is_water(state)) return {};
  core::Vec3 flow{};
  bool wall = false;
  for (auto d : sides) {
    const auto q = beside(p,d);
    const auto neighbor = water_neighbor(chunks, q);
    if (state == kFallingWater && (heightmap_state(neighbor).blocks_motion_in_heightmap ||
        heightmap_state(water_neighbor(chunks, q.offset(0,1,0))).blocks_motion_in_heightmap)) wall = true;
    float h = water_height(neighbor);
    if (neighbor == kAirState) {
      const auto under = water_neighbor(chunks, q.offset(0,-1,0));
      if (!is_water(under)) continue;
      h = water_height(under) - 8.F/9;
    } else if (!is_water(neighbor)) continue;
    const float diff = water_height(state) - h;
    flow.x += d.x * diff;
    flow.z += d.z * diff;
  }
  if (wall) flow = flow.normalize() + core::Vec3{0,-6,0};
  return flow.normalize();
}

WaterContact player_water(const ChunkMap& chunks, core::AABB box, core::Vec3 velocity) {
  const auto bounds = box.deflate({.001, .001, .001});
  const auto low = core::block_pos_containing(bounds.min_position());
  // The flow query needs one horizontal neighbour beyond the interaction box.
  const auto last_x = static_cast<int>(std::ceil(bounds.max_x)) >> 4;
  const auto last_z = static_cast<int>(std::ceil(bounds.max_z)) >> 4;
  for (int x = (low.x - 1) >> 4; x <= last_x; ++x)
    for (int z = (low.z - 1) >> 4; z <= last_z; ++z)
      if (!chunks.get({x,z})) return {};
  WaterContact contact;
  core::Vec3 total{};
  int count = 0;
  // entity_fluid::CurrentAccumulator scales shallow currents by the depth so far.
  for (int x = low.x; x < bounds.max_x; ++x) {
    for (int y = low.y; y < bounds.max_y; ++y) {
      for (int z = low.z; z < bounds.max_z; ++z) {
        const BlockPos p{x,y,z};
        const auto state = water_neighbor(chunks,p);
        if (!is_water(state)) continue;
        const double top = y + (is_water(water_neighbor(chunks,p.offset(0,1,0))) ? 1.0 : water_height(state));
        if (top < bounds.min_y) continue;
        contact.depth = std::max(contact.depth, top - box.min_y);
        total = total + water_current(chunks,p) * (contact.depth < .4 ? contact.depth : 1.0);
        ++count;
      }
    }
  }
  if (count && total.length_squared() >= 1.e-5F) {
    contact.impulse = total * (1.0 / count) * .014;
    constexpr double minimum = .0045000000000000005;
    if (std::abs(velocity.x) < .003 && std::abs(velocity.z) < .003 && contact.impulse.length() < minimum)
      contact.impulse = contact.impulse.normalize() * minimum;
  }
  return contact;
}

float water_corner(const ChunkMap& chunks, BlockPos p, int dx, int dz) {
  const auto height = [&](BlockPos q) {
    const auto state = water_neighbor(chunks, q);
    if (!is_water(state)) return heightmap_state(state).blocks_motion_in_heightmap ? -1.F : 0.F;
    return is_water(water_neighbor(chunks, q.offset(0,1,0))) ? 1.F : water_height(state);
  };
  const float own = height(p), x = height(p.offset(dx,0,0)), z = height(p.offset(0,0,dz));
  if (own >= 1 || x >= 1 || z >= 1) return 1;
  const float corner = x > 0 || z > 0 ? height(p.offset(dx,0,dz)) : -1.F;
  if (corner >= 1) return 1;
  float sum = 0, weights = 0;
  for (float h : {corner, own, x, z}) if (h >= 0) {
    const float weight = h >= .8F ? 10.F : 1.F;
    sum += weight * h;
    weights += weight;
  }
  return sum / weights;
}
} // namespace facile::world
