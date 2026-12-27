#pragma once

#include "facile/world/generation.hpp"

namespace facile::world {

struct TreeFeature {
  struct SoilRule {
    std::vector<BlockStateId> blocks;
    bool negate;
    BlockStateId replacement;
  };
  int base_height{}, height_rand_a{}, height_rand_b{};
  int foliage_height{}, radius{}, offset{};
  int limit{}, lower{}, upper{};
  std::optional<int> min_clipped_height;
  BlockStateId trunk{}, leaves{};
  bool check_sapling{}, fancy_trunk{}, fancy_foliage{}, fallen{}, stump_vine{}, ignore_vines{};
  enum class DecoratorKind { TrunkVine, LeaveVine, Beehive };
  struct Decorator {
    DecoratorKind kind;
    float probability{};
  };
  std::vector<Decorator> decorators;
  struct LogDecoration {
    float probability{};
    std::vector<core::BlockPos> directions;
    std::vector<std::pair<int, BlockStateId>> entries;
    BlockStateId constant{};
  };
  std::vector<LogDecoration> log_decorators;
  int min_length{}, max_length{};
  std::vector<SoilRule> soil_rules;
  std::optional<BlockStateId> soil_fallback;
};

struct TreePlacement {
  enum Kind { Count, InSquare, WaterDepth, Surface, Floor, Sapling, Biome } kind;
  int value{};
  std::vector<std::pair<int, int>> counts; // cumulative weight, repetitions
};

struct OverworldGenerator::TreePlan {
  int step{}, index{};
  std::vector<TreePlacement> placement;
  std::vector<std::pair<float, TreeFeature>> choices;
  TreeFeature fallback;
  std::vector<BlockStateId> replaceable, logs;

  [[nodiscard]] bool valid_tree_pos(BlockStateId state) const {
    return state == kAirState || std::find(replaceable.begin(), replaceable.end(), state) != replaceable.end();
  }
  [[nodiscard]] bool is_free(BlockStateId state) const {
    return valid_tree_pos(state) || std::find(logs.begin(), logs.end(), state) != logs.end();
  }
  using Random = core::WorldgenRandom<core::XoroshiroRandom>;
  void place(const ChunkMap& chunks, Random& random, core::BlockPos origin) const;
};

} // namespace facile::world
