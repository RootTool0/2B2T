#pragma once

#include "facile/world/chunk.hpp"
#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace facile::server {

// Non-block item ids share the stack slot encoding; is_placeable() excludes them from world placement.
inline constexpr world::BlockStateId kStickItem = 1001, kWoodenPickaxeItem = 1002,
                                       kWoodenAxeItem = 1003, kWoodenShovelItem = 1004,
                                       kWoodenSwordItem = 1005, kStonePickaxeItem = 1006,
                                       kStoneAxeItem = 1007, kStoneShovelItem = 1008,
                                       kStoneSwordItem = 1009, kBucketItem = 1010,
                                       kMilkBucketItem = 1011;

constexpr bool is_item(world::BlockStateId id) { return id >= 1000; }
constexpr bool is_placeable(world::BlockStateId id) {
  return id != world::kAirState && !is_item(id) && !world::is_water(id) && id != world::kLavaState;
}
constexpr int max_stack(world::BlockStateId id) {
  if (id >= kWoodenPickaxeItem && id <= kStoneSwordItem) return 1;
  if (id == kBucketItem) return 16;
  if (id == kMilkBucketItem) return 1;
  return 64;
}
constexpr std::string_view item_path(world::BlockStateId id) {
  switch (id) {
  case kStickItem: return "stick";
  case kWoodenPickaxeItem: return "wooden_pickaxe";
  case kWoodenAxeItem: return "wooden_axe";
  case kWoodenShovelItem: return "wooden_shovel";
  case kWoodenSwordItem: return "wooden_sword";
  case kStonePickaxeItem: return "stone_pickaxe";
  case kStoneAxeItem: return "stone_axe";
  case kStoneShovelItem: return "stone_shovel";
  case kStoneSwordItem: return "stone_sword";
  case kBucketItem: return "bucket";
  case kMilkBucketItem: return "milk_bucket";
  default: return {};
  }
}
constexpr bool is_oak_log(world::BlockStateId id) {
  return id == world::kOakLogState || id == world::kOakLogXState || id == world::kOakLogZState;
}

constexpr float block_hardness(world::BlockStateId id) {
  if (id == world::kStoneState || id == world::kCobblestoneState || id == world::kGraniteState ||
      id == world::kAndesiteState || id == world::kDioriteState) return 1.5F;
  if (id == world::kEndStoneState) return 3.0F;
  if (id == world::kCoalOreState || id == world::kIronOreState) return 3.0F;
  if (is_oak_log(id) || id == world::kOakPlanksState || id == world::kCraftingTableState) return 2.0F;
  if (id == world::kDirtState || id == world::kSandState) return 0.5F;
  if (id == world::kGrassState || id == world::kGravelState) return 0.6F;
  if (id == world::kOakLeavesState || world::is_vine(id)) return 0.2F;
  if (world::is_mushroom(id)) return 0.0F;
  if (id == world::kBeeNestState) return 0.3F;
  if (id == world::kAirState) return 0.0F;
  if (world::is_water(id) || id == world::kLavaState) return -1.0F;
  return 1.0F;
}

constexpr bool needs_pickaxe(world::BlockStateId id) {
  return id == world::kStoneState || id == world::kCobblestoneState || id == world::kGraniteState ||
         id == world::kAndesiteState || id == world::kDioriteState ||
         id == world::kEndStoneState || id == world::kCoalOreState || id == world::kIronOreState;
}

constexpr bool is_pickaxe(world::BlockStateId item) {
  return item == kWoodenPickaxeItem || item == kStonePickaxeItem;
}

constexpr bool can_harvest(world::BlockStateId block, world::BlockStateId held) {
  if (!needs_pickaxe(block)) return true;
  if (!is_pickaxe(held)) return false;
  // Iron ore requires at least a stone pickaxe in the vanilla tool tier table.
  return block != world::kIronOreState || held == kStonePickaxeItem;
}

constexpr float mining_speed(world::BlockStateId item, world::BlockStateId block) {
  if (item == kWoodenPickaxeItem && needs_pickaxe(block)) return 2.0F;
  if (item == kStonePickaxeItem && needs_pickaxe(block)) return 4.0F;
  if ((item == kWoodenAxeItem || item == kStoneAxeItem) &&
      (is_oak_log(block) || block == world::kOakPlanksState || block == world::kCraftingTableState))
    return item == kWoodenAxeItem ? 2.0F : 4.0F;
  if (item == kWoodenShovelItem && (block == world::kDirtState || block == world::kGrassState ||
                                   block == world::kSandState || block == world::kGravelState)) return 2.5F;
  if (item == kStoneShovelItem && (block == world::kDirtState || block == world::kGrassState ||
                                  block == world::kSandState || block == world::kGravelState)) return 4.0F;
  return 1.0F;
}

