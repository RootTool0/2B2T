#pragma once

#include "facile/core/paletted.hpp"
#include "facile/core/position.hpp"
#include "facile/world/heightmap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace facile::world {

using BlockStateId = std::uint32_t;
// Stable local IDs until the block-state registry is available.
inline constexpr BlockStateId kAirState = 0;
inline constexpr BlockStateId kAirBlockState = kAirState;
inline constexpr BlockStateId kStoneState = 1;
inline constexpr BlockStateId kDirtState = 2;
inline constexpr BlockStateId kGrassState = 3;
inline constexpr BlockStateId kWaterState = 4;
inline constexpr BlockStateId kLavaState = 5;
inline constexpr BlockStateId kEndStoneState = 14;
inline constexpr BlockStateId kSandState = 15;
inline constexpr BlockStateId kGravelState = 16;
inline constexpr BlockStateId kGraniteState = 17;
inline constexpr BlockStateId kAndesiteState = 18;
inline constexpr BlockStateId kDioriteState = 19;
inline constexpr BlockStateId kOakLogState = 20;
inline constexpr BlockStateId kOakLeavesState = 21;
inline constexpr BlockStateId kOakLogXState = 22;
inline constexpr BlockStateId kOakLogZState = 23;
inline constexpr BlockStateId kBeeNestState = 24; // South-facing, empty of honey.
inline constexpr BlockStateId kRedMushroomState = 25;
inline constexpr BlockStateId kBrownMushroomState = 26;
inline constexpr BlockStateId kVineEastState = 27;
inline constexpr BlockStateId kVineWestState = 28;
inline constexpr BlockStateId kVineSouthState = 29;
inline constexpr BlockStateId kVineNorthState = 30;
inline constexpr BlockStateId kOakPlanksState = 31;
inline constexpr BlockStateId kCraftingTableState = 32;
inline constexpr BlockStateId kCoalOreState = 33;
inline constexpr BlockStateId kIronOreState = 34;
inline constexpr BlockStateId kCobblestoneState = 35;
constexpr bool is_vine(BlockStateId id) { return id >= kVineEastState && id <= kVineNorthState; }
constexpr bool is_mushroom(BlockStateId id) { return id == kRedMushroomState || id == kBrownMushroomState; }
// Legacy levels 1..7 are successively shallower; level 8 is falling water.
inline constexpr BlockStateId kWaterFlowStart = 6;
inline constexpr BlockStateId kFallingWater = kWaterFlowStart + 7;
constexpr bool is_water(BlockStateId id) {
  return id == kWaterState || (id >= kWaterFlowStart && id <= kFallingWater);
}
constexpr int water_amount(BlockStateId id) {
  if (id == kWaterState || id == kFallingWater) return 8;
  return is_water(id) ? static_cast<int>(kFallingWater - id) : 0;
}
constexpr float water_height(BlockStateId id) { return water_amount(id) / 9.F; }

[[nodiscard]] constexpr HeightmapState heightmap_state(BlockStateId id) {
  const bool air = id == kAirState;
  const bool fluid = is_water(id) || id == kLavaState;
  const bool leaves = id == kOakLeavesState;
  const bool solid = !air && !fluid && !is_vine(id) && !is_mushroom(id);
  return {.is_air = air, .is_air_block = air, .has_fluid = fluid,
          .blocks_motion_in_heightmap = solid,
          .blocks_motion_in_heightmap_no_leaves = solid && !leaves};
}

// Section scaffold (16x16x16) backed by Horizon-ported PalettedContainer block-state storage.
class ChunkSection {
public:
  static constexpr int kSize = 16;
  static constexpr int kVolume = kSize * kSize * kSize;
  static constexpr std::uint8_t kGlobalBits = 15; // global palette width for block-state registry sizes

  ChunkSection()
      : blocks_(facile::core::PalettedStrategy::blocks(kGlobalBits), kAirBlockState) {}

  [[nodiscard]] BlockStateId get(int x, int y, int z) const { return blocks_.get(index(x, y, z)); }

  void set(int x, int y, int z, BlockStateId state) { set_checked(x, y, z, state); }

  void set_checked(int x, int y, int z, BlockStateId state) {
    const std::size_t idx = index(x, y, z);
    const BlockStateId old = blocks_.set(idx, state);
    if (old == state) return;
    if (old == kAirBlockState && state != kAirBlockState) ++non_air_;
    if (old != kAirBlockState && state == kAirBlockState) --non_air_;
  }

  [[nodiscard]] bool is_empty() const { return non_air_ == 0; }
  [[nodiscard]] std::uint16_t non_air_count() const { return non_air_; }
  [[nodiscard]] const facile::core::PalettedContainer& blocks() const { return blocks_; }

private:
  [[nodiscard]] static constexpr std::size_t index(int x, int y, int z) {
    // YZX layout common in section storage; keep explicit for future parity work.
    return static_cast<std::size_t>((y * kSize + z) * kSize + x);
  }

