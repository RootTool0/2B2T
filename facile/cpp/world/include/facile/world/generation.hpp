#pragma once

#include "facile/core/position.hpp"
#include "facile/core/json.hpp"
#include "facile/core/random.hpp"
#include "facile/core/terrain_vertex.hpp"
#include "facile/core/worldgen.hpp"
#include "facile/core/xoroshiro.hpp"
#include "facile/world/aquifer.hpp"
#include "facile/world/chunk.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace facile::core::interpolation { class DensitySampler; }

namespace facile::world {

using SurfaceVertex = facile::core::TerrainVertex;

struct ChunkMesh {
  std::vector<SurfaceVertex> vertices;
  [[nodiscard]] std::size_t vertex_count() const { return vertices.size(); }
};

class ChunkMap;
void cap_surface(Chunk& chunk);
ChunkMesh mesh_chunk(const ChunkMap& chunks, const Chunk& chunk);

struct ChunkSummary {
  std::int32_t min_height = 0;
  std::int32_t max_height = 0;
  double average_height = 0.0;
  std::uint64_t hash = 0;
};

// Workers share the immutable density graph and use independent sampling buffers.
class OverworldGenerator {
public:
  static constexpr std::int32_t kNoiseMinY = Chunk::kMinSectionY * 16;
  static constexpr std::int32_t kNoiseHeight = Chunk::kSectionCount * 16;
  static constexpr std::int32_t kNoiseMaxY = kNoiseMinY + kNoiseHeight - 1;
  explicit OverworldGenerator(std::int64_t seed, const std::filesystem::path& data = {});
  void decorate_trees(const ChunkMap& chunks, core::ChunkPos pos) const;

  OverworldGenerator(std::int64_t seed, const facile::core::json::Value& density_json,
                     std::int32_t noise_min_y = kNoiseMinY,
                     std::int32_t noise_height = kNoiseHeight,
                     const std::filesystem::path& data = {},
                     const std::filesystem::path& base_data = {});

  [[nodiscard]] static facile::core::json::Value load_density_resource(
      const std::filesystem::path& path);
  [[nodiscard]] static OverworldGenerator from_resource(
      std::int64_t seed, const std::filesystem::path& path,
      const std::filesystem::path& base_data = {});

  // Spawn, collisions and the terrain summary use the solid floor even under water.
  [[nodiscard]] std::int32_t column_height(std::int32_t x, std::int32_t z) const {
    return sample_tops(x, z, 1, HeightmapType::OceanFloorWg).front().height;
  }

  [[nodiscard]] Chunk generate_chunk(facile::core::ChunkPos pos) const {
    Chunk chunk(pos);
    const auto density = sample_density(pos.x * 16, pos.z * 16, 16);
    for (std::int32_t z = 0; z < 16; ++z) {
      for (std::int32_t x = 0; x < 16; ++x) {
        const auto offset = (z * 16 + x) * noise_height_;
        int y = noise_height_;
        while (y > 0) {
          --y;
          if (density[offset + y] > 0.0F && heightmap_state(default_block_).blocks_motion_in_heightmap) {
            const int top = y;
            while (y > 0 && density[offset + y - 1] > 0.0F) --y;
            chunk.fill_solid_run(x, noise_min_y_ + y, z, top - y + 1, default_block_);
          } else {
           const auto state = terrain_state(pos.x * 16 + x, noise_min_y_ + y,
                                            pos.z * 16 + z, density[offset + y]);
            if (state != kAirState) chunk.set_block({x, noise_min_y_ + y, z}, state);
          }
        }
      }
    }
    carve_caves(chunk);
    chunk.prime_generation_heightmaps();
    return chunk;
  }