constexpr float destroy_progress(world::BlockStateId block, world::BlockStateId held) {
  const float hardness = block_hardness(block);
  if (hardness < 0.0F) return 0.0F;
  const bool harvest = can_harvest(block, held);
  return hardness == 0.0F ? 1.0F : mining_speed(held, block) / hardness / (harvest ? 30.0F : 100.0F);
}

constexpr int destroy_stage(float progress) {
  return std::clamp(static_cast<int>(progress * 10.0F), 0, 9);
}

constexpr world::BlockStateId survival_drop(world::BlockStateId block, world::BlockStateId held) {
  if (!can_harvest(block, held))
    return world::kAirState;
  if (block == world::kStoneState) return world::kCobblestoneState;
  if (block == world::kGrassState) return world::kDirtState;
  if (block == world::kOakLeavesState) return world::kAirState;
  return block;
}

struct Stack {
  world::BlockStateId block = world::kAirState;
  int count = 0;

  void transfer_to(Stack& dest, int limit = 64) {
    if (!count || (dest.count && dest.block != block)) return;
    const int cap = max_stack(block);
    const int n = std::min({count, limit, cap, cap - dest.count});
    dest.block = block;
    dest.count += n;
    count -= n;
    if (!count) block = world::kAirState;
  }
};

enum class Action { Select, Scroll, Click, Split, QuickMove, Swap, Close, Break, Place };
struct Interaction {
  Action action;
  int slot = -1;
  int hotbar = -1;
};

struct Inventory {
  std::array<Stack, 36> slots{{{world::kGrassState, 32}, {world::kDirtState, 32},
                               {world::kStoneState, 32}}};
  // 2x2 player crafting grid; UI indices 36..39 address craft[0..3], index 40 is the result.
  std::array<Stack, 4> craft{};
  std::array<Stack, 9> table_craft{};
  bool crafting_table_open = false;
  Stack cursor;
  int selected = 0;

  Stack* at(int index) {
    if (index >= 0 && index < 36) return &slots[index];
    if (crafting_table_open && index >= 41 && index <= 49) return &table_craft[index - 41];
    if (index >= 36 && index < 40) return &craft[index - 36];
    return nullptr;
  }
  const Stack* at(int index) const {
    if (index >= 0 && index < 36) return &slots[index];
    if (crafting_table_open && index >= 41 && index <= 49) return &table_craft[index - 41];
    if (index >= 36 && index < 40) return &craft[index - 36];
    return nullptr;
  }

  void store(Stack& stack, int begin = 0, int end = 36) {
    for (bool empty : {false, true})
      for (int i = begin; i < end && stack.count; ++i)
        if ((slots[i].count == 0) == empty) stack.transfer_to(slots[i]);
  }

  bool can_fit(const Stack& stack) const {
    if (!stack.count) return false;
    int space = 0;
    for (const auto& s : slots) {
      if (!s.count) space += max_stack(stack.block);
      else if (s.block == stack.block) space += std::max(0, max_stack(s.block) - s.count);
    }
    return space >= stack.count;
  }

  // Vanilla 26.3 partial subset: oak_planks, stick, crafting_table.
  [[nodiscard]] Stack result() const {
    if (crafting_table_open) return table_result();
    int occupied = 0, log_slot = -1;
    for (int i = 0; i < 4; ++i)
      if (craft[i].count) {
        ++occupied;
        log_slot = i;
      }
    const auto planks = [](const Stack& s) { return s.count && s.block == world::kOakPlanksState; };
    if (occupied == 4 && planks(craft[0]) && planks(craft[1]) && planks(craft[2]) && planks(craft[3]))
      return {world::kCraftingTableState, 1};
    if (occupied == 2) {
      const bool left = planks(craft[0]) && planks(craft[2]) && !craft[1].count && !craft[3].count;
      const bool right = planks(craft[1]) && planks(craft[3]) && !craft[0].count && !craft[2].count;
      if (left || right) return {kStickItem, 4};
    }
    if (occupied == 1 && is_oak_log(craft[log_slot].block)) return {world::kOakPlanksState, 4};
    return {};
  }

