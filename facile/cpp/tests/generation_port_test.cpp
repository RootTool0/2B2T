#include "facile/world/generation.hpp"
#include "facile/world/block_ids.hpp"
#include "facile/world/chunk_map.hpp"
#include "facile/world/end_islands.hpp"
#include "facile/world/generation_write_zone.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>

namespace {

bool same_chunk(const facile::world::Chunk& a, const facile::world::Chunk& b) {
  for (int z = 0; z < 16; ++z) {
    for (int x = 0; x < 16; ++x) {
      for (int y = facile::world::OverworldGenerator::kNoiseMinY;
           y <= facile::world::OverworldGenerator::kNoiseMaxY; ++y) {
        if (a.get_block(facile::core::BlockPos{x, y, z}) !=
            b.get_block(facile::core::BlockPos{x, y, z})) {
          return false;
        }
      }
    }
  }
  return true;
}

} // namespace

int main() try {
  {
    using facile::world::GenerationWriteZone;
    using facile::world::UpgradeWriteHeight;
    const GenerationWriteZone zone({-2, 3}, 1);
    if (!zone.contains_chunk({-3, 4}) || zone.contains_chunk({-4, 3}) ||
        !zone.contains_block({-32, 90, 48}) || zone.contains_block({-49, 90, 48}) ||
        GenerationWriteZone({0, 0}, -1).contains_chunk({0, 0})) {
      std::cerr << "generation write zone bounds\n";
      return 52;
    }
    const auto below_zero = UpgradeWriteHeight::below_zero();
    const UpgradeWriteHeight wrapped(std::numeric_limits<std::int32_t>::max(), 2);
    if (!below_zero.contains(-64) || !below_zero.contains(-1) || below_zero.contains(0) ||
        wrapped.min_y() != std::numeric_limits<std::int32_t>::max() ||
        wrapped.max_y() != std::numeric_limits<std::int32_t>::min() ||
        wrapped.contains(std::numeric_limits<std::int32_t>::max())) {
      std::cerr << "upgrade write height bounds and wrapping\n";
      return 53;
    }
  }
  {
    if (facile::world::aquifer_similarity(0, 25) != 0.0 ||
        facile::world::aquifer_similarity(4, 0) != 1.16 ||
        facile::world::aquifer_similarity(100, 100) != 1.0) {
      std::cerr << "noise-based aquifer cell similarity\n";
      return 48;
    }
    const facile::world::GlobalFluidPicker picker(63, facile::world::kWaterState);
    const facile::world::DisabledAquifer aquifer(picker);
    facile::world::BlockStateId state = facile::world::kAirState;
    if (picker.compute(-55) != facile::world::FluidStatus{-54, facile::world::kLavaState} ||
        picker.compute({8192, -55, -4096}) != facile::world::FluidStatus{-54, facile::world::kLavaState} ||
        picker.compute(-54) != facile::world::FluidStatus{63, facile::world::kWaterState} ||
        !aquifer.compute_substance(-54, 0.0, state) || state != facile::world::kWaterState ||
        !aquifer.compute_substance({8192, -54, -4096}, 0.0, state) || state != facile::world::kWaterState ||
        aquifer.compute_substance(-54, 0.001, state) ||
        aquifer.should_schedule_fluid_update()) {
      std::cerr << "global fluid picker and disabled aquifer contract\n";
      return 45;
    }
    const facile::world::GlobalFluidPicker low_sea(-60, facile::world::kWaterState);
    if (low_sea.compute(-61) != facile::world::FluidStatus{-54, facile::world::kLavaState} ||
        low_sea.compute(-54) != facile::world::FluidStatus{-60, facile::world::kWaterState} ||
        low_sea.compute(-54).at(-54, facile::world::kAirState) != facile::world::kAirState) {
      std::cerr << "global fluid picker low sea level\n";
      return 46;
    }
    struct CoordinatePicker {
      constexpr facile::world::FluidStatus compute(std::array<std::int32_t, 3> position) const {
        return {position[0] + position[2], position[1] < 0 ? facile::world::kLavaState
                                                            : facile::world::kWaterState};
      }
    };
    const facile::world::DisabledAquifer coordinate_aquifer(CoordinatePicker{});
    if (!coordinate_aquifer.compute_substance({12, -2, 5}, 0.0, state) ||
        state != facile::world::kLavaState ||
        !coordinate_aquifer.compute_substance({12, 9, 5}, 0.0, state) ||
        state != facile::world::kWaterState ||
        coordinate_aquifer.compute_substance({12, 9, 5}, 0.1, state)) {
      std::cerr << "coordinate-based fluid picker contract\n";
      return 47;
    }
  }
  using namespace facile;

  const auto empty_density = core::json::parse("0");
  const world::OverworldGenerator empty_world(1234, empty_density);
  if (empty_world.column_height(0, 0) != world::OverworldGenerator::kNoiseMinY - 1 ||
      empty_world.generate_chunk(core::ChunkPos{0, 0}).get_block(
          core::BlockPos{0, world::OverworldGenerator::kNoiseMinY, 0}) != world::kAirState ||
      empty_world.build_surface_mesh(core::ChunkPos{0, 0}).vertex_count() != 0) {
    std::cerr << "empty density column\n";
    return 13;
  }

  {
    const auto solid_density = core::json::parse("1");
    const world::OverworldGenerator coal_a(9182, solid_density, 0, 128);
    const world::OverworldGenerator coal_b(9182, solid_density, 0, 128);
    auto first = coal_a.generate_chunk({-3, 7});
    auto repeated = coal_b.generate_chunk({-3, 7});
    coal_a.decorate_ores(first);
    coal_b.decorate_ores(repeated);
    int coal = 0, iron = 0, high_iron = 0, stone = 0;
    for (int y = 0; y < 128; ++y) for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      const auto state = first.get_block({x, y, z});
      coal += state == world::kCoalOreState;
      iron += state == world::kIronOreState;
      high_iron += state == world::kIronOreState && y > 64;
      stone += state == world::kStoneState;
      if (state != repeated.get_block({x, y, z})) {
        std::cerr << "coal ore placement changed for the same seed and chunk\n";
        return 54;
      }
    }
    if (coal < 20 || coal > 1600 || iron < 10 || iron > 2400 || high_iron == 0 || stone == 0 ||
        world::block_path(world::kCoalOreState) != "coal_ore" ||
        world::block_path(world::kIronOreState) != "iron_ore") {
      std::cerr << "ore veins missing or outside vanilla configured bands: coal=" << coal
                << " iron=" << iron << " high_iron=" << high_iron << " stone=" << stone << "\n";
      return 55;
    }
  }

  {
    const world::OverworldGenerator caves(0x5EED, core::json::parse("1"), 0, 128);
    int carved = 0;
    for (int z = -8; z <= 8 && carved == 0; ++z)
      for (int x = -8; x <= 8 && carved == 0; ++x) {
        const auto a = caves.generate_chunk({x, z});
        for (int y = 0; y < 128 && carved == 0; ++y)
          for (int cz = 0; cz < 16 && carved == 0; ++cz)
            for (int cx = 0; cx < 16; ++cx)
              if (a.get_block({cx, y, cz}) == world::kAirState) { ++carved; break; }
        const auto b = caves.generate_chunk({x, z});
        if (!same_chunk(a, b)) {
          std::cerr << "cave carver changed for the same seed and chunk\n";
          return 63;
        }
      }
    if (carved == 0) {
      std::cerr << "cave carver did not create openings\n";
      return 64;
    }
  }

  {
    const world::OverworldGenerator mineshafts(71239, core::json::parse("0"), -64, 384);
    std::optional<core::ChunkPos> selected;
    for (int rz = -16; rz <= 16 && !selected; ++rz) {
      for (int rx = -16; rx <= 16 && !selected; ++rx) {
        const core::ChunkPos pos{rx * 4, rz * 4 + 2};
        world::Chunk probe(pos);
        if (mineshafts.decorate_mineshaft(probe)) selected = pos;
      }
    }
    if (!selected) {
      std::cerr << "no mineshaft region found in deterministic search\n";
      return 56;
    }
    world::Chunk first(*selected), repeated(*selected);
    for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      first.fill_solid_run(x, -64, z, 105, world::kStoneState);
      repeated.fill_solid_run(x, -64, z, 105, world::kStoneState);
    }
    if (!mineshafts.decorate_mineshaft(first) || !mineshafts.decorate_mineshaft(repeated)) {
      std::cerr << "selected mineshaft region was not stable\n";
      return 57;
    }
    int passage = 0, floor = 0, supports = 0;
    for (int y = -64; y <= 40; ++y) for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      const auto state = first.get_block({x, y, z});
      passage += state == world::kAirState;
      floor += state == world::kOakPlanksState;
      supports += state == world::kOakLogState;
      if (state != repeated.get_block({x, y, z})) {
        std::cerr << "mineshaft piece changed for the same seed and region\n";
        return 58;
      }
    }
    if (passage < 90 || floor < 20 || supports < 20) {
      std::cerr << "mineshaft passage incomplete: air=" << passage << " floor=" << floor
                << " supports=" << supports << "\n";
      return 59;
    }

    const int room_chunk_x = selected->x + 2;
    const int room_chunk_z = selected->z;
    world::Chunk room_a({room_chunk_x, room_chunk_z});
    world::Chunk room_b({room_chunk_x, room_chunk_z});
    for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      room_a.fill_solid_run(x, -64, z, 105, world::kStoneState);
      room_b.fill_solid_run(x, -64, z, 105, world::kStoneState);
    }
    if (!mineshafts.decorate_mineshaft(room_a) || !mineshafts.decorate_mineshaft(room_b)) {
      std::cerr << "mineshaft room did not decorate its intersecting chunk\n";
      return 60;
    }
    int room_floor = 0, room_air = 0;
    for (int y = -64; y <= 40; ++y) for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      const auto state = room_a.get_block({x, y, z});
      room_floor += state == world::kOakPlanksState;
      room_air += state == world::kAirState;
      if (state != room_b.get_block({x, y, z})) {
        std::cerr << "mineshaft room changed for the same seed and region\n";
        return 61;
      }
    }
    if (room_floor < 40 || room_air < 100) {
      std::cerr << "mineshaft room incomplete: floor=" << room_floor << " air=" << room_air << "\n";
      return 62;
    }
  }

  // End outer-island density is seed-specific, but the protected central
  // island exclusion leaves the origin column below zero for every Y.
  auto end_settings = core::json::parse(R"({"noise":{"min_y":-64,"height":128},
    "noise_router":{"final_density":{"type":"minecraft:end_outer_islands"}},
    "aquifers":null,"sea_level":63,"default_fluid":{"id":"minecraft:water"}})");
  for (const auto seed : {std::int64_t{0}, std::int64_t{1234}, std::int64_t{-1}}) {
    const world::OverworldGenerator end(seed, end_settings);
    const auto chunk = end.generate_chunk({0, 0});
    if (chunk.get_block({0, 0, 0}) != world::kWaterState ||
        chunk.get_block({0, 63, 0}) != world::kAirState ||
        chunk.get_block({8, 20, 8}) != world::kWaterState) {
      std::cerr << "End outer-island central exclusion seed=" << seed << "\n";
      return 35;
    }
  }

  // Density signs captured from Horizon EndIslandSampler (LegacyRandom).
  struct EndProbe { int x, z; bool solid[3]; };
  constexpr EndProbe end_probes[] = {
      {1024, 0, {false, false, false}},
      {1920, 2240, {false, true, false}},
      {-2049, 3071, {true, false, false}},
      {10000, -12000, {false, false, false}},
      {8192, 4096, {false, false, false}},
  };
  constexpr std::int64_t end_seeds[] = {0, 12345, -1};
  for (std::size_t si = 0; si < std::size(end_seeds); ++si) {
    const world::OverworldGenerator end(end_seeds[si], end_settings);
    for (const auto& probe : end_probes) {
      const auto chunk_x = probe.x >= 0 ? probe.x / 16 : (probe.x - 15) / 16;
      const auto chunk_z = probe.z >= 0 ? probe.z / 16 : (probe.z - 15) / 16;
      const auto chunk = end.generate_chunk({chunk_x, chunk_z});
      const core::BlockPos pos{probe.x, 0, probe.z};
      const auto expected = probe.solid[si] ? world::kStoneState : world::kWaterState;
      if (chunk.get_block(pos) != expected) {
        std::cerr << "End island density sign differs from Horizon seed=" << end_seeds[si]
                  << " x=" << probe.x << " z=" << probe.z << "\n";
        return 36;
      }
    }
  }

  // Bit-exact density fixtures emitted by Horizon's EndIslandSampler.
  constexpr std::uint32_t end_density_bits[3][5] = {
      {0xbf548134u, 0xbe3b0568u, 0x3e024474u, 0xbe9fc1ecu, 0xbee1ba28u},
      {0xbf580000u, 0x3e00d7b8u, 0xbf580000u, 0xbe94f9d0u, 0xbdf54ce0u},
      {0xbf580000u, 0xbf43792cu, 0xbf580000u, 0xbec25688u, 0xbf1dc298u},
  };
  constexpr std::int64_t density_seeds[] = {0, 12345, -1};
  constexpr int density_xz[][2] = {{1024, 0}, {1920, 2240}, {-2049, 3071},
                                    {10000, -12000}, {8192, 4096}};
  for (std::size_t si = 0; si < std::size(density_seeds); ++si) {
    auto sampler = world::make_end_islands(density_seeds[si]);
    core::interpolation::SamplerContext context;
    for (std::size_t i = 0; i < std::size(density_xz); ++i) {
      const auto value = sampler->sample_value(context, {density_xz[i][0], -64, density_xz[i][1]});
      if (!value || std::bit_cast<std::uint32_t>(*value) != end_density_bits[si][i]) {
        std::cerr << "End island density bits differ from Horizon seed=" << density_seeds[si]
                  << " probe=" << i << "\n";
        return 37;
      }
    }
  }

  // Bulk density values captured from Rust for a negative-coordinate volume.
  constexpr std::uint32_t end_volume_bits[3][25] = {
      {0x3e024474u,0x3cb9e420u,0x3cb9e420u,0xbdd00000u,0xbdd00000u,
       0xbc751a00u,0xbdd00000u,0xbdd00000u,0xbe5659fcu,0xbe5659fcu,
       0xbc751a00u,0xbdd00000u,0xbdd00000u,0xbe5659fcu,0xbe5659fcu,
       0xbe28b52cu,0xbe739990u,0xbe739990u,0xbea9dcc8u,0xbea9dcc8u,
       0xbe28b52cu,0xbe739990u,0xbe739990u,0xbea9dcc8u,0xbea9dcc8u},
      {0xbf580000u,0xbf56726eu,0xbf56726eu,0xbf4569c6u,0xbf4569c6u,
       0xbf580000u,0xbf51203eu,0xbf51203eu,0xbf3fd9deu,0xbf3fd9deu,
       0xbf580000u,0xbf51203eu,0xbf51203eu,0xbf3fd9deu,0xbf3fd9deu,
       0xbf580000u,0xbf4c910cu,0xbf4c910cu,0xbf3b145au,0xbf3b145au,
       0xbf580000u,0xbf4c910cu,0xbf4c910cu,0xbf3b145au,0xbf3b145au},
      {0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,
       0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,
       0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,
       0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,
       0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u,0xbf580000u},
  };
  const auto volume_result = core::interpolation::DensityVolume::make(
      {5,1,5}, {-2049,-64,3071}, {4,1,4});
  if (!volume_result) return 38;
  for (std::size_t si = 0; si < std::size(density_seeds); ++si) {
    auto sampler = world::make_end_islands(density_seeds[si]);
    core::interpolation::SamplerContext context;
    std::array<float,25> values{};
    if (!sampler->sample_volume(context, values, *volume_result)) return 39;
    for (std::size_t i = 0; i < values.size(); ++i) {
      if (std::bit_cast<std::uint32_t>(values[i]) != end_volume_bits[si][i]) {
        std::cerr << "End island bulk density differs from Rust seed=" << density_seeds[si]
                  << " index=" << i << "\n";
        return 40;
      }
    }
    for (std::size_t z = 0; z < 5; ++z) {
      for (std::size_t x = 0; x < 5; ++x) {
        const auto point = std::array<std::int32_t,3>{-2049 + static_cast<int>(x) * 4,
                                                       -64,
                                                       3071 + static_cast<int>(z) * 4};
        const auto scalar = sampler->sample_value(context, point);
        const auto index = z * 5 + x;
        if (!scalar || std::bit_cast<std::uint32_t>(*scalar) !=
                           std::bit_cast<std::uint32_t>(values[index])) {
          std::cerr << "End island scalar/bulk mismatch seed=" << density_seeds[si]
                    << " index=" << index << "\n";
          return 41;
        }
      }
    }
  }

  auto end_terrain_settings = core::json::parse(R"({
    "noise":{"min_y":0,"height":128},
    "noise_router":{"final_density":{"type":"minecraft:end_outer_islands"}},
    "aquifers":null,"sea_level":0,
    "default_block":{"id":"minecraft:end_stone"},
    "default_fluid":{"id":"minecraft:air"},
    "legacy_random_source":true})");
  const world::OverworldGenerator end_terrain(1234, end_terrain_settings);
  const auto central_end = end_terrain.generate_chunk({0, 0});
  for (int y = 0; y < 128; ++y) {
    if (central_end.get_block({0, y, 0}) != world::kAirState) {
      std::cerr << "End center exclusion or default block material at y=" << y << "\n";
      return 42;
    }
  }


  const auto end_settings_path = std::filesystem::path(
      "cpp/tests/fixtures/worldgen_end/data/minecraft/worldgen/noise_settings/end.json");
  const auto full_end = world::OverworldGenerator::from_resource(1234, end_settings_path);
  const auto full_end_chunk = full_end.generate_chunk({0, 0});
  if (full_end_chunk.get_block({0, 40, 0}) != world::kEndStoneState ||
      full_end_chunk.get_block({0, 127, 0}) != world::kAirState ||
      full_end.column_height(0, 0) < 60) {
    std::cerr << "full Horizon End density graph central island\n";
    return 43;
  }

  const world::OverworldGenerator gen(1234);
  {
    const world::OverworldGenerator trees(1234, std::filesystem::path("cpp/tests/fixtures/worldgen_tree/data"));
    world::ChunkMap chunks;
    const auto center = chunks.get_or_create({0, 0});
    const auto south = chunks.get_or_create({0, 1});
    // Step 9, feature 0, seed 1234: in-square (9,15), height draws (2,0).
    center->set_block({9, 63, 15}, world::kStoneState);
    center->prime_generation_heightmaps();
    south->prime_generation_heightmaps();
    trees.decorate_trees(chunks, {0, 0});
    if (center->get_block({9, 64, 15}) != world::kAirState) {
      std::cerr << "sapling survival filter on stone\n";
      return 50;
    }
    center->set_block({9, 63, 15}, world::kGrassState);
    south->set_block({9, 67, 17}, world::kStoneState);
    trees.decorate_trees(chunks, {0, 0});
    if (center->get_block({9, 63, 15}) != world::kGrassState ||
        center->get_block({9, 64, 15}) != world::kAirState) {
      std::cerr << "tree clearance must include the neighboring chunk before changing soil\n";
      return 54;
    }
    south->set_block({9, 67, 17}, world::kAirState);
    south->set_block({9, 73, 16}, world::kWaterFlowStart);
    south->set_block({8, 72, 16}, world::kSandState);
    center->set_block({8, 73, 15}, world::kOakLogState);
    center->set_block({10, 73, 15}, world::kGraniteState);
    center->set_block({9, 74, 14}, world::kWaterState);
    trees.decorate_trees(chunks, {0, 0});
    for (int y = 64; y <= 72; ++y)
      if (center->get_block({9, y, 15}) != world::kOakLogState) return 51;
    if (center->get_block({9, 63, 15}) != world::kGravelState ||
        center->get_block({9, 73, 15}) != world::kOakLeavesState ||
        center->get_block({9, 74, 15}) != world::kOakLeavesState ||
        center->get_block({9, 75, 15}) != world::kAirState ||
        center->get_block({9, 73, 0}) != world::kAirState ||
        south->get_block({10, 72, 16}) != world::kAirState) {
      std::cerr << "configured tree height, foliage offset and corner draws across chunk edge\n";
      return 51;
    }
    // This pack adds sand to replaceable_by_trees and granite to logs.
    if (south->get_block({9, 73, 16}) != world::kOakLeavesState ||
        south->get_block({8, 72, 16}) != world::kOakLeavesState ||
        center->get_block({9, 74, 14}) != world::kOakLeavesState ||
        center->get_block({8, 73, 15}) != world::kOakLogState ||
        center->get_block({10, 73, 15}) != world::kGraniteState) {
      std::cerr << "tree clearance admits logs but foliage replaces only tagged blocks and air\n";
      return 56;
    }
    world::ChunkMap tagged;
    const auto dirt = tagged.get_or_create({0, 0});
    dirt->set_block({9, 63, 15}, world::kDirtState);
    dirt->prime_generation_heightmaps();
    trees.decorate_trees(tagged, {0, 0});
    if (dirt->get_block({9, 63, 15}) != world::kDirtState ||
        dirt->get_block({9, 64, 15}) != world::kOakLogState) {
      std::cerr << "below-trunk rule with nested tag must preserve protected soil\n";
      return 55;
    }
  }
  {
    const auto decorate = [](int seed, bool wet = false) {
      const world::OverworldGenerator trees(seed, core::json::parse("1"), -64, 384,
          "cpp/tests/fixtures/worldgen_plains/data", "cpp/tests/fixtures/worldgen_tree/data");
      world::ChunkMap chunks;
      const auto chunk = chunks.get_or_create({0, 0});
      for (int x = 0; x < 16; ++x) for (int z = 0; z < 16; ++z)
        chunk->set_block({x, 63, z}, world::kGrassState);
      if (wet) chunk->set_block({6, 64, 11}, world::kWaterState);
      chunk->prime_generation_heightmaps();
      trees.decorate_trees(chunks, {0, 0});
      return chunk;
    };
    // Independent WorldgenRandom rolls with step 9, feature 3: 10, 19, 19, 19 out of 20.
    const auto empty = decorate(11);
    const auto wet = decorate(35, true);
    if (empty->highest_section_y() >= 64 || wet->get_block({6, 64, 11}) != world::kWaterState ||
        wet->get_block({6, 63, 11}) != world::kGrassState) {
      std::cerr << "weighted zero and water depth must skip tree placement\n";
      return 57;
    }
    const auto straight = decorate(35);
    const auto fancy = decorate(32);
    const auto fallen = decorate(10958);
    if (straight->get_block({6, 71, 11}) != world::kOakLogState ||
        straight->get_block({6, 72, 11}) != world::kOakLeavesState ||
        fancy->get_block({8, 67, 5}) != world::kOakLogXState ||
        fancy->get_block({10, 71, 5}) != world::kOakLeavesState ||
        fancy->get_block({11, 71, 6}) != world::kAirState ||
        fallen->get_block({4, 64, 7}) != world::kOakLogState ||
        fallen->get_block({6, 64, 7}) != world::kAirState ||
        fallen->get_block({7, 64, 7}) != world::kOakLogXState ||
        fallen->get_block({8, 64, 7}) != world::kOakLogXState ||
        fallen->get_block({9, 64, 7}) != world::kAirState) {
      std::cerr << "biome feature seed, selector order, branch geometry or fallen trunk displacement\n";
      return 58;
    }
    if (fallen->get_block({3, 64, 7}) != world::kVineEastState ||
        fallen->get_block({5, 64, 7}) != world::kVineWestState ||
        fallen->get_block({4, 64, 6}) != world::kVineSouthState ||
        fallen->get_block({4, 64, 8}) != world::kVineNorthState ||
        fallen->get_block({8, 65, 7}) != world::kBrownMushroomState ||
        fallen->get_block({7, 65, 7}) != world::kAirState ||
        fallen->generation_heightmap(world::HeightmapType::OceanFloorWg)->highest_taken(8, 7) != 64) {
      std::cerr << "stump vine faces or shuffled weighted log attachments\n";
      return 59;
    }
    if (fancy->get_block({9, 66, 5}) != world::kBeeNestState ||
        fancy->get_block({9, 66, 6}) != world::kAirState || fancy->bee_nests().size() != 1 ||
        fancy->bee_nests().front().ticks_in_hive != std::vector<int>{579, 505, 439}) {
      std::cerr << "shuffled nest location, entrance or bee ages\n";
      return 60;
    }
    fancy->set_block({9, 66, 5}, world::kAirState);
    if (!fancy->bee_nests().empty()) return 61;
  }
  {
    // Step 9, feature 0: the cross-shaped crown straddles z=15 and z=16.
    const world::OverworldGenerator trees(1234, core::json::parse("1"), -64, 384,
        "cpp/tests/fixtures/worldgen_vines/data", "cpp/tests/fixtures/worldgen_tree/data");
    world::ChunkMap chunks;
    const auto center = chunks.get_or_create({0, 0});
    const auto south = chunks.get_or_create({0, 1});
    center->set_block({9, 63, 15}, world::kGrassState);
    center->set_block({7, 70, 15}, world::kStoneState);
    center->prime_generation_heightmaps();
    south->prime_generation_heightmaps();
    trees.decorate_trees(chunks, {0, 0});
    for (int y = 68; y <= 72; ++y) {
      if (south->get_block({9, y, 17}) != world::kVineNorthState ||
          center->get_block({9, y, 13}) != world::kVineSouthState ||
          center->get_block({11, y, 15}) != world::kVineWestState) {
        std::cerr << "leaf vines must hang five blocks with the face toward the crown\n";
        return 62;
      }
    }
    if (south->get_block({9, 67, 17}) != world::kAirState ||
        center->get_block({7, 71, 15}) != world::kVineEastState ||
        center->get_block({7, 70, 15}) != world::kStoneState ||
        center->get_block({7, 69, 15}) != world::kAirState) {
      std::cerr << "leaf vines must stop at the first obstacle or after four extensions\n";
      return 63;
    }
    int vines = 0;
    for (int y = 64; y < 68; ++y) {
      vines += center->get_block({8, y, 15}) == world::kVineEastState;
      vines += center->get_block({10, y, 15}) == world::kVineWestState;
      vines += center->get_block({9, y, 14}) == world::kVineSouthState;
      vines += south->get_block({9, y, 16}) == world::kVineNorthState;
    }
    if (!vines || center->bee_nests().size() + south->bee_nests().size() != 1) {
      std::cerr << "trunk vines must preserve the nest placed by the preceding decorator\n";
      return 64;
    }
  }
  const auto density_settings = core::json::parse(
      R"({"type":"minecraft:old_blended_noise","xz_scale":0.25,"y_scale":0.125,"xz_factor":40.0,"y_factor":120.0,"smear_scale_multiplier":8.0})");
  const world::OverworldGenerator resource_configured(1234, density_settings);
  const world::OverworldGenerator custom_range(1234, core::json::parse(
      R"({"noise":{"min_y":-32,"height":96},"noise_router":{"final_density":1}})"));
  const auto custom_chunk = custom_range.generate_chunk(core::ChunkPos{0, 0});
  if (custom_chunk.get_block(core::BlockPos{0, -33, 0}) != world::kAirState ||
      custom_chunk.get_block(core::BlockPos{0, -32, 0}) != world::kStoneState ||
      custom_chunk.get_block(core::BlockPos{0, 63, 0}) != world::kStoneState ||
      custom_range.column_height(0, 0) != 63 ||
      custom_chunk.get_block(core::BlockPos{0, 64, 0}) != world::kAirState) {
    std::cerr << "noise settings build range\n";
    return 14;
  }
  const auto sand_settings = core::json::parse(R"({"noise":{"min_y":-32,"height":96},
    "noise_router":{"final_density":1},"default_block":{"id":"minecraft:sand"}})");
  const world::OverworldGenerator sand_world(1234, sand_settings);
  const auto sand_chunk = sand_world.generate_chunk({0, 0});
  const auto sand_mesh = sand_world.build_surface_mesh({0, 0}, false);
  if (sand_chunk.get_block({0, 0, 0}) != world::kSandState || sand_mesh.vertices.empty() ||
      sand_mesh.vertices.front().material != core::TerrainMaterial::Sand ||
      world::heightmap_state(world::kOakLeavesState).blocks_motion_in_heightmap_no_leaves) {
    std::cerr << "additional terrain blocks and leaves classification\n";
    return 49;
  }
  for (const auto& [min_y, height] : {std::pair{-80, 16}, {-16, 352}, {-31, 96},
                                     {-32, 95}, {-32, 0}, {2147483632, 32}}) {
    try {
      world::OverworldGenerator invalid(1234, empty_density, min_y, height);
      std::cerr << "accepted invalid build range\n";
      return 15;
    } catch (const std::invalid_argument&) {}
  }
  const auto below_zero = world::OverworldGenerator(1234, empty_density, -32, 16).summarize({0, 0});
  if (below_zero.min_height != -33 || below_zero.max_height != -33 || below_zero.average_height != -33) {
    std::cerr << "negative height summary\n";
    return 16;
  }
  const world::OverworldGenerator same_seed(1234);
  const world::OverworldGenerator other_seed(5678);

  const core::ChunkPos origin{0, 0};
  // Hash all states in Z,X,Y order against Horizon's DisabledAquifer and
  // GlobalFluidPicker. The ramp is x - 8 - y, including exact zero at the shore.
  const auto ramp = core::json::parse(R"({"type":"add",
    "left":{"type":"gradient","axis":"x","from_coordinate":0,"to_coordinate":15,"from_value":-8,"to_value":7},
    "right":{"type":"gradient","axis":"y","from_coordinate":-64,"to_coordinate":63,"from_value":64,"to_value":-63}})");
  struct FluidCase {
    int level;
    const char* fluid;
    const char* block;
    bool empty;
    int surface;
    core::TerrainMaterial material;
    std::uint64_t hash;
  };
  using enum core::TerrainMaterial;
  for (const auto& test : {
           FluidCase{3, "water", "stone", false, 2, Water, 2722192308298194341ULL},
           FluidCase{-60, "water", "stone", true, -61, Lava, 17319676311840524069ULL},
           FluidCase{1, "lava", "dirt", false, 0, Lava, 7034218576821932197ULL},
           FluidCase{90, "water", "stone", true, 63, Water, 5087177570388862245ULL},
           FluidCase{63, "air", "stone", true, -55, Lava, 16624182424680326437ULL}}) {
    auto config = core::json::parse(R"({"noise":{"min_y":-64,"height":128},"aquifers":null})");
    auto& fields = *config.as_object();
    fields["noise_router"] = core::json::parse(R"({"final_density":0})");
    if (!test.empty) (*fields["noise_router"].as_object())["final_density"] = ramp;
    fields["sea_level"] = core::json::Value(static_cast<double>(test.level));
    fields["default_block"] = core::json::Value(std::string(test.block));
    fields["default_fluid"] = core::json::parse(std::string(R"({"id":"minecraft:)") + test.fluid + "\"}");
    const world::OverworldGenerator generator(1, config);
    const auto chunk = generator.generate_chunk(origin);
    const auto* surface = chunk.generation_heightmap(world::HeightmapType::WorldSurfaceWg);
    const auto* floor = chunk.generation_heightmap(world::HeightmapType::OceanFloorWg);
    std::uint64_t hash = 14695981039346656037ULL;
    for (int z = 0; z < 16; ++z) {
      for (int x = 0; x < 16; ++x) {
        const int ground = test.empty ? -65 : x - 9;
        if (!surface || !floor || surface->highest_taken(x, z) != std::max(ground, test.surface) ||
            floor->highest_taken(x, z) != ground || generator.column_height(x, z) != ground) {
          std::cerr << "fluid heightmaps at sea level " << test.level << " x=" << x << '\n';
          return 30;
        }
        for (int y = -64; y < 64; ++y) {
          hash ^= chunk.get_block({x, y, z});
          hash *= 1099511628211ULL;
        }
      }
    }
    const auto mesh = generator.build_surface_mesh(origin);
    const float top = test.material == Water ? test.surface + 8.F/9 - .001F : test.surface + 1.F;
    if (hash != test.hash || mesh.vertices.empty() || mesh.vertices.front().y != top ||
        mesh.vertices.front().material != test.material) {
      std::cerr << "fluid fill or mesh at sea level " << test.level << " hash=" << hash << '\n';
      return 31;
    }
  }
  world::Chunk unprimed(origin);
  if (unprimed.generation_heightmap(world::HeightmapType::WorldSurfaceWg) ||
      unprimed.generation_heightmap(world::HeightmapType::OceanFloorWg)) {
    std::cerr << "unexpected heightmap before priming\n";
    return 24;
  }
  unprimed.fill_solid_run(0, -66, 0, 3, world::kStoneState);
  if (unprimed.get_block({0, -64, 0}) != world::kStoneState ||
      unprimed.get_block({0, -63, 0}) != world::kAirState) {
    std::cerr << "solid run clipped incorrectly at chunk bottom\n";
    return 25;
  }
  // Density is expression - Y. The last solid block lies strictly below the result.
  struct DensityCase { const char* expression; int top; };
  for (const auto& [expression, top] : {
           DensityCase{R"({"type":"round","input":-2.5})", -3},
           DensityCase{R"({"type":"round","input":-5,"multiple":{"type":"add","left":1,"right":1}})", -5},
           DensityCase{R"({"type":"floor","input":3.25,"multiple":0})", 3},
           DensityCase{R"({"type":"floor","input":-2.1})", -4},
           DensityCase{R"({"type":"ceil","input":2.1})", 2},
           DensityCase{R"({"type":"truncate","input":-2.7})", -3},
           DensityCase{R"({"type":"pow","base":-2,"exponent":3})", -9},
           DensityCase{R"({"type":"cache","input":{"type":"blend_density","input":{"type":"lerp",
             "alpha":{"type":"blend_alpha"},"first":{"type":"blend_offset"},
             "second":{"type":"add","left":4,"right":{"type":"beardifier"}}}}})", 3},
           DensityCase{R"({"type":"slice","axis":"y","coordinate":4,"input":{
             "type":"distance_to_point","metric":"euclidean","point":[3,0,0]}})", 4},
           DensityCase{R"({"type":"spline","spline":{"coordinate":1,"points":[
             {"location":0,"derivative":4,"value":{"coordinate":3,"points":[
               {"location":1,"value":2,"derivative":1}]}},
             {"location":2,"derivative":0,"value":8}]}})", 6},
           DensityCase{R"({"type":"find_top_surface","cell_height":4,"lower_bound":-12,
             "upper_bound":{"type":"gradient","axis":"y","from_coordinate":0,"to_coordinate":10,
               "from_value":13,"to_value":-7},"density":{"type":"gradient","axis":"y",
               "from_coordinate":0,"to_coordinate":16,"from_value":8,"to_value":-8}})", 3},
           DensityCase{R"({"type":"find_top_surface","cell_height":4,"lower_bound":-12,
             "upper_bound":-1,"density":1})", -5},
           DensityCase{R"({"type":"abs","input":-4})", 3},
           DensityCase{R"({"type":"square","input":-3})", 8},
           DensityCase{R"({"type":"cube","input":-2})", -9},
           DensityCase{R"({"type":"sqrt","input":16})", 3},
           DensityCase{R"({"type":"half_negative","input":-12})", -7},
           DensityCase{R"({"type":"quarter_negative","input":-12})", -4},
           DensityCase{R"({"type":"reciprocal","input":0.25})", 3},
           DensityCase{R"({"type":"negate","input":-7})", 6},
           DensityCase{R"({"type":"mul","left":24,"right":{"type":"squeeze","input":2}})", 10},
           DensityCase{R"({"type":"log","input":8})", 2},
           DensityCase{R"({"type":"sign","input":-7})", -2},
           DensityCase{R"({"type":"div","left":15,"right":2})", 7},
           DensityCase{R"({"type":"min","left":6,"right":3})", 2},
           DensityCase{R"({"type":"max","left":-7,"right":4})", 3},
           DensityCase{R"({"type":"range_choice","input":1,"min_inclusive":1,"max_exclusive":2,"when_in_range":3,"when_out_of_range":7})", 2},
           DensityCase{R"({"type":"range_choice","input":2,"min_inclusive":1,"max_exclusive":2,"when_in_range":3,"when_out_of_range":7})", 6},
           DensityCase{R"({"type":"lerp","alpha":1,"first":{"type":"sqrt","input":-1},"second":5})", 4},
           DensityCase{R"({"type":"clamp","input":-10,"min":-2,"max":4})", -3},
           DensityCase{R"({"type":"clamp","input":10,"min":-2,"max":4})", 3}}) {
    const auto graph = core::json::parse(std::string(R"({"type":"minecraft:sub","left":)") + expression +
        R"(,"right":{"type":"gradient","axis":"y","from_coordinate":-16,"to_coordinate":16,"from_value":-16,"to_value":16}})");
    const world::OverworldGenerator arithmetic(1, graph, -16, 32);
    const auto chunk = arithmetic.generate_chunk(origin);
    if (arithmetic.column_height(0, 0) != top || chunk.get_block({0, top, 0}) != world::kStoneState ||
        chunk.get_block({0, top + 1, 0}) != world::kAirState) {
      std::cerr << "incorrect density threshold: " << expression << "\n";
      return 22;
    }
  }
  try {
    world::OverworldGenerator invalid(1, core::json::parse(
        R"({"type":"minecraft:clamp","input":0,"min":1,"max":-1})"));
    std::cerr << "accepted reversed clamp bounds\n";
    return 23;
  } catch (const std::invalid_argument&) {}
  for (auto text : {R"({"type":"spline","spline":{"coordinate":0,"points":[]}})",
                    R"({"type":"distance_to_point","metric":"manhattan","point":[0,1.5,0]})",
                    R"({"type":"find_top_surface","density":1,"upper_bound":4,"lower_bound":-16,"cell_height":0})",
                    R"({"type":"slice","axis":"r","coordinate":0,"input":1})"}) {
    try {
      world::OverworldGenerator invalid(1, core::json::parse(text));
      std::cerr << "accepted invalid or unavailable density: " << text << '\n';
      return 33;
    } catch (const std::invalid_argument&) {}
  }
  // Hold X and Z fixed in turn. The other axis varies across the chunk, and
  // both sides of Y=0 exercise the signed delta in the distance sampler.
  for (const auto axis : {"x", "z"}) {
    auto plane = core::json::parse(R"({"type":"cache","input":{"type":"slice","coordinate":-2,
      "input":{"type":"sub","left":10,"right":{"type":"distance_to_point",
        "metric":"manhattan","point":[0,0,0]}}}})");
    (*plane.as_object()->at("input").as_object())["axis"] = axis;
    const world::OverworldGenerator sliced(1, plane, -16, 32);
    const auto chunk = sliced.generate_chunk(origin);
    for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
      const int radius = 8 - (axis[0] == 'x' ? z : x);
      for (int y = -16; y < 16; ++y) {
        if (chunk.get_block({x, y, z}) != (std::abs(y) < radius ? world::kStoneState : world::kAirState)) {
          std::cerr << "slice " << axis << " at " << x << ',' << y << ',' << z << '\n';
          return 34;
        }
      }
    }
  }
  const world::OverworldGenerator selected(1, core::json::parse(R"({
    "type":"sub",
    "left":{"type":"minecraft:range_choice",
      "input":{"type":"gradient","axis":"x","from_coordinate":0,"to_coordinate":16,"from_value":0,"to_value":16},
      "min_inclusive":2,"max_exclusive":14,"when_out_of_range":1,
      "when_in_range":{"type":"minecraft:lerp",
        "alpha":{"type":"gradient","axis":"x","from_coordinate":2,"to_coordinate":10,"from_value":0,"to_value":1},
        "first":2,"second":{"type":"minecraft:interval_select",
          "input":{"type":"gradient","axis":"z","from_coordinate":0,"to_coordinate":16,"from_value":0,"to_value":16},
          "thresholds":[4,4,12],"functions":[10,-1,6,-2]}}},
    "right":{"type":"gradient","axis":"y","from_coordinate":-16,"to_coordinate":16,"from_value":-16,"to_value":16}
  })"), -16, 32);
  // Top solid Y from horizon-core's RangeChoiceSampler -> LerpSampler -> IntervalSelectSampler.
  constexpr std::array<int, 16> north{0,0,1,2,3,4,5,6,7,8,9,9,9,9,0,0};
  constexpr std::array<int, 16> middle{0,0,1,2,2,3,3,4,4,5,5,5,5,5,0,0};
  constexpr std::array<int, 16> south{0,0,1,1,0,0,-1,-1,-2,-2,-3,-3,-3,-3,0,0};
  const auto selected_chunk = selected.generate_chunk(origin);
  for (int z = 0; z < 16; ++z) {
    const auto& row = z < 4 ? north : z < 12 ? middle : south;
    for (int x = 0; x < 16; ++x) {
      if (selected.column_height(x, z) != row[x]) {
        std::cerr << "selection column at " << x << ',' << z << '\n';
        return 26;
      }
      for (int y = -16; y < 16; ++y) {
        const auto expected = y <= row[x] ? world::kStoneState : world::kAirState;
        if (selected_chunk.get_block({x, y, z}) != expected) {
          std::cerr << "selection block at " << x << ',' << y << ',' << z << '\n';
          return 27;
        }
      }
    }
  }
  for (const auto* fields : {R"("thresholds":[],"functions":[1])",
                             R"("thresholds":[1],"functions":[1,2,3])",
                             R"("thresholds":[2,1],"functions":[1,2,3])",
                             R"("thresholds":[0.0,-0.0],"functions":[1,2,3])",
                             R"("thresholds":[1000001],"functions":[1,2])"}) {
    try {
      world::OverworldGenerator invalid(1, core::json::parse(
          std::string(R"({"type":"interval_select","input":0,)") + fields + "}"));
      std::cerr << "accepted invalid interval selection: " << fields << '\n';
      return 28;
    } catch (const std::invalid_argument&) {}
  }
  const world::ChunkSummary first = gen.summarize(origin);
  if (first.hash != same_seed.summarize(origin).hash) {
    std::cerr << "seed reproducibility\n";
    return 1;
  }
  if (first.hash == other_seed.summarize(origin).hash) {
    std::cerr << "seed changes terrain\n";
    return 2;
  }
  if (first.min_height > first.max_height || first.average_height < first.min_height ||
      first.average_height > first.max_height) {
    std::cerr << "summary bounds\n";
    return 3;
  }
  if (first.hash == resource_configured.summarize(origin).hash) {
    std::cerr << "standalone density graph was not selected\n";
    return 10;
  }
  auto altered_settings = density_settings;
  (*altered_settings.as_object())["xz_scale"] = core::json::Value(0.5);
  const world::OverworldGenerator altered_configured(1234, altered_settings);
  if (resource_configured.summarize(origin).hash == altered_configured.summarize(origin).hash) {
    std::cerr << "density resource parameters ignored\n";
    return 12;
  }
  const std::filesystem::path fixture =
      "tools/fixtures/datapacks/horizon_worldgen_test/data/minecraft/worldgen";
  const auto from_file = world::OverworldGenerator::from_resource(
      1234, fixture / "density_function/overworld/base_3d_noise.json");
  if (resource_configured.summarize(origin).hash != from_file.summarize(origin).hash) {
    std::cerr << "density resource file loading\n";
    return 11;
  }
  const auto settings = fixture / "noise_settings/overworld.json";
  try {
    (void)world::OverworldGenerator::from_resource(1234, settings);
    std::cerr << "missing base density accepted\n";
    return 17;
  } catch (const std::invalid_argument& error) {
    if (std::string_view(error.what()).find("minecraft:overworld/final_density") == std::string_view::npos)
      throw;
  }
  // horizon-core GradientSampler + 0.25 * NormalNoise("horizon_test:hills"), xz scale 0.5.
  const std::filesystem::path base = "cpp/tests/fixtures/worldgen_base/data";
  const auto hills = world::OverworldGenerator::from_resource(1234, settings, base);
  const auto other_hills = world::OverworldGenerator::from_resource(5678, settings, base);
  if (hills.summarize(origin).hash != 7912755501984387746ULL ||
      other_hills.summarize(origin).hash != 3479598714496581731ULL ||
      hills.column_height(-128, 250) != 66 || hills.column_height(400, -503) != 64 ||
      other_hills.column_height(-128, 250) != 80 || other_hills.column_height(400, -503) != 55) {
    std::cerr << "final density differs from Horizon\n";
    return 18;
  }
  // horizon-core ShiftedNoiseSampler: hash top Y and every density > 0 in Z,X,Y order.
  struct ShiftCase {
    int seed;
    core::ChunkPos pos;
    bool shift_y;
    std::uint64_t heights, solids;
  };
  for (const auto& test : {
           ShiftCase{1234, {-8, 15}, true, 11087821134674198591ULL, 439796218956047400ULL},
           ShiftCase{5678, {25, -32}, false, 11360405674559441567ULL, 10394895730848541938ULL}}) {
    auto shifted = core::json::parse(R"({
      "type":"minecraft:noise","noise":"horizon_test:hills","xz_scale":3.5,"y_scale":2.25,
      "shift_x":{"type":"minecraft:shift_a","noise":"ridge"},
      "shift_z":{"type":"minecraft:shift_b","noise":"minecraft:ridge"}
    })");
    if (test.shift_y)
      shifted.as_object()->emplace("shift_y", core::json::parse(R"({"type":"shift","noise":"ridge"})"));
    const world::OverworldGenerator generator(test.seed, shifted, -32, 64, fixture.parent_path().parent_path());
    const auto chunk = generator.generate_chunk(test.pos);
    std::uint64_t solids = 14695981039346656037ULL;
    for (int z = 0; z < 16; ++z) {
      for (int x = 0; x < 16; ++x) {
        for (int y = -32; y < 32; ++y) {
          solids ^= chunk.get_block({x, y, z}) == world::kStoneState;
          solids *= 1099511628211ULL;
        }
      }
    }
    const auto heights = generator.summarize(test.pos).hash;
    if (heights != test.heights || solids != test.solids) {
      std::cerr << "shifted noise seed " << test.seed << ": heights=" << heights << " solids=" << solids << '\n';
      return 29;
    }
  }
  const world::OverworldGenerator ordinary_seed_one(1);
  const world::OverworldGenerator ordinary_seed_42(42);
  const auto shore = ordinary_seed_one.generate_chunk(origin);
  if (shore.get_block({15, 59, 15}) != world::kStoneState ||
      shore.get_block({15, 60, 15}) != world::kWaterState ||
      shore.get_block({15, 62, 15}) != world::kWaterState ||
      shore.get_block({15, 63, 15}) != world::kAirState ||
      shore.get_block({0, 65, 0}) != world::kStoneState) {
    std::cerr << "standalone shoreline\n";
    return 32;
  }
  if (ordinary_seed_one.summarize(origin).hash != 12483188981732270885ULL ||
      ordinary_seed_42.summarize(origin).hash != 3082603614487954406ULL ||
      ordinary_seed_one.column_height(-16, -16) != 60 || ordinary_seed_one.column_height(-1, -1) != 66 ||
      ordinary_seed_42.column_height(16, 16) != 78 || ordinary_seed_42.column_height(31, 31) != 82) {
    std::cerr << "standalone density differs from Horizon interpolation oracle\n";
    return 19;
  }
  bool has_sub_eight_block_height = false;
  for (std::int32_t z = 0; z < 16; ++z) {
    for (std::int32_t x = 0; x < 16; ++x) {
      if (gen.column_height(x, z) % 8 != 0) has_sub_eight_block_height = true;
    }
  }
  if (!has_sub_eight_block_height) {
    std::cerr << "surface height quantized to eight-block steps\n";
    return 9;
  }

  // A chunk is a pure function of (seed, position), independent of generation order.
  const world::Chunk a = gen.generate_chunk(origin);
  const world::Chunk b = gen.generate_chunk(origin);
  if (!same_chunk(a, b)) {
    std::cerr << "chunk independence\n";
    return 4;
  }
  const auto* surface_map = a.generation_heightmap(world::HeightmapType::WorldSurfaceWg);
  const auto* floor_map = a.generation_heightmap(world::HeightmapType::OceanFloorWg);
  if (!surface_map || !floor_map) {
    std::cerr << "generation heightmaps were not initialized\n";
    return 20;
  }
  for (std::int32_t z = 0; z < 16; ++z) {
    for (std::int32_t x = 0; x < 16; ++x) {
      const auto top = gen.column_height(x, z);
      if (surface_map->highest_taken(x, z) != top || floor_map->highest_taken(x, z) != top) {
        std::cerr << "generation heightmap differs from filled density at " << x << "," << z
                  << ": top=" << top << " surface=" << surface_map->highest_taken(x, z)
                  << " floor=" << floor_map->highest_taken(x, z)
                  << " block_top=" << (a.get_block(core::BlockPos{x, top, z}) != world::kAirState)
                  << " block_map=" << (a.get_block(core::BlockPos{x, surface_map->highest_taken(x, z), z}) != world::kAirState) << "\n";
        return 21;
      }
    }
  }
  const world::Chunk sibling = gen.generate_chunk(core::ChunkPos{1, 0});
  if (same_chunk(a, sibling)) {
    std::cerr << "neighbouring chunk differs\n";
    return 5;
  }

  // The terrain stage fills positive density with the configured default block.
  const std::int32_t height = gen.column_height(3, 4);
  if (a.get_block(core::BlockPos{3, height, 4}) != world::kStoneState ||
      a.get_block(core::BlockPos{3, height - 1, 4}) != world::kStoneState ||
      a.get_block(core::BlockPos{3, height - 4, 4}) != world::kStoneState ||
      a.get_block(core::BlockPos{3, height + 1, 4}) != world::kAirState) {
    std::cerr << "terrain density fill\n";
    return 6;
  }

  const world::ChunkMesh mesh = gen.build_surface_mesh(origin);
  const world::ChunkMesh mesh_again = gen.build_surface_mesh(origin);
  if (mesh.vertex_count() == 0 || mesh.vertex_count() % 6 != 0 ||
      mesh.vertex_count() != mesh_again.vertex_count()) {
    std::cerr << "surface mesh\n";
    return 7;
  }
  for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
    const auto& lhs = mesh.vertices[i];
    const auto& rhs = mesh_again.vertices[i];
    if (lhs.x != rhs.x || lhs.y != rhs.y || lhs.z != rhs.z || lhs.r != rhs.r ||
        lhs.g != rhs.g || lhs.b != rhs.b) {
      std::cerr << "mesh reproducibility\n";
      return 8;
    }
  }

  std::cout << "ok height=" << height << " vertices=" << mesh.vertex_count() << "\n";
  return 0;
} catch (const std::exception& error) {
  std::cerr << "generation_port: " << error.what() << '\n';
  return 35;
}