  // Runs as a post-generation feature, leaving density and fluid probes intact.
  // Chunk-local seeding makes output independent of worker scheduling.
  void decorate_ores(Chunk& chunk) const {
    const auto pos = chunk.pos();
    const auto place_veins = [&](std::uint64_t salt, BlockStateId ore, int count, int size,
                                 int low_y, int high_y, bool trapezoid, float discard_air) {
      core::LegacyRandom random(static_cast<std::int64_t>(feature_seed(pos, salt)));
      low_y = std::max(low_y, noise_min_y_);
      high_y = std::min(high_y, max_y());
      if (low_y > high_y) return;
      for (int attempt = 0; attempt < count; ++attempt) {
        const int x0 = random.next_int_bound(16);
        const int z0 = random.next_int_bound(16);
        int y0 = low_y + random.next_int_bound(high_y - low_y + 1);
        if (trapezoid && high_y > low_y) {
          const int width = high_y - low_y + 1;
          y0 = low_y + (random.next_int_bound(width) + random.next_int_bound(width)) / 2;
        }
        const float angle = random.next_float() * std::numbers::pi_v<float>;
        const float spread = static_cast<float>(size) / 8.F;
        const std::array<std::array<float, 4>, 2> ends{{
            {x0 + std::sin(angle) * spread, static_cast<float>(y0),
             z0 + std::cos(angle) * spread, 0},
            {x0 - std::sin(angle) * spread, static_cast<float>(y0),
             z0 - std::cos(angle) * spread, 0}}};
        std::vector<std::array<float, 4>> spheres;
        spheres.reserve(static_cast<std::size_t>(size));
        for (int step = 0; step < size; ++step) {
          const float t = static_cast<float>(step) / static_cast<float>(size);
          const float x = ends[0][0] + t * (ends[1][0] - ends[0][0]);
          const float y = static_cast<float>(y0 + random.next_int_bound(3) - 2);
          const float z = ends[0][2] + t * (ends[1][2] - ends[0][2]);
          const float ss = random.next_float() * static_cast<float>(size) / 16.F;
          const float radius = ((std::sin(std::numbers::pi_v<float> * t) + 1.F) * ss + 1.F) * .5F;
          spheres.push_back({x, y, z, radius});
        }
        for (const auto& sphere : spheres) {
          const int radius = static_cast<int>(std::ceil(sphere[3]));
          for (int y = std::max(low_y, static_cast<int>(sphere[1]) - radius);
               y <= std::min(high_y, static_cast<int>(sphere[1]) + radius); ++y)
            for (int z = std::max(0, static_cast<int>(sphere[2]) - radius);
                 z <= std::min(15, static_cast<int>(sphere[2]) + radius); ++z)
              for (int x = std::max(0, static_cast<int>(sphere[0]) - radius);
                   x <= std::min(15, static_cast<int>(sphere[0]) + radius); ++x) {
                const float dx = (x + .5F - sphere[0]) / sphere[3];
                const float dy = (y + .5F - sphere[1]) / sphere[3];
                const float dz = (z + .5F - sphere[2]) / sphere[3];
                if (dx * dx + dy * dy + dz * dz > 1.F) continue;
                if (chunk.get_block({x, y, z}) != kStoneState) continue;
                if (discard_air > 0.F && random.next_float() < discard_air) {
                  bool exposed = false;
                  for (const auto d : {core::BlockPos{1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1}})
                    exposed |= chunk.get_block({x + d.x, y + d.y, z + d.z}) == kAirState;
                  if (exposed) continue;
                }
                chunk.set_block({x, y, z}, ore);
              }
        }
      }
    };
    // 26.3 overworld placed features: ore_coal_upper/lower, ore_iron_upper,
    // ore_iron_middle and ore_iron_small; counts and heights mirror their JSON.
    place_veins(0x434F414C55505045ULL, kCoalOreState, 30, 17, 136, max_y(), false, 0.F);
    place_veins(0x434F414C4C4F5745ULL, kCoalOreState, 20, 17, 0, 192, true, .5F);
    place_veins(0x49524F4E55505045ULL, kIronOreState, 90, 9, 80, 384, true, 0.F);
    place_veins(0x49524F4E4D494444ULL, kIronOreState, 10, 9, -24, 56, true, 0.F);
    place_veins(0x49524F4E534D414CULL, kIronOreState, 10, 4, noise_min_y_, 72, false, 0.F);
  }