  [[nodiscard]] Stack table_result() const {
    const auto is = [&](int slot, world::BlockStateId block) {
      return table_craft[slot].count && table_craft[slot].block == block;
    };
    const auto empty = [&](int slot) { return table_craft[slot].count == 0; };
    const auto planks = [&](int slot) { return is(slot, world::kOakPlanksState); };
    const auto stone = [&](int slot) { return is(slot, world::kStoneState); };
    const auto sticks = [&](int slot) { return is(slot, kStickItem); };
    const auto all_empty_except = [&](std::initializer_list<int> used) {
      for (int slot = 0; slot < 9; ++slot)
        if (std::find(used.begin(), used.end(), slot) == used.end() && !empty(slot)) return false;
      return true;
    };
    const auto tool = [&](world::BlockStateId material, world::BlockStateId pick,
                          world::BlockStateId axe, world::BlockStateId shovel,
                          world::BlockStateId sword) -> Stack {
      const auto top = [&](int slot) { return table_craft[slot].count && table_craft[slot].block == material; };
      const auto pattern = [&](int material_slot, int stick_a, int stick_b) {
        if (!top(material_slot) || !sticks(stick_a) || !sticks(stick_b)) return false;
        for (int slot = 0; slot < 9; ++slot)
          if (slot != material_slot && slot != stick_a && slot != stick_b && !empty(slot)) return false;
        return true;
      };
      if (top(0) && top(1) && top(2) && sticks(4) && sticks(7) &&
          all_empty_except({0, 1, 2, 4, 7})) return {pick, 1};
      if (top(0) && top(1) && top(3) && sticks(4) && sticks(7) &&
          all_empty_except({0, 1, 3, 4, 7})) return {axe, 1};
      if (top(1) && top(2) && top(5) && sticks(4) && sticks(7) &&
          all_empty_except({1, 2, 4, 5, 7})) return {axe, 1};
      if (pattern(0, 3, 6)) return {shovel, 1};
      if (pattern(1, 4, 7)) return {sword, 1};
      return {};
    };
    if (const auto out = tool(world::kOakPlanksState, kWoodenPickaxeItem, kWoodenAxeItem,
                              kWoodenShovelItem, kWoodenSwordItem); out.count) return out;
    if (const auto out = tool(world::kStoneState, kStonePickaxeItem, kStoneAxeItem,
                              kStoneShovelItem, kStoneSwordItem); out.count) return out;
    const int occupied = static_cast<int>(std::count_if(table_craft.begin(), table_craft.end(),
                                                        [](const Stack& s) { return s.count != 0; }));
    if (occupied == 4) {
      for (int row = 0; row < 2; ++row) for (int col = 0; col < 2; ++col) {
        const int a = row * 3 + col, b = a + 1, c = a + 3, d = c + 1;
        if (planks(a) && planks(b) && planks(c) && planks(d) &&
            all_empty_except({a, b, c, d})) return {world::kCraftingTableState, 1};
      }
    }
    if (occupied == 2) for (int col = 0; col < 3; ++col) for (int row = 0; row < 2; ++row) {
      const int a = row * 3 + col, b = a + 3;
      if (planks(a) && planks(b) && all_empty_except({a, b})) return {kStickItem, 4};
    }
    return {};
  }

  void consume_craft() {
    auto consume = [](auto& grid) { for (auto& s : grid) {
      if (!s.count) continue;
      if (--s.count <= 0) s = {};
    }};
    if (crafting_table_open) consume(table_craft);
    else consume(craft);
  }

  void craft_into_cursor() {
    const Stack out = result();
    if (!out.count) return;
    if (cursor.count && (cursor.block != out.block || cursor.count + out.count > max_stack(out.block)))
      return;
    consume_craft();
    if (!cursor.count) cursor = {out.block, out.count};
    else cursor.count += out.count;
  }

  void apply(Interaction event) {
    if (event.action == Action::Close) {
      store(cursor);
      cursor = {};
      for (auto& s : craft) {
        if (s.count) store(s);
        s = {};
      }
      for (auto& s : table_craft) {
        if (s.count) store(s);
        s = {};
      }
      crafting_table_open = false;
      return;
    }
    if (event.action == Action::Scroll) {
      selected = (selected + 9 - event.slot % 9) % 9;
      return;
    }
    const int result_slot = crafting_table_open ? 50 : 40;
    if (event.slot == result_slot) {
      if (event.action == Action::Click || event.action == Action::Split) craft_into_cursor();
      else if (event.action == Action::QuickMove) {
        for (int i = 0; i < 256; ++i) {
          const Stack out = result();
          if (!can_fit(out)) break;
          consume_craft();
          Stack copy = out;
          store(copy);
        }
      }
      return;
    }
    Stack* ptr = at(event.slot);
    if (crafting_table_open && event.slot >= 41 && event.slot <= 49)
      ptr = &table_craft[event.slot - 41];
    if (!ptr) return;
    auto& slot = *ptr;
    switch (event.action) {
    case Action::Select:
      if (event.slot < 9) selected = event.slot;
      break;
    case Action::Swap:
      if (event.hotbar >= 0 && event.hotbar < 9) std::swap(slot, slots[event.hotbar]);
      break;
    case Action::QuickMove:
      if (event.slot >= 36) store(slot, 0, 36);
      else if (event.slot < 9) store(slot, 9, 36);
      else store(slot, 0, 9);
      break;
    case Action::Click:
    case Action::Split:
      if (!cursor.count)
        slot.transfer_to(cursor, event.action == Action::Split ? (slot.count+1)/2 : max_stack(slot.block));
      else if (slot.count && slot.block != cursor.block) std::swap(slot, cursor);
      else cursor.transfer_to(slot, event.action == Action::Split ? 1 : max_stack(slot.block));
      break;
    default: break;
    }
  }
};

struct BlockTarget {
  core::BlockPos pos, adjacent;
  world::BlockStateId block;
};

} // namespace facile::server
