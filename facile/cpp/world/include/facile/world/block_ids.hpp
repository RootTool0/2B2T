#pragma once
#include "facile/world/chunk.hpp"
#include <string_view>

namespace facile::world {
// One registry entry per block; oriented and fluid states share the same name.
struct BlockId {
  BlockStateId state;
  std::string_view path;
};
inline constexpr BlockId block_ids[]{
    {kAirState, "air"},
    {kStoneState, "stone"},
    {kEndStoneState, "end_stone"},
    {kDirtState, "dirt"},
    {kGrassState, "grass_block"},
    {kSandState, "sand"},
    {kGravelState, "gravel"},
    {kGraniteState, "granite"},
    {kAndesiteState, "andesite"},
    {kDioriteState, "diorite"},
    {kOakLogState, "oak_log"},
    {kOakLeavesState, "oak_leaves"},
    {kBeeNestState, "bee_nest"},
    {kRedMushroomState, "red_mushroom"},
    {kBrownMushroomState, "brown_mushroom"},
    {kVineEastState, "vine"},
    {kWaterState, "water"},
    {kLavaState, "lava"},
    {kOakPlanksState, "oak_planks"},
    {kCraftingTableState, "crafting_table"},
    {kCoalOreState, "coal_ore"},
    {kIronOreState, "iron_ore"},
    {kCobblestoneState, "cobblestone"},
};
inline std::optional<BlockStateId> known_block(std::string_view name) {
  if (!name.starts_with("minecraft:")) return std::nullopt;
  name.remove_prefix(10);
  if (name == "red_sand") return kSandState;
  for (const auto& block : block_ids)
    if (name == block.path) return block.state;
  return std::nullopt;
}
inline std::string_view block_path(BlockStateId state) {
  if (is_water(state)) state = kWaterState;
  if (is_vine(state)) state = kVineEastState;
  if (state == kOakLogXState || state == kOakLogZState) state = kOakLogState;
  for (const auto& block : block_ids)
    if (state == block.state) return block.path;
  return {};
}
} // namespace facile::world