  // Deterministic cave/carver approximation based on the 26.3 cave count,
  // probability and height envelope. Ellipsoid branches form caves and shafts;
  // shallow branches naturally open sinkholes and surface pits.
  void carve_caves(Chunk& chunk) const {
    const auto pos = chunk.pos();
    core::LegacyRandom random(static_cast<std::int64_t>(feature_seed(pos, 0x434156455F323633ULL)));
    if (random.next_float() >= .15F) return;
    const int starts = random.next_int_bound(15);
    const int floor = noise_min_y_ + 8;
    const int ceiling = std::min(max_y(), 180);
    if (floor > ceiling) return;
    for (int start = 0; start < starts; ++start) {
      float x = static_cast<float>(random.next_int_bound(16));
      float z = static_cast<float>(random.next_int_bound(16));
      const int range = ceiling - floor + 1;
      float y = static_cast<float>(floor + (random.next_int_bound(range) + random.next_int_bound(range) +
                                            random.next_int_bound(range)) / 3);
      const float yaw = random.next_float() * 2.F * std::numbers::pi_v<float>;
      const float pitch = (random.next_float() - .5F) * .18F;
      float dx = std::sin(yaw), dz = std::cos(yaw), dy = pitch;
      const int steps = 18 + random.next_int_bound(34);
      float radius = .8F + random.next_float() * 1.8F;
      for (int step = 0; step < steps; ++step) {
        if (random.next_float() < .12F) {
          dx += (random.next_float() - .5F) * .35F;
          dz += (random.next_float() - .5F) * .35F;
          dy += (random.next_float() - .5F) * .09F;
        }
        x += dx * .8F;
        y += dy * .8F;
        z += dz * .8F;
        radius = std::clamp(radius + (random.next_float() - .5F) * .18F, .65F, 2.8F);
        const float ry = radius * (.55F + random.next_float() * .35F);
        const int min_x = std::max(0, static_cast<int>(std::floor(x - radius)));
        const int max_x = std::min(15, static_cast<int>(std::ceil(x + radius)));
        const int min_z = std::max(0, static_cast<int>(std::floor(z - radius)));
        const int max_z = std::min(15, static_cast<int>(std::ceil(z + radius)));
        const int min_y = std::max(floor, static_cast<int>(std::floor(y - ry)));
        const int max_y = std::min(ceiling, static_cast<int>(std::ceil(y + ry)));
        for (int cy = min_y; cy <= max_y; ++cy)
          for (int cz = min_z; cz <= max_z; ++cz)
            for (int cx = min_x; cx <= max_x; ++cx) {
              const float ax = (cx + .5F - x) / radius;
              const float ay = (cy + .5F - y) / ry;
              const float az = (cz + .5F - z) / radius;
              if (ax * ax + ay * ay + az * az < 1.F &&
                  chunk.get_block({cx, cy, cz}) != kAirState)
                chunk.set_block({cx, cy, cz}, kAirState);
            }
        if (x < -2 || x > 18 || z < -2 || z > 18) break;
      }
    }
  }

  // First mineshaft piece: a seed-selected, region-wide supported main passage.
  // Every chunk derives the same region plan, so adjacent chunks meet cleanly.
  [[nodiscard]] bool decorate_mineshaft(Chunk& chunk) const {
    const auto pos = chunk.pos();
    const auto region_coord = [](int chunk_coord) {
      return chunk_coord >= 0 ? chunk_coord / 4 : (chunk_coord - 3) / 4;
    };
    const int region_x = region_coord(pos.x);
    const int region_z = region_coord(pos.z);
    std::uint64_t structure_seed = static_cast<std::uint64_t>(seed_);
    structure_seed ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(region_x)) * 0x9E3779B185EBCA87ULL;
    structure_seed ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(region_z)) * 0xC2B2AE3D27D4EB4FULL;
    structure_seed ^= structure_seed >> 30;
    structure_seed *= 0xBF58476D1CE4E5B9ULL;
    structure_seed ^= structure_seed >> 27;
    structure_seed *= 0x94D049BB133111EBULL;
    structure_seed ^= structure_seed >> 31;
    core::LegacyRandom random(static_cast<std::int64_t>(structure_seed));
    if (random.next_int_bound(16) != 0) return false;