  facile::core::PalettedContainer blocks_;
  std::uint16_t non_air_ = 0;
};

// Chunk scaffold: fixed vertical section range for bootstrap (-64..320 => 24 sections like overworld 26.3).
class Chunk {
public:
  static constexpr int kMinSectionY = -4;
  static constexpr int kMaxSectionY = 19; // inclusive
  static constexpr int kSectionCount = kMaxSectionY - kMinSectionY + 1;

  explicit Chunk(facile::core::ChunkPos pos = {}) : pos_(pos), sections_(kSectionCount) {}

  [[nodiscard]] facile::core::ChunkPos pos() const { return pos_; }
  [[nodiscard]] ChunkSection& section(int section_y) { return sections_.at(section_index(section_y)); }
  [[nodiscard]] const ChunkSection& section(int section_y) const { return sections_.at(section_index(section_y)); }

  [[nodiscard]] BlockStateId get_block(const facile::core::BlockPos& p) const {
    const int sy = p.y >> 4;
    if (sy < kMinSectionY || sy > kMaxSectionY) return kAirBlockState;
    return sections_[section_index(sy)].get(p.x & 15, p.y & 15, p.z & 15);
  }

  void set_block(const facile::core::BlockPos& p, BlockStateId state) {
    const int sy = p.y >> 4;
    if (sy < kMinSectionY || sy > kMaxSectionY) return;
    if (!nests_.empty() && state != kBeeNestState && get_block(p) == kBeeNestState)
      std::erase_if(nests_, [&](const BeeNest& nest) { return nest.key == local_key(p); });
    sections_[section_index(sy)].set_checked(p.x & 15, p.y & 15, p.z & 15, state);
    for (auto& map : generation_heightmaps_)
      if (map) map->update(*this, p.x & 15, p.y, p.z & 15, heightmap_state(state));
  }

  struct BeeNest { int key; std::vector<int> ticks_in_hive; };
  void store_beehive_occupants(core::BlockPos p, std::vector<int> ticks) {
    if (get_block(p) != kBeeNestState) return;
    const int key = local_key(p);
    for (auto& nest : nests_) if (nest.key == key) {
      nest.ticks_in_hive = std::move(ticks);
      return;
    }
    nests_.push_back({key, std::move(ticks)});
  }
  [[nodiscard]] const std::vector<BeeNest>& bee_nests() const { return nests_; }

  [[nodiscard]] std::int32_t min_y() const { return kMinSectionY * 16; }
  [[nodiscard]] std::int32_t height() const { return kSectionCount * 16; }
  [[nodiscard]] std::int32_t highest_section_y() const {
    for (int section_y = kMaxSectionY; section_y >= kMinSectionY; --section_y)
      if (!sections_[section_index(section_y)].is_empty()) return section_y * 16;
    return min_y();
  }
  [[nodiscard]] HeightmapState block_state(std::int32_t x, std::int32_t y, std::int32_t z) const {
    return heightmap_state(get_block(facile::core::BlockPos{x, y, z}));
  }

  void prime_generation_heightmaps() {
    generation_heightmaps_[0] = Heightmap(HeightmapType::WorldSurfaceWg, min_y(), height());
    generation_heightmaps_[1] = Heightmap(HeightmapType::OceanFloorWg, min_y(), height());
    std::array<Heightmap*, 2> maps{&*generation_heightmaps_[0], &*generation_heightmaps_[1]};
    Heightmap::prime(*this, maps);
  }
  [[nodiscard]] const Heightmap* generation_heightmap(HeightmapType kind) const {
    if (kind == HeightmapType::WorldSurfaceWg && generation_heightmaps_[0]) return &*generation_heightmaps_[0];
    if (kind == HeightmapType::OceanFloorWg && generation_heightmaps_[1]) return &*generation_heightmaps_[1];
    return nullptr;
  }

  void fill_solid_run(int x, int min_y, int z, int length, BlockStateId state) {
    if (length <= 0) return;
    int y = std::max(min_y, this->min_y());
    const int end = static_cast<int>(std::min<std::int64_t>(
        static_cast<std::int64_t>(min_y) + length, (kMaxSectionY + 1) * 16));
    while (y < end) {
      const int section_y = y >> 4;
      const int section_end = std::min(end, (section_y + 1) * 16);
      auto& target = sections_[section_index(section_y)];
      for (; y < section_end; ++y) target.set_checked(x & 15, y & 15, z & 15, state);
    }
  }

private:
  static constexpr int local_key(core::BlockPos p) { return p.y * 256 + (p.z & 15) * 16 + (p.x & 15); }
  std::vector<BeeNest> nests_;
  [[nodiscard]] static constexpr std::size_t section_index(int section_y) {
    return static_cast<std::size_t>(section_y - kMinSectionY);
  }

  facile::core::ChunkPos pos_{};
  std::vector<ChunkSection> sections_;
  std::array<std::optional<Heightmap>, 2> generation_heightmaps_{};
};

} // namespace facile::world
