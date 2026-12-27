#include "facile/server/server.hpp"
#include "facile/server/mob.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

namespace {
using namespace facile;
using namespace facile::server;

bool inventory_moves() {
  Inventory inv;
  inv.apply({Action::Split, 0});
  inv.apply({Action::Split, 9});
  if (inv.cursor.count != 15 || inv.slots[0].count != 16 || inv.slots[9].count != 1) return false;
  inv.apply({Action::Click, 1});
  inv.apply({Action::Close});
  if (inv.cursor.count || inv.slots[1].block != world::kGrassState ||
      inv.slots[3].block != world::kDirtState || inv.slots[3].count != 32) return false;
  inv.apply({Action::QuickMove, 1});
  inv.apply({Action::Swap, 9, 8});
  inv.apply({Action::Scroll, 1});
  if (inv.selected != 8 || inv.slots[8].count != 16 || inv.slots[9].count || inv.slots[1].count)
    return false;
  inv.slots.fill({world::kStoneState, 64});
  inv.slots[7].count = 63;
  Stack extra{world::kStoneState, 2};
  inv.store(extra);
  return inv.slots[7].count == 64 && extra.count == 1;
}

bool edit_blocks() {
  IntegratedServer::Config cfg;
  cfg.creative = true;
  cfg.worker_threads = 2;
  cfg.view_distance = 1;
  cfg.max_ticks = 3;
  cfg.density_resource = std::filesystem::path(__FILE__).parent_path() /
      "fixtures/worldgen_base/data/minecraft/worldgen/density_function/overworld/final_density.json";
  IntegratedServer game(cfg);
  game.player() = LocalPlayer({.5, 64, .5});
  // All commands arrive before tick one. Later ticks must retain both edits without replaying input.
  SimCommand cmd;
  cmd.input.pitch = .65F;
  cmd.actions = {{Action::Break}};
  if (!game.commands().try_push(cmd)) return false;
  cmd.sequence++;
  cmd.input.pitch = 1.55F;
  cmd.actions = {{Action::Place}}; // would overlap the player's feet
  if (!game.commands().try_push(cmd)) return false;
  cmd.sequence++;
  cmd.input.yaw = 1.5707963F;
  cmd.input.pitch = .65F;
  cmd.actions = {{Action::Select, 1}, {Action::Place}};
  if (!game.commands().try_push(cmd)) return false;
  game.start();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (game.running() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  game.stop();
  const auto s = game.latest_snapshot();
  if (!s || s->tick != 3 || s->inventory.slots[0].count != 32 || s->inventory.slots[1].count != 31 ||
       s->inventory.slots[2].count != 32 || !s->target || s->target->pos != core::BlockPos{-2,64,0} ||
      s->target->block != world::kDirtState) return false;
  auto& chunks = game.overworld().chunks();
  if (!s->camera_blocks({-2,64,0}) || s->camera_blocks({0,63,2}) || !s->camera_blocks({0,62,2}))
    return false;
  const auto origin = chunks.get({0,0});
  if (origin->get_block({0,63,2}) != world::kAirState ||
      origin->generation_heightmap(world::HeightmapType::WorldSurfaceWg)->highest_taken(0,2) != 62)
    return false;
  for (const auto& c : s->chunks) {
    if (c.x == 0 && c.z == 0 && (c.min_height != 62 || c.mesh_vertices != 259*6)) return false;
    // The adjacent chunk gains the wall of the hole and the four sides of the placed block.
    if (c.x == -1 && c.z == 0 && (c.max_height != 64 || c.mesh_vertices != 261*6)) return false;
    if ((c.x != 0 || c.z != 0) && (c.x != -1 || c.z != 0) && c.revision != 1) {
      std::cerr << "interior block edits rebuilt an unrelated chunk mesh\n";
      return false;
    }
  }
  return s->chunks.size() == 9;
}

bool cow_dimensions_and_bounds() {
  const core::Vec3 feet{4.0, 70.0, -2.0};
  const auto adult = Cow::bounds(feet);
  const auto baby = Cow::bounds(feet, true);
  const auto adult_size = adult.size();
  const auto baby_size = baby.size();
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  return near(adult_size.x, 0.9) && near(adult_size.y, 1.4) && near(adult_size.z, 0.9) &&
         near(baby_size.x, 0.45) && near(baby_size.y, 0.7) && near(baby_size.z, 0.45) &&
         near(adult.min_x, 3.55) && near(adult.min_y, feet.y) && near(adult.max_z, -1.55) &&
         near(baby.min_x, 3.775) && near(baby.min_y, feet.y) && near(baby.max_z, -1.775) &&
         near(Cow::dimensions().eye_height, 1.3) && near(Cow::dimensions(true).eye_height, 0.69);
}

bool cow_age_grows_and_cooldown_counts_down() {
  Cow calf;
  calf.age = -2;
  if (!calf.is_baby() || calf.current_dimensions().height != 0.7) return false;
  calf.tick_age();
  if (calf.age != -1 || !calf.is_baby()) return false;
  calf.tick_age();
  if (calf.age != 0 || calf.is_baby() || calf.current_dimensions().height != 1.4) return false;

  calf.age = 2;
  calf.tick_age();
  if (calf.age != 1) return false;
  calf.tick_age();
  calf.tick_age();
  return calf.age == 0;
}

bool cow_snapshot_preserves_identity_and_pose() {
  Cow cow;
  cow.id = 42;
  cow.position = {3.5, 68.0, -1.25};
  cow.age = -20;
  WorldSnapshot world_snapshot;
  world_snapshot.mobs.push_back(cow.snapshot());
  const auto& mob = world_snapshot.mobs.front();
  const auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  return mob.id == 42 && mob.kind == MobKind::Cow && mob.age == -20 &&
         near(mob.position.x, 3.5) && near(mob.position.y, 68.0) && near(mob.position.z, -1.25) &&
         near(mob.dimensions.height, 0.7) && near(mob.bounds.min_x, 3.275) &&
         near(mob.bounds.max_y, 68.7);
}

bool cow_damage_reduces_health_and_removes_dead_cows() {
  IntegratedServer::Config cfg;
  cfg.worker_threads = 2;
  cfg.view_distance = 0;
  cfg.max_ticks = 1;
  cfg.density_resource = std::filesystem::path(__FILE__).parent_path() /
      "fixtures/worldgen_base/data/minecraft/worldgen/density_function/overworld/final_density.json";
  IntegratedServer game(cfg);
  const auto wounded = game.spawn_cow({1, 70, 1});
  const auto doomed = game.spawn_cow({2, 70, 2});
  if (!wounded || !doomed) return false;
  SimCommand command;
  command.mob_damage = {{*wounded, 3.5F}, {*wounded, 3.0F}, {*wounded, 5.0F},
                        {*wounded, -1.0F}, {*doomed, 10.0F}};
  if (!game.commands().try_push(command)) return false;
  game.start();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (game.running() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  game.stop();
  const auto snapshot = game.latest_snapshot();
  return snapshot && snapshot->mobs.size() == 1 && snapshot->mobs.front().id == *wounded &&
         std::abs(snapshot->mobs.front().health - 5.0F) < 1e-6F &&
         snapshot->mobs.front().invulnerable_time == 20 && snapshot->mobs.front().hurt_time == 10;
}

bool cow_damage_cooldown_expires_after_ten_ticks() {
  Cow cow;
  if (!cow.hurt(2.0F) || cow.hurt(1.0F) || cow.health != 8.0F) return false;
  for (int tick = 0; tick < 9; ++tick) cow.tick_age();
  if (cow.invulnerable_time != 11 || cow.hurt_time != 1 || cow.hurt(1.0F)) return false;
  cow.tick_age();
  if (cow.invulnerable_time != 10 || cow.hurt_time != 0) return false;
  return cow.hurt(1.0F) && cow.health == 7.0F && cow.invulnerable_time == 20 && cow.hurt_time == 10;
}

bool adult_cow_milking_consumes_bucket_from_selected_stack() {
  IntegratedServer::Config cfg;
  cfg.worker_threads = 2;
  cfg.view_distance = 0;
  cfg.max_ticks = 1;
  cfg.density_resource = std::filesystem::path(__FILE__).parent_path() /
      "fixtures/worldgen_base/data/minecraft/worldgen/density_function/overworld/final_density.json";
  IntegratedServer game(cfg);
  const auto adult = game.spawn_cow({1, 70, 1});
  const auto calf = game.spawn_cow({2, 70, 2}, -100);
  const auto distant_adult = game.spawn_cow({30, 70, 0});
  if (!adult || !calf || !distant_adult) return false;
  game.inventory().selected = 3;
  game.inventory().slots[3] = {kBucketItem, 2};
  SimCommand command;
  command.mob_interactions = {{*adult}, {*calf}, {*distant_adult}};
  if (!game.commands().try_push(command)) return false;
  game.start();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (game.running() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  game.stop();
  const auto snapshot = game.latest_snapshot();
  return snapshot && snapshot->mobs.size() == 3 &&
         snapshot->inventory.slots[3].block == kBucketItem &&
         snapshot->inventory.slots[3].count == 1 &&
         snapshot->inventory.slots[4].block == kMilkBucketItem &&
         snapshot->inventory.slots[4].count == 1;
}

bool server_ticks_and_publishes_spawned_cow() {
  IntegratedServer::Config cfg;
  cfg.worker_threads = 2;
  cfg.view_distance = 0;
  cfg.max_ticks = 3;
  cfg.density_resource = std::filesystem::path(__FILE__).parent_path() /
      "fixtures/worldgen_base/data/minecraft/worldgen/density_function/overworld/final_density.json";
  IntegratedServer game(cfg);
  const auto id = game.spawn_cow({2.5, 70.0, -3.5}, -2);
  if (!id || *id != 1) return false;
  game.start();
  if (game.spawn_cow({0, 70, 0})) {
    game.stop();
    return false;
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (game.running() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  game.stop();
  const auto snapshot = game.latest_snapshot();
  if (!snapshot || snapshot->tick != 3 || snapshot->mobs.size() != 1) return false;
  const auto& cow = snapshot->mobs.front();
  return cow.id == *id && cow.age == 0 && cow.kind == MobKind::Cow &&
         cow.position.x == 2.5 && cow.position.y == 70.0 && cow.position.z == -3.5 &&
         cow.dimensions.height == 1.4;
}

bool mining_rules() {
  const float fist = destroy_progress(world::kStoneState, world::kAirState);
  const float wood_pick = destroy_progress(world::kStoneState, kWoodenPickaxeItem);
  const float stone_pick = destroy_progress(world::kStoneState, kStonePickaxeItem);
  if (std::abs(fist - 1.0F / 1.5F / 100.0F) > 1e-7F ||
      std::abs(wood_pick - 2.0F / 1.5F / 30.0F) > 1e-7F ||
      std::abs(stone_pick - 4.0F / 1.5F / 30.0F) > 1e-7F ||
       destroy_progress(world::kLavaState, kStonePickaxeItem) != 0.0F ||
       destroy_progress(world::kOakLeavesState, world::kAirState) <= 0.0F ||
       block_hardness(world::kRedMushroomState) != 0.0F ||
       destroy_progress(world::kIronOreState, kWoodenPickaxeItem) >=
           destroy_progress(world::kIronOreState, kStonePickaxeItem) ||
       survival_drop(world::kIronOreState, kWoodenPickaxeItem) != world::kAirState ||
       survival_drop(world::kIronOreState, kStonePickaxeItem) != world::kIronOreState ||
       survival_drop(world::kStoneState, kWoodenPickaxeItem) != world::kCobblestoneState ||
       survival_drop(world::kOakLeavesState, world::kAirState) != world::kAirState ||
       survival_drop(world::kStoneState, world::kAirState) != world::kAirState ||
       destroy_stage(0.01F) != 0 || destroy_stage(0.19F) != 1 ||
       destroy_stage(0.99F) != 9 || destroy_stage(1.2F) != 9) {
    std::cerr << "survival mining rules do not match Horizon's hardness and tool progress\n";
    return false;
  }
  IntegratedServer::Config cfg;
  cfg.worker_threads = 2;
  cfg.view_distance = 1;
  cfg.max_ticks = 5;
  cfg.density_resource = std::filesystem::path(__FILE__).parent_path() /
      "fixtures/worldgen_base/data/minecraft/worldgen/density_function/overworld/final_density.json";
  IntegratedServer game(cfg);
  game.player() = LocalPlayer({.5, 64, .5});
  for (std::uint64_t sequence = 1; sequence <= cfg.max_ticks; ++sequence) {
    SimCommand command;
    command.sequence = sequence;
    command.input.yaw = 1.5707963F;
    command.input.pitch = .65F;
    command.input.attack = true;
    if (!game.commands().try_push(command)) return false;
  }
  game.start();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (game.running() && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  game.stop();
  const auto snapshot = game.latest_snapshot();
  if (!snapshot || !snapshot->target || !snapshot->breaking ||
      *snapshot->breaking != snapshot->target->pos || snapshot->break_progress <= 0.0F ||
      snapshot->break_progress >= 1.0F) {
    std::cerr << "server did not retain survival mining progress while attack was held\n";
    return false;
  }

  cfg.max_ticks = 24;
  IntegratedServer leaves(cfg);
  leaves.player() = LocalPlayer({.5, 64, .5});
  leaves.overworld().chunks().get_or_create({-1, 0})->set_block({-2, 65, 0}, world::kOakLeavesState);
  for (std::uint64_t sequence = 1; sequence <= cfg.max_ticks; ++sequence) {
    SimCommand command;
    command.sequence = sequence;
    command.input.yaw = 1.5707963F;
    command.input.attack = true;
    if (!leaves.commands().try_push(command)) return false;
  }
  leaves.start();
  const auto leaves_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (leaves.running() && std::chrono::steady_clock::now() < leaves_deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  leaves.stop();
  const auto leaf_chunk = leaves.overworld().chunks().get({-1, 0});
  if (!leaf_chunk || leaf_chunk->get_block({-2, 65, 0}) != world::kAirState) {
    std::cerr << "survival attack did not remove oak leaves\n";
    return false;
  }
  return true;
}

bool solid_ceiling() {
  world::ChunkMap chunks;
  auto chunk = chunks.get_or_create({0,0});
  chunk->set_block({1,63,1}, world::kStoneState);
  chunk->set_block({1,66,1}, world::kDirtState);
  LocalPlayer player({1.5,64,1.5});
  world::OverworldGenerator terrain(1);
  player.apply({.jump=true}, .05, terrain, &chunks);
  if (std::abs(player.pose().position.y - 64.2) > 1e-6) return false;
  chunk->set_block({1,63,1}, world::kAirState);
  for (int i = 0; i < 4; ++i) player.apply({}, .05, terrain, &chunks);
  return player.pose().position.y < 64 && !player.pose().on_ground;
}

bool crafting_and_fall_damage() {
  Inventory inv;
  inv.slots.fill({});
  inv.slots[0] = {world::kOakLogState, 1};
  inv.apply({Action::Click, 0});
  inv.apply({Action::Click, 36});
  const auto planks = inv.result();
  if (planks.block != world::kOakPlanksState || planks.count != 4) { std::cerr << "fail 1: " << planks.block << " " << planks.count << "\n"; return false; }
  inv.apply({Action::Click, 40});
  if (inv.cursor.block != world::kOakPlanksState || inv.cursor.count != 4 || inv.result().count)
    { std::cerr << "fail 2\n"; return false; }
  // Two vertical planks craft four sticks; a full 2x2 grid crafts a table.
  inv.cursor = {};
  inv.craft = std::array<Stack, 4>{Stack{world::kOakPlanksState, 1}, Stack{}, Stack{world::kOakPlanksState, 1}, Stack{}};
  const auto sticks = inv.result();
  if (sticks.block != kStickItem || sticks.count != 4) { std::cerr << "fail 3: " << sticks.block << " " << sticks.count << "\n"; return false; }
  inv.apply({Action::QuickMove, 40});
  if (inv.result().count) { std::cerr << "fail 4\n"; return false; }
  int found_sticks = 0;
  for (const auto& s : inv.slots)
    if (s.block == kStickItem) found_sticks += s.count;
  if (found_sticks != 4) { std::cerr << "fail 5: " << found_sticks << "\n"; return false; }
  inv.craft = std::array<Stack, 4>{Stack{world::kOakPlanksState, 2}, Stack{world::kOakPlanksState, 1},
                                   Stack{world::kOakPlanksState, 1}, Stack{world::kOakPlanksState, 1}};
  inv.apply({Action::Click, 40});
  if (inv.cursor.block != world::kCraftingTableState || inv.cursor.count != 1) { std::cerr << "fail 6: " << inv.cursor.block << " " << inv.cursor.count << "\n"; return false; }
  // Closing the panel returns cursor and leftover grid items to storage.
  inv.apply({Action::Close});
  if (inv.cursor.count || inv.craft[0].count || inv.craft[1].count || inv.craft[2].count ||
      inv.craft[3].count) { std::cerr << "fail 7\n"; return false; }
  // Non-block items cannot be placed in the world.
  if (is_placeable(kStickItem) || !is_placeable(world::kOakPlanksState)) { std::cerr << "fail 8\n"; return false; }

  inv = Inventory{};
  inv.slots.fill({});
  inv.crafting_table_open = true;
  inv.table_craft[0] = {world::kStoneState, 1};
  inv.table_craft[1] = {world::kStoneState, 1};
  inv.table_craft[2] = {world::kStoneState, 1};
  inv.table_craft[4] = {kStickItem, 1};
  inv.table_craft[7] = {kStickItem, 1};
  if (inv.result().block != kStonePickaxeItem || inv.result().count != 1) {
    std::cerr << "3x3 workbench pickaxe recipe did not match\n";
    return false;
  }
  inv.apply({Action::Click, 50});
  if (inv.cursor.block != kStonePickaxeItem || inv.table_craft[0].count ||
      inv.table_craft[1].count || inv.table_craft[2].count || inv.table_craft[4].count ||
      inv.table_craft[7].count) {
    std::cerr << "workbench result did not consume its ingredients\n";
    return false;
  }
  inv.apply({Action::Close});
  if (inv.crafting_table_open || inv.cursor.count || inv.table_craft[0].count)
    { std::cerr << "workbench close did not return items\n"; return false; }

  inv = Inventory{};
  inv.table_craft[1] = {world::kOakPlanksState, 1};
  inv.table_craft[4] = {kStickItem, 1};
  inv.table_craft[7] = {kStickItem, 1};
  if (inv.table_result().block != kWoodenSwordItem) {
    std::cerr << "wooden sword recipe did not match\n";
    return false;
  }
  inv.table_craft[1] = {world::kStoneState, 1};
  if (inv.table_result().block != kStoneSwordItem) {
    std::cerr << "stone sword recipe did not match\n";
    return false;
  }

  // The sword's vertical pattern must not be confused with the shovel's left-column pattern.
  inv = Inventory{};
  inv.crafting_table_open = true;
  inv.table_craft[0] = {world::kOakPlanksState, 1};
  inv.table_craft[3] = {kStickItem, 1};
  inv.table_craft[6] = {kStickItem, 1};
  if (inv.table_result().block != kWoodenShovelItem) {
    std::cerr << "wooden shovel recipe did not match\n";
    return false;
  }
  inv = Inventory{};
  inv.crafting_table_open = true;
  inv.table_craft[0] = {world::kOakPlanksState, 1};
  inv.table_craft[1] = {world::kOakPlanksState, 1};
  inv.table_craft[3] = {world::kOakPlanksState, 1};
  inv.table_craft[4] = {kStickItem, 1};
  inv.table_craft[7] = {kStickItem, 1};
  if (inv.table_result().block != kWoodenAxeItem) {
    std::cerr << "wooden axe recipe did not match\n";
    return false;
  }

  world::ChunkMap chunks;
  auto chunk = chunks.get_or_create({0, 0});
  chunk->set_block({1, 63, 1}, world::kStoneState);
  world::OverworldGenerator terrain(1);
  LocalPlayer tall({1.5, 76.0, 1.5});
  for (int i = 0; i < 160; ++i) tall.apply({}, .05, terrain, &chunks);
  if (!tall.pose().on_ground || tall.pose().health >= 12.0F || tall.pose().health <= 8.0F)
    { std::cerr << "fail 9 health=" << tall.pose().health << " y=" << tall.pose().position.y << " ground=" << tall.pose().on_ground << "\n"; return false; }
  LocalPlayer small({1.5, 66.0, 1.5});
  for (int i = 0; i < 80; ++i) small.apply({}, .05, terrain, &chunks);
  if (!small.pose().on_ground || small.pose().health != 20.0F) { std::cerr << "fail 10 health=" << small.pose().health << " y=" << small.pose().position.y << "\n"; return false; }
  return true;
}
} // namespace

int main() {
  if (!cow_dimensions_and_bounds() || !cow_age_grows_and_cooldown_counts_down() ||
      !cow_snapshot_preserves_identity_and_pose() || !server_ticks_and_publishes_spawned_cow() ||
      !cow_damage_reduces_health_and_removes_dead_cows() ||
      !cow_damage_cooldown_expires_after_ten_ticks() ||
      !adult_cow_milking_consumes_bucket_from_selected_stack()) {
    std::cerr << "cow dimensions, bounds, age, or snapshot failed\n";
    return 1;
  }
  using namespace std::chrono_literals;
  if (!inventory_moves()) { std::cerr << "inventory transfers failed\n"; return 3; }
  if (!edit_blocks()) { std::cerr << "block edit or boundary mesh failed\n"; return 4; }
  if (!solid_ceiling()) { std::cerr << "collision with edited blocks failed\n"; return 5; }
  if (!mining_rules()) return 7;
  if (!crafting_and_fall_damage()) { std::cerr << "crafting or fall damage failed\n"; return 6; }
  facile::server::IntegratedServer::Config cfg;
  cfg.worker_threads = 2;
  cfg.max_ticks = 5;
  facile::server::IntegratedServer server(cfg);
  server.start();
  const auto deadline = std::chrono::steady_clock::now() + 120s;
  while (server.running() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(2ms);
  }
  server.stop();
  if (server.stats().ticks_executed != 5) {
    std::cerr << "expected 5 ticks, got " << server.stats().ticks_executed << "\n";
    return 1;
  }
  if (server.overworld().tick_count() != 5) {
    std::cerr << "expected level ticks 5, got " << server.overworld().tick_count() << "\n";
    return 1;
  }
  IntegratedServer lan_host;
  std::string lan_error;
  if (!lan_host.open_to_lan(0, lan_error) || !lan_host.lan_open() || lan_host.lan_port() == 0) {
    std::cerr << "LAN listener did not bind an ephemeral port: " << lan_error << "\n";
    return 8;
  }
  if (!lan_host.open_to_lan(lan_host.lan_port(), lan_error)) {
    std::cerr << "opening the existing LAN port was not idempotent: " << lan_error << "\n";
    return 9;
  }
  lan_host.close_lan();
  if (lan_host.lan_open() || lan_host.lan_port() != 0) {
    std::cerr << "LAN listener did not close cleanly\n";
    return 10;
  }
  std::cout << "ok\n";
  return 0;
}