    const int low_y = std::max(noise_min_y_ + 4, -40);
    const int high_y = std::min(max_y() - 5, 32);
    if (low_y > high_y) return false;
    const int floor_y = low_y + random.next_int_bound(high_y - low_y + 1);
    const int region_start_x = region_x * 64;
    const int center_z = region_z * 64 + 32;
    const int start_x = pos.x * 16;
    const int start_z = pos.z * 16;
    for (int z = 0; z < 16; ++z) {
      const int world_z = start_z + z;
      const int dz = world_z - center_z;
      if (dz < -2 || dz > 2) continue;
      for (int x = 0; x < 16; ++x) {
        const int world_x = start_x + x;
        if (world_x < region_start_x || world_x >= region_start_x + 64) continue;
        if (std::abs(dz) <= 1) {
          chunk.set_block({x, floor_y - 1, z}, kOakPlanksState);
          for (int dy = 0; dy < 3; ++dy)
            chunk.set_block({x, floor_y + dy, z}, kAirState);
        }
        if ((world_x - region_start_x) % 5 == 0 && std::abs(dz) == 2) {
          for (int dy = -1; dy <= 3; ++dy)
            chunk.set_block({x, floor_y + dy, z}, kOakLogState);
        }
        if ((world_x - region_start_x) % 5 == 0 && dz == 2)
          for (int beam = -1; beam <= 1; ++beam)
            chunk.set_block({x, floor_y + 3, z + beam}, kOakLogState);
      }
    }
    // A small chamber straddles chunk borders and opens directly onto the
    // main passage, whose centerline crosses the chamber at floor_y.
    const int room_center_x = region_start_x + 32;
    for (int z = 0; z < 16; ++z) {
      const int world_z = start_z + z;
      const int dz = world_z - center_z;
      if (std::abs(dz) > 4) continue;
      for (int x = 0; x < 16; ++x) {
        const int world_x = start_x + x;
        const int dx = world_x - room_center_x;
        if (std::abs(dx) > 4) continue;
        chunk.set_block({x, floor_y - 1, z}, kOakPlanksState);
        for (int dy = 0; dy < 4; ++dy)
          chunk.set_block({x, floor_y + dy, z}, kAirState);
        if (std::abs(dx) == 4 || std::abs(dz) == 4)
          chunk.set_block({x, floor_y + 4, z}, kOakLogState);
        if (std::abs(dx) == 4 && std::abs(dz) == 4)
          for (int dy = 0; dy < 4; ++dy)
            chunk.set_block({x, floor_y + dy, z}, kOakLogState);
      }
    }
    return true;
  }

  [[nodiscard]] ChunkSummary summarize(facile::core::ChunkPos pos) const {
    ChunkSummary summary;
    summary.min_height = max_y() + 1;
    summary.max_height = noise_min_y_ - 1;
    std::uint64_t height_hash = 14695981039346656037ULL;
    double total = 0.0;
    const auto tops = sample_tops(pos.x * 16, pos.z * 16, 16, HeightmapType::OceanFloorWg);
    for (std::int32_t z = 0; z < 16; ++z) {
      for (std::int32_t x = 0; x < 16; ++x) {
        const std::int32_t height = tops[z * 16 + x].height;
        summary.min_height = std::min(summary.min_height, height);
        summary.max_height = std::max(summary.max_height, height);
        total += static_cast<double>(height);
        height_hash ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(height));
        height_hash *= 1099511628211ULL;
      }
    }
    summary.average_height = total / 256.0;
    summary.hash = height_hash;
    return summary;
  }

  [[nodiscard]] ChunkMesh build_surface_mesh(core::ChunkPos pos, bool grass_cap = true) const;

  [[nodiscard]] static std::array<float, 3> block_color(BlockStateId state) {
    if (is_water(state)) return {0.12F, 0.35F, 0.72F};
    switch (state) {
    case kGrassState:
      return {0.24F, 0.58F, 0.22F};
    case kDirtState:
      return {0.45F, 0.30F, 0.18F};
    case kEndStoneState:
      return {0.78F, 0.73F, 0.51F};
    case kSandState:
      return {0.83F, 0.76F, 0.52F};
    case kGravelState:
      return {0.48F, 0.46F, 0.43F};
    case kGraniteState:
      return {0.59F, 0.34F, 0.30F};
    case kAndesiteState:
      return {0.49F, 0.50F, 0.48F};
    case kDioriteState:
      return {0.70F, 0.69F, 0.66F};
    case kOakLogState:
    case kOakLogXState:
    case kOakLogZState:
      return {0.42F, 0.29F, 0.16F};
    case kOakLeavesState:
      return {0.22F, 0.48F, 0.16F};
    case kLavaState:
      return {1.0F, 0.35F, 0.04F};
    case kOakPlanksState:
      return {0.62F, 0.47F, 0.28F};
    case kCraftingTableState:
      return {0.55F, 0.38F, 0.22F};
    case kCoalOreState:
      return {0.20F, 0.21F, 0.22F};
    case kIronOreState:
      return {0.58F, 0.39F, 0.29F};
    default:
      return {0.42F, 0.44F, 0.48F};
    }
  }

