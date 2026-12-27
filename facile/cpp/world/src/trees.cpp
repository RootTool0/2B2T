#include "trees.hpp"
#include "facile/core/jmath.hpp"
#include "facile/world/chunk_map.hpp"

#include <numbers>
#include <set>
#include <tuple>
#include <stdexcept>

namespace facile::world {
namespace {
using core::BlockPos;
using Random = core::WorldgenRandom<core::XoroshiroRandom>;

bool sapling_survives(BlockStateId soil) {
  return soil == kGrassState || soil == kDirtState;
}

BlockStateId oriented_log(BlockStateId log, int dx, int dz) {
  if (log != kOakLogState || (!dx && !dz)) return log;
  return std::abs(dx) >= std::abs(dz) ? kOakLogXState : kOakLogZState;
}

// PosSet iterates in Java HashMap bucket order. Decorator Lists then sort by Y
// stably, so the order of logs at the same height affects the shuffle.
void order_positions(std::vector<BlockPos>& logs) {
  unsigned buckets = 16;
  while (logs.size() > buckets * 3 / 4) buckets *= 2;
  const auto bucket = [buckets](BlockPos p) {
    const auto hash = (p.y + p.z * 31U) * 31U + p.x;
    return std::pair{p.y, (hash ^ (hash >> 16)) & (buckets - 1)};
  };
  std::stable_sort(logs.begin(), logs.end(), [&](BlockPos a, BlockPos b) { return bucket(a) < bucket(b); });
}

void shuffle_positions(std::vector<BlockPos>& positions, Random& random) {
  for (int i = static_cast<int>(positions.size()); i > 1; --i)
    std::swap(positions[i - 1], positions[random.next_int_bound(i)]);
}

// FancyTrunkPlacer checks the same rounded line it will write later.
template<class Visit>
bool limb(BlockPos start, BlockPos end, Visit visit) {
  const int dx = end.x - start.x, dy = end.y - start.y, dz = end.z - start.z;
  const int steps = std::max({std::abs(dx), std::abs(dy), std::abs(dz)});
  if (!steps) return true;
  const auto delta = [steps](int d, int i) {
    const float step = static_cast<float>(d) / static_cast<float>(steps);
    return static_cast<int>(std::floor(.5F + static_cast<float>(i) * step));
  };
  for (int i = 0; i <= steps; ++i)
    if (!visit(start.offset(delta(dx, i), delta(dy, i), delta(dz, i)))) return false;
  return true;
}

template<class Free, class Log>
std::vector<BlockPos> fancy_trunk(Random& random, BlockPos origin, int tree_height, Free free, Log log) {
  const int height = tree_height + 2;
  const int top = origin.y + static_cast<int>(std::floor(height * .618));
  std::vector<std::pair<BlockPos, int>> branches{{origin.offset(0, height - 5, 0), top}};
  const float half = static_cast<float>(height) * .5F;
  for (int y = height - 5; static_cast<float>(y) >= static_cast<float>(height) * .3F; --y) {
    const float adjacent = half - static_cast<float>(y);
    const float shape = std::sqrt(half * half - adjacent * adjacent) * .5F;
    const double radius = shape * (random.next_float() + .328);
    const double angle = (random.next_float() * 2.F) * std::numbers::pi;
    const int dx = static_cast<int>(std::floor(radius * core::jmath::sin(angle) + .5));
    const int dz = static_cast<int>(std::floor(radius * core::jmath::cos(angle) + .5));
    const auto end = origin.offset(dx, y - 1, dz);
    if (!limb(end, end.offset(0, 5, 0), free)) continue;
    const double branch_y = end.y - std::sqrt(dx * dx + dz * dz) * .381;
    const int base = std::min(top, static_cast<int>(branch_y));
    if (limb({origin.x, base, origin.z}, end, free)) branches.emplace_back(end, base);
  }
  const auto write = [&](BlockPos base, BlockPos end) {
    limb(base, end, [&](BlockPos p) {
      log(p, p.x - base.x, p.z - base.z);
      return true;
    });
  };
  write(origin, {origin.x, top, origin.z});
  std::vector<BlockPos> crowns;
  for (const auto& [end, base] : branches) {
    if (base - origin.y < height * .2) continue;
    write({origin.x, base, origin.z}, end);
    crowns.push_back(end);
  }
  return crowns;
}
} // namespace

void OverworldGenerator::decorate_trees(const ChunkMap& chunks, core::ChunkPos pos) const {
  if (!trees_ || !chunks.get(pos)) return;
  const BlockPos corner{pos.x << 4, noise_min_y_, pos.z << 4};
  Random random{core::XoroshiroRandom(0)};
  const auto seed = random.set_decoration_seed(seed_, corner.x, corner.z);
  random.set_feature_seed(seed, trees_->index, trees_->step);

  // PlacementChain processes every child through the rest of the chain before
  // drawing the next in-square position. Tree generation shares that stream.
  struct Pending { BlockPos p; std::size_t next; };
  std::vector<Pending> pending{{corner, 0}};
  int remaining = 1 << 20;
  while (!pending.empty()) {
    auto [p, next] = pending.back();
    pending.pop_back();
    if (--remaining < 0) throw std::runtime_error("tree placement work limit");
    if (next == trees_->placement.size()) {
      trees_->place(chunks, random, p);
      continue;
    }
    const auto& modifier = trees_->placement[next];
    const auto chunk = chunks.get(p.chunk());
    if (!chunk) continue;
    const auto height = [&](HeightmapType type) {
      const auto* map = chunk->generation_heightmap(type);
      return map ? map->first_available(p.x & 15, p.z & 15) : chunk->min_y();
    };
    int count = 1;
    switch (modifier.kind) {
    case TreePlacement::Count:
      count = modifier.value;
      if (!modifier.counts.empty()) {
        const int roll = random.next_int_bound(modifier.value);
        for (const auto& [end, value] : modifier.counts)
          if (roll < end) { count = value; break; }
      }
      break;
    case TreePlacement::InSquare: {
      const int dx = random.next_int_bound(16);
      p = p.offset(dx, 0, random.next_int_bound(16));
      break;
    }
    case TreePlacement::WaterDepth:
      if (height(HeightmapType::WorldSurfaceWg) - height(HeightmapType::OceanFloorWg) > modifier.value) continue;
      break;
    case TreePlacement::Floor:
    case TreePlacement::Surface:
      p.y = height(modifier.kind == TreePlacement::Floor ? HeightmapType::OceanFloorWg : HeightmapType::WorldSurfaceWg);
      if (p.y <= chunk->min_y()) continue;
      break;
    case TreePlacement::Sapling:
      if (!sapling_survives(chunk->get_block(p.offset(0, -1, 0)))) continue;
      break;
    case TreePlacement::Biome:
      // Every column currently belongs to the one biome that supplied this plan.
      break;
    }
    if (pending.size() + count > static_cast<std::size_t>(remaining))
      throw std::runtime_error("tree placement work limit");
    pending.insert(pending.end(), count, Pending{p, next + 1});
  }
}

void OverworldGenerator::TreePlan::place(const ChunkMap& chunks, Random& random, BlockPos origin) const {
  const auto chunk = chunks.get(origin.chunk());
  if (!chunk) return;
  const TreeFeature* selected = &fallback;
  for (const auto& [chance, choice] : choices) {
    if (random.next_float() < chance) { selected = &choice; break; }
  }
  const auto& tree = *selected;
  const auto ground = origin.offset(0, -1, 0);
  const auto soil = chunk->get_block(ground);
  if (tree.check_sapling && !sapling_survives(soil)) return;
  const auto read = [&](BlockPos p) {
    const auto target = chunks.get(p.chunk());
    return target ? target->get_block(p) : kAirState;
  };
  const auto put = [&](BlockPos p, BlockStateId state) {
    if (const auto target = chunks.get(p.chunk())) target->set_block(p, state);
  };
  struct VineSide { int dx, dz; BlockStateId face; };
  constexpr VineSide sides[] = {{-1, 0, kVineEastState}, {1, 0, kVineWestState},
                                {0, -1, kVineSouthState}, {0, 1, kVineNorthState}};
  const auto trunk_vines = [&](BlockPos p) {
    for (const auto& side : sides) {
      const auto target = p.offset(side.dx, 0, side.dz);
      if (random.next_int_bound(3) > 0 && read(target) == kAirState) put(target, side.face);
    }
  };
  if (tree.fallen) {
    put(origin, tree.trunk);
    if (tree.stump_vine) trunk_vines(origin);
    constexpr std::pair<int, int> directions[] = {{0,-1}, {1,0}, {0,1}, {-1,0}};
    const auto [dx, dz] = directions[random.next_int_bound(4)];
    const int length = tree.min_length + random.next_int_bound(tree.max_length - tree.min_length + 1) - 2;
    const int distance = 2 + random.next_int_bound(2);
    auto start = origin.offset(dx * distance, 1, dz * distance);
    const auto supported = [&](BlockPos p) {
      return heightmap_state(read(p.offset(0, -1, 0))).blocks_motion_in_heightmap_no_leaves;
    };
    for (int i = 0; i < 6 && !(valid_tree_pos(read(start)) && supported(start)); ++i) --start.y;
    int gap = 0;
    for (int i = 0; i < length; ++i) {
      const auto p = start.offset(dx * i, 0, dz * i);
      gap = supported(p) ? 0 : gap + 1;
      if (!valid_tree_pos(read(p)) || gap > 2) return;
    }
    std::vector<BlockPos> fallen_logs;
    for (int i = 0; i < length; ++i) {
      const auto p = start.offset(dx * i, 0, dz * i);
      put(p, oriented_log(tree.trunk, dx, dz));
      fallen_logs.push_back(p);
    }
    order_positions(fallen_logs);
    for (const auto& decorator : tree.log_decorators) {
      auto shuffled = fallen_logs;
      shuffle_positions(shuffled, random);
      for (const auto p : shuffled) {
        const auto d = decorator.directions[random.next_int_bound(static_cast<int>(decorator.directions.size()))];
        const auto target = p.offset(d.x, d.y, d.z);
        if (random.next_float() > decorator.probability || read(target) != kAirState) continue;
        auto state = decorator.constant;
        if (!decorator.entries.empty()) {
          const int roll = random.next_int_bound(decorator.entries.back().first);
          for (const auto& [end, block] : decorator.entries)
            if (roll < end) { state = block; break; }
        }
        put(target, state);
      }
    }
    return;
  }
  const int a = random.next_int_bound(tree.height_rand_a + 1);
  const int b = random.next_int_bound(tree.height_rand_b + 1);
  int height = tree.base_height + a + b;
  if (origin.y < chunk->min_y() + 1 || origin.y + height + 1 > chunk->min_y() + chunk->height()) return;
  const auto free = [&](BlockPos p) { return is_free(read(p)); };
  const auto free_at = [&](int y) {
    const int r = y < tree.limit ? tree.lower : tree.upper;
    for (int dx = -r; dx <= r; ++dx) for (int dz = -r; dz <= r; ++dz) {
      const auto state = read(origin.offset(dx, y, dz));
      if (!is_free(state) || (!tree.ignore_vines && is_vine(state))) return false;
    }
    return true;
  };
  for (int y = 0; y <= height + 1; ++y) {
    if (free_at(y)) continue;
    if (!tree.min_clipped_height || y - 2 < *tree.min_clipped_height) return;
    height = y - 2;
    break;
  }
  auto replacement = tree.soil_fallback;
  for (const auto& rule : tree.soil_rules) {
    const bool matches = std::find(rule.blocks.begin(), rule.blocks.end(), soil) != rule.blocks.end();
    if (matches != rule.negate) { replacement = rule.replacement; break; }
  }
  using Kind = TreeFeature::DecoratorKind;
  const bool track_leaves = std::any_of(tree.decorators.begin(), tree.decorators.end(),
      [](const auto& d) { return d.kind == Kind::LeaveVine; });
  std::vector<BlockPos> placed_logs, placed_leaves;
  std::set<std::tuple<int, int, int>> seen_leaves;
  std::optional<int> lowest_leaf;
  if (replacement) {
    put(ground, *replacement);
    // TrunkPlacer records a below-trunk write in the same set as the logs.
    if (!tree.decorators.empty()) placed_logs.push_back(ground);
  }
  const auto log = [&](BlockPos p, int dx, int dz) {
    if (!valid_tree_pos(read(p))) return;
    put(p, oriented_log(tree.trunk, dx, dz));
    if (!tree.decorators.empty() && std::find(placed_logs.begin(), placed_logs.end(), p) == placed_logs.end())
      placed_logs.push_back(p);
  };
  std::vector<BlockPos> crowns;
  if (tree.fancy_trunk) crowns = fancy_trunk(random, origin, height, free, log);
  else {
    for (int y = 0; y < height; ++y) log(origin.offset(0, y, 0), 0, 0);
    crowns.push_back(origin.offset(0, height, 0));
  }
  for (const auto crown : crowns) {
    const int bottom = tree.offset - tree.foliage_height;
    for (int yo = tree.offset; yo >= bottom; --yo) {
      const int r = tree.fancy_foliage ? tree.radius + (yo != tree.offset && yo != bottom)
                                      : std::max(0, tree.radius - 1 - yo / 2);
      for (int dx = -r; dx <= r; ++dx) for (int dz = -r; dz <= r; ++dz) {
        const int ax = std::abs(dx), az = std::abs(dz);
        if (tree.fancy_foliage) {
          if ((ax + .5) * (ax + .5) + (az + .5) * (az + .5) > r * r) continue;
        } else if (ax == r && az == r && (random.next_int_bound(2) == 0 || yo == 0)) continue;
        const auto p = crown.offset(dx, yo, dz);
        if (valid_tree_pos(read(p))) {
          put(p, tree.leaves);
          // Overlapping crowns can write the same leaf several times. Only its first
          // insertion contributes to the stable order and the decorator draws.
          if (track_leaves && seen_leaves.emplace(p.x, p.y, p.z).second) placed_leaves.push_back(p);
          if (!lowest_leaf || p.y < *lowest_leaf) lowest_leaf = p.y;
        }
      }
    }
  }
  if (tree.decorators.empty()) return;
  order_positions(placed_logs);
  if (track_leaves) order_positions(placed_leaves);
  for (const auto& decorator : tree.decorators) {
    if (decorator.kind == Kind::TrunkVine) {
      for (const auto p : placed_logs) trunk_vines(p);
    } else if (decorator.kind == Kind::LeaveVine) {
      for (const auto p : placed_leaves) {
        for (const auto& side : sides) {
          if (random.next_float() >= decorator.probability) continue;
          auto target = p.offset(side.dx, 0, side.dz);
          for (int depth = 0; depth <= 4 && read(target) == kAirState; ++depth) {
            put(target, side.face);
            target = target.offset(0, -1, 0);
          }
        }
      }
    } else {
      if (placed_logs.empty() || random.next_float() >= decorator.probability) continue;
      const int bottom = placed_logs.front().y + 1;
      const int hive_y = lowest_leaf ? std::max(*lowest_leaf - 1, bottom)
                                    : std::min(bottom + random.next_int_bound(3), placed_logs.back().y);
      std::vector<BlockPos> candidates;
      for (const auto p : placed_logs) if (p.y == hive_y) {
        candidates.push_back(p.offset(1, 0, 0));
        candidates.push_back(p.offset(0, 0, 1));
        candidates.push_back(p.offset(-1, 0, 0));
      }
      shuffle_positions(candidates, random);
      for (const auto p : candidates) {
        if (read(p) != kAirState || read(p.offset(0, 0, 1)) != kAirState) continue;
        put(p, kBeeNestState);
        if (read(p) == kBeeNestState) {
          std::vector<int> ticks(2 + random.next_int_bound(2));
          for (auto& age : ticks) age = random.next_int_bound(599);
          chunks.get(p.chunk())->store_beehive_occupants(p, std::move(ticks));
        }
        break;
      }
    }
  }
}
} // namespace facile::world