private:
  [[nodiscard]] std::uint64_t feature_seed(core::ChunkPos pos, std::uint64_t salt) const {
    core::LegacyRandom random(seed_);
    std::uint64_t value = static_cast<std::uint64_t>(random.next_long());
    value ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(pos.x)) * 0x9E3779B185EBCA87ULL;
    value ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(pos.z)) * 0xC2B2AE3D27D4EB4FULL;
    value ^= salt;
    value ^= value >> 30;
    value *= 0xBF58476D1CE4E5B9ULL;
    value ^= value >> 27;
    value *= 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
  }

  // GlobalFluidPicker + DisabledAquifer. A bare density graph has no fluid settings.
  [[nodiscard]] BlockStateId terrain_state(int x, int y, int z, float density) const {
    BlockStateId substance = default_block_;
    const DisabledAquifer aquifer(GlobalFluidPicker(sea_level_, default_fluid_));
    return aquifer.compute_substance({x, y, z}, density, substance) ? substance : default_block_;
  }
  struct ColumnTop { int height; BlockStateId state; };
  [[nodiscard]] std::vector<float> sample_density(int x, int z, int width) const;
  [[nodiscard]] std::vector<ColumnTop> sample_tops(int x, int z, int width, HeightmapType kind) const;
  [[nodiscard]] std::int32_t max_y() const { return noise_min_y_ + noise_height_ - 1; }

public:
  using Point = std::array<float, 3>;
  static void append_quad(ChunkMesh& mesh, const Point& a, const Point& b, const Point& c,
                          const Point& d, BlockStateId state) {
    const auto color = block_color(state);
    auto material = core::TerrainMaterial::Ground;
    if (is_water(state)) material = core::TerrainMaterial::Water;
    if (state == kLavaState) material = core::TerrainMaterial::Lava;
    if (state == kDirtState) material = core::TerrainMaterial::Dirt;
    if (state == kStoneState || state == kEndStoneState) material = core::TerrainMaterial::Stone;
    if (state == kCobblestoneState) material = core::TerrainMaterial::Cobblestone;
    if (state == kSandState) material = core::TerrainMaterial::Sand;
    if (state == kGravelState) material = core::TerrainMaterial::Gravel;
    if (state == kGraniteState) material = core::TerrainMaterial::Granite;
    if (state == kAndesiteState) material = core::TerrainMaterial::Andesite;
    if (state == kDioriteState) material = core::TerrainMaterial::Diorite;
    if (state == kOakLogState) material = core::TerrainMaterial::Wood;
    if (state == kOakLogXState) material = core::TerrainMaterial::WoodX;
    if (state == kOakLogZState) material = core::TerrainMaterial::WoodZ;
    if (state == kOakLeavesState) material = core::TerrainMaterial::Leaves;
    if (is_vine(state)) material = core::TerrainMaterial::Vine;
    if (state == kRedMushroomState) material = core::TerrainMaterial::RedMushroom;
    if (state == kBrownMushroomState) material = core::TerrainMaterial::BrownMushroom;
    if (state == kOakPlanksState) material = core::TerrainMaterial::Planks;
    if (state == kCraftingTableState) material = core::TerrainMaterial::CraftingTable;
    if (state == kCoalOreState) material = core::TerrainMaterial::CoalOre;
    if (state == kIronOreState) material = core::TerrainMaterial::IronOre;
    if (state == kBeeNestState) {
      if (a[1] == c[1]) material = b[0] > a[0] ? core::TerrainMaterial::NestTop : core::TerrainMaterial::NestBottom;
      else material = c[0] > a[0] ? core::TerrainMaterial::NestFront : core::TerrainMaterial::NestSide;
    }
    const std::array<Point, 6> triangles{{a, b, c, a, c, d}};
    for (const Point& p : triangles) {
      mesh.vertices.push_back(SurfaceVertex{p[0], p[1], p[2], color[0], color[1], color[2], material});
    }
  }

private:
  struct TreePlan;
  void load_trees(const std::filesystem::path& data, const std::filesystem::path& base);
  std::shared_ptr<const TreePlan> trees_;
  std::shared_ptr<const core::interpolation::DensitySampler> density_;
  std::int64_t seed_ = 0;
  std::int32_t noise_min_y_;
  std::int32_t noise_height_;
  std::int32_t sea_level_ = kNoiseMinY;
  BlockStateId default_block_ = kStoneState;
  BlockStateId default_fluid_ = kWaterState;
};

} // namespace facile::world
