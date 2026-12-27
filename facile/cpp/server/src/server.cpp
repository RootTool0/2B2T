#include "facile/server/server.hpp"
#include "facile/core/traversal.hpp"
#include <bit>
#include <unordered_set>
#include <utility>
namespace facile::server {
namespace {
[[nodiscard]] std::uint64_t mesh_hash(const facile::world::ChunkMesh& mesh) {
  std::uint64_t hash = detail::kFnvOffset;
  for (const facile::world::SurfaceVertex& vertex : mesh.vertices) {
    hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(vertex.x));
    hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(vertex.y));
    hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(vertex.z));
    hash = detail::mix64(hash, static_cast<std::uint32_t>(vertex.material));
    if (vertex.material == core::TerrainMaterial::Water) {
      hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(vertex.flow_x));
      hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(vertex.flow_z));
    }
  }
  return hash;
}
std::optional<BlockTarget> pick(const world::ChunkMap& chunks, core::Vec3 feet, float yaw, float pitch) {
  const auto eye = feet + core::Vec3{0, 1.62, 0};
  const core::Vec3 dir{-std::sin(yaw) * std::cos(pitch), -std::sin(pitch),
                       std::cos(yaw) * std::cos(pitch)};
  if (!dir.is_finite()) return {};
  auto previous = core::block_pos_containing(eye);
  return core::traverse_blocks<BlockTarget>(eye, eye + dir * 4.5, 32,
      [&](core::BlockPos pos) -> std::optional<BlockTarget> {
        auto chunk = chunks.get(pos.chunk());
        if (chunk) {
          const auto state = chunk->get_block(pos);
          if (world::heightmap_state(state).blocks_motion_in_heightmap)
            return BlockTarget{pos, previous, state};
        }
        previous = pos;
        return {};
      });
}

void rebuild(const world::ChunkMap& chunks, ChunkArtifact& artifact) {
  using namespace world;
  const auto chunk = chunks.get({artifact.x, artifact.z});
  const auto* floor = chunk->generation_heightmap(HeightmapType::OceanFloorWg);
  artifact.min_height = chunk->min_y() + chunk->height();
  artifact.max_height = chunk->min_y() - 1;
  artifact.average_height = 0;
  artifact.hash = detail::kFnvOffset;
  for (int z = 0; z < 16; ++z) for (int x = 0; x < 16; ++x) {
    const int h = floor->highest_taken(x, z);
    artifact.min_height = std::min(artifact.min_height, h);
    artifact.max_height = std::max(artifact.max_height, h);
    artifact.average_height += h / 256.0;
    artifact.hash = (artifact.hash ^ static_cast<std::uint32_t>(h)) * detail::kFnvPrime;
  }
  auto mesh = mesh_chunk(chunks, *chunk);
  artifact.mesh_hash = mesh_hash(mesh);
  artifact.mesh_vertices = static_cast<std::uint32_t>(mesh.vertex_count());
  artifact.mesh = std::make_shared<const std::vector<facile::core::TerrainVertex>>(
      std::move(mesh.vertices));
  ++artifact.revision;
}
} // namespace

void IntegratedServer::apply_interactions() {
  if (full_ticks_) --full_ticks_;
  auto& chunks = overworld_.chunks();
  const auto feet = player_.pose().position;
  std::unordered_set<std::int64_t> dirty;
  const auto mark = [&](core::BlockPos p) {
    dirty.insert(p.chunk().pack());
    const int lx = p.x & 15, lz = p.z & 15;
    const int west = lx == 0 ? -1 : 0, east = lx == 15 ? 1 : 0;
    const int north = lz == 0 ? -1 : 0, south = lz == 15 ? 1 : 0;
    if (west) dirty.insert(p.offset(-1, 0, 0).chunk().pack());
    if (east) dirty.insert(p.offset(1, 0, 0).chunk().pack());
    if (north) dirty.insert(p.offset(0, 0, -1).chunk().pack());
    if (south) dirty.insert(p.offset(0, 0, 1).chunk().pack());
    if (west && north) dirty.insert(p.offset(-1, 0, -1).chunk().pack());
    if (west && south) dirty.insert(p.offset(-1, 0, 1).chunk().pack());
    if (east && north) dirty.insert(p.offset(1, 0, -1).chunk().pack());
    if (east && south) dirty.insert(p.offset(1, 0, 1).chunk().pack());
  };
  const auto tick = overworld_.tick_count();
  for (auto p : water_.advance(chunks, tick)) mark(p);
  const auto destroy = [&](const BlockTarget& target, bool drops) {
    const auto p = target.pos;
    const auto chunk = chunks.get(p.chunk());
    if (!chunk || p.y < chunk->min_y() || p.y >= chunk->min_y() + chunk->height()) return false;
    if (drops) {
      const auto held = inventory_.slots[inventory_.selected].block;
      const world::BlockStateId drop_id = survival_drop(target.block, held);
      Stack drop{drop_id, drop_id == world::kAirState ? 0 : 1};
      if (drop.count) {
        inventory_.store(drop);
        if (drop.count) {
          full_ticks_ = 35;
          return false;
        }
      }
    }
    chunk->set_block(p, world::kAirState);
    full_ticks_ = 0;
    water_.changed(chunks, p, tick);
    mark(p);
    return true;
  };
  for (const auto& command : interactions_) {
    for (auto event : command.actions) {
      if (event.action != Action::Place && event.action != Action::Break) {
        inventory_.apply(event);
        continue;
      }
      const auto target = pick(chunks, feet, command.input.yaw, command.input.pitch);
      if (!target) continue;
      const bool placing = event.action == Action::Place;
      if (!placing) {
        if (creative()) {
          destroy(*target, false);
          breaking_.reset();
          break_progress_ = 0.0F;
        }
        continue;
      }
      if (placing && target->block == world::kCraftingTableState) {
        inventory_.crafting_table_open = true;
        continue;
      }
      const auto p = placing ? target->adjacent : target->pos;
      const auto chunk = chunks.get(p.chunk());
      if (!chunk || p.y < chunk->min_y() || p.y >= chunk->min_y() + chunk->height()) continue;
      if (placing) {
        auto& hand = inventory_.slots[inventory_.selected];
        const auto old = chunk->get_block(p);
        if (!hand.count || !is_placeable(hand.block) ||
            (old != world::kAirState && !world::is_water(old)))
          continue;
        if (feet.x + 0.3 > p.x && feet.x - 0.3 < p.x + 1 && feet.y + 1.8 > p.y &&
            feet.y < p.y + 1 && feet.z + 0.3 > p.z && feet.z - 0.3 < p.z + 1) continue;
        chunk->set_block(p, hand.block);
        if (!--hand.count) hand = {};
      }
    }
  }
  if (!creative()) {
    const auto target = input_.attack ? pick(chunks, feet, input_.yaw, input_.pitch) : std::nullopt;
    if (!target || target->block == world::kAirState) {
      breaking_.reset();
      breaking_item_ = world::kAirState;
      break_progress_ = 0.0F;
    } else {
      if (!breaking_ || *breaking_ != target->pos) {
        breaking_ = target->pos;
        break_progress_ = 0.0F;
      }
      const auto held = inventory_.slots[inventory_.selected].block;
      if (breaking_item_ != held) {
        breaking_item_ = held;
        break_progress_ = 0.0F;
      }
      break_progress_ += destroy_progress(target->block, held);
      if (break_progress_ >= 1.0F && destroy(*target, true)) {
        breaking_.reset();
        breaking_item_ = world::kAirState;
        break_progress_ = 0.0F;
      }
    }
  } else {
    breaking_.reset();
    breaking_item_ = world::kAirState;
    break_progress_ = 0.0F;
  }
  interactions_.clear();
  for (auto& artifact : committed_artifacts_)
    if (!artifact.revision || dirty.contains(core::ChunkPos{artifact.x, artifact.z}.pack()))
      rebuild(chunks, artifact);
}
IntegratedServer::IntegratedServer(Config config)
    : config_(config), creative_(config.creative), world_(), overworld_("overworld"),
      generator_(config.density_resource.empty()
                     ? facile::world::OverworldGenerator(config.seed, config.worldgen_data)
                      : facile::world::OverworldGenerator::from_resource(
                            config.seed, config.density_resource, config.worldgen_data)),
      controller_([&] {
        facile::core::Controller::Config cc;
        cc.worker_threads = config.worker_threads;
        cc.tick_interval = config.tick_interval;
        cc.max_ticks = config.max_ticks;
        return cc;
      }()),
      commands_(config.max_pending_commands),
      player_({0.0, static_cast<double>(generator_.column_height(0, 0) + 1), 0.0}) {
  lan_ = std::make_unique<LanTransport>();
  initialize_chunks();
}
IntegratedServer::~IntegratedServer() { stop(); }
bool IntegratedServer::open_to_lan(std::uint16_t port, std::string& error) {
  if (!lan_) lan_ = std::make_unique<LanTransport>();
  if (lan_->running() && lan_->port() == port) {
    error.clear();
    return true;
  }
  lan_->stop();
  return lan_->start(port, error);
}
void IntegratedServer::close_lan() {
  if (lan_) lan_->stop();
}
bool IntegratedServer::lan_open() const { return lan_ && lan_->running(); }
std::uint16_t IntegratedServer::lan_port() const { return lan_ ? lan_->port() : 0; }
std::optional<std::uint64_t> IntegratedServer::spawn_cow(core::Vec3 position, int age) {
  if (started_.load(std::memory_order_acquire)) return std::nullopt;
  const std::uint64_t id = next_mob_id_++;
  mobs_.push_back(Cow{id, position, age});
  return id;
}
void IntegratedServer::initialize_chunks() {
  const std::int32_t radius = config_.view_distance < 0 ? 0 : config_.view_distance;
  for (std::int32_t z = -radius; z <= radius; ++z) {
    for (std::int32_t x = -radius; x <= radius; ++x) {
      loaded_chunks_.emplace_back(x, z);
      overworld_.chunks().get_or_create(facile::core::ChunkPos{x, z});
    }
  }
}
void IntegratedServer::interact_with_cow(std::uint64_t id) {
  const auto cow = std::find_if(mobs_.begin(), mobs_.end(),
                                [id](const Cow& mob) { return mob.id == id; });
  if (cow == mobs_.end() || !cow->alive() || cow->is_baby()) return;
  const core::Vec3 eye = player_.pose().position + core::Vec3{0.0, 1.62, 0.0};
  constexpr double entity_interaction_range_with_buffer = 6.0;
  if (cow->current_bounds(cow->position).distance_squared_to_point(eye) >=
      entity_interaction_range_with_buffer * entity_interaction_range_with_buffer)
    return;
  Stack& held = inventory_.slots[inventory_.selected];
  if (held.block != kBucketItem || held.count <= 0) return;
  Stack milk{kMilkBucketItem, 1};
  if (held.count == 1) {
    held = milk;
  } else if (inventory_.can_fit(milk)) {
    --held.count;
    inventory_.store(milk);
  }
}
void IntegratedServer::start() {
  bool expected = false;
  if (!started_.compare_exchange_strong(expected, true))
    return;
  facile::core::Controller::TickPhases phases;
  phases.pre_tick = [this](std::uint64_t /*tick*/, facile::core::Controller& /*controller*/) {
    commands_.drain([this](SimCommand command) {
      if (command.sequence < last_command_sequence_)
        return;
      last_command_sequence_ = command.sequence;
      input_ = command.input;
      if (!command.actions.empty()) interactions_.push_back(command);
      for (const MobDamage& damage : command.mob_damage) mob_damage_.push_back(damage);
      for (const MobInteraction& interaction : command.mob_interactions)
        mob_interactions_.push_back(interaction);
      ++commands_drained_;
    });
    pending_artifacts_.clear();
  };
  phases.simulate = [this](std::uint64_t /*tick*/, facile::core::Controller& controller) {
    // Workers only produce detached artifacts. Authoritative state is untouched
    // until post_simulate commits results in deterministic chunk order.
    const bool grass_cap = config_.density_resource.empty();
    const auto generator = generator_;
    auto group = std::make_shared<facile::core::JobGroup>();
    pending_artifacts_.reserve(loaded_chunks_.size());
    for (std::size_t i = 0; i < loaded_chunks_.size(); ++i) {
      const facile::core::ChunkPos pos = loaded_chunks_[i];
      auto result = std::make_shared<GeneratedResult>();
      const bool cached = i < committed_artifacts_.size() && committed_artifacts_[i].x == pos.x &&
                          committed_artifacts_[i].z == pos.z;
      controller.submit_tracked(group, [generator, pos, cached, grass_cap, result] {
        if (cached) return;
        facile::world::Chunk chunk = generator.generate_chunk(pos);
        generator.decorate_ores(chunk);
        (void)generator.decorate_mineshaft(chunk);
        if (grass_cap) cap_surface(chunk);
        result->chunk = std::move(chunk);
        result->generated = true;
      });
      pending_artifacts_.push_back(PendingArtifact{pos, i, std::move(result)});
    }
    group->wait();
  };
  phases.post_simulate = [this](std::uint64_t /*tick*/, facile::core::Controller& /*controller*/) {
    // The level tick remains the authoritative world-clock hook; parallel work
    // above is committed before any level systems advance.
    overworld_.tick();
    for (Cow& cow : mobs_) cow.tick_age();
    for (const MobDamage& damage : mob_damage_) {
      for (Cow& cow : mobs_) {
        if (cow.id == damage.mob_id) {
          cow.hurt(damage.amount);
          break;
        }
      }
    }
    mob_damage_.clear();
    for (const MobInteraction& interaction : mob_interactions_)
      interact_with_cow(interaction.mob_id);
    mob_interactions_.clear();
    std::erase_if(mobs_, [](const Cow& cow) { return !cow.alive(); });
    committed_artifacts_.resize(pending_artifacts_.size());
    for (const PendingArtifact& pending : pending_artifacts_) {
      if (!pending.result->generated)
        continue;
      committed_artifacts_[pending.index] = ChunkArtifact{pending.pos.x, pending.pos.z};
      overworld_.chunks().put(
          pending.pos, std::make_shared<facile::world::Chunk>(std::move(pending.result->chunk)));
    }
    // Tree canopies can cross chunk boundaries. All neighbors must have terrain first.
    for (const auto& pending : pending_artifacts_)
      if (pending.result->generated) generator_.decorate_trees(overworld_.chunks(), pending.pos);
    apply_interactions();
    const double dt = std::chrono::duration<double>(config_.tick_interval).count();
    player_.apply(input_, dt, generator_, &overworld_.chunks());
    game_time_ += dt;
    std::uint64_t hash = player_.hash();
    for (const Cow& cow : mobs_) {
      hash = detail::mix64(hash, cow.id);
      hash = detail::mix64(hash, detail::hash_double(cow.position.x));
      hash = detail::mix64(hash, detail::hash_double(cow.position.y));
      hash = detail::mix64(hash, detail::hash_double(cow.position.z));
      hash = detail::mix64(hash, static_cast<std::uint64_t>(static_cast<std::uint32_t>(cow.age)));
      hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(cow.health));
      hash = detail::mix64(hash, static_cast<std::uint64_t>(cow.invulnerable_time));
      hash = detail::mix64(hash, static_cast<std::uint64_t>(cow.hurt_time));
      hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(cow.last_hurt));
    }
    hash = detail::mix64(hash, inventory_.selected);
    const auto mix_stack = [&](Stack s) { hash = detail::mix64(hash, s.block * 65ULL + s.count); };
    for (auto slot : inventory_.slots) mix_stack(slot);
    mix_stack(inventory_.cursor);
    for (const ChunkArtifact& artifact : committed_artifacts_) {
      hash = detail::mix64(hash, artifact.hash);
      hash = detail::mix64(hash, artifact.mesh_hash);
      hash = detail::mix64(hash, detail::hash_i32(artifact.min_height));
      hash = detail::mix64(hash, detail::hash_i32(artifact.max_height));
      hash = detail::mix64(hash, detail::hash_double(artifact.average_height));
      hash = detail::mix64(hash, static_cast<std::uint64_t>(artifact.revision));
    }
    state_hash_.store(hash, std::memory_order_release);
  };
  phases.extract = [this](std::uint64_t tick, facile::core::Controller& /*controller*/) {
    WorldSnapshot snapshot;
    snapshot.tick = tick + 1;
    snapshot.game_time = game_time_;
    snapshot.player = player_.pose();
    snapshot.mobs.reserve(mobs_.size());
    for (const Cow& cow : mobs_) snapshot.mobs.push_back(cow.snapshot());
    snapshot.inventory = inventory_;
    snapshot.inventory_full = full_ticks_ > 0;
    snapshot.creative = creative();
    snapshot.target = pick(overworld_.chunks(), snapshot.player.position, input_.yaw, input_.pitch);
    snapshot.breaking = breaking_;
    snapshot.break_progress = break_progress_;
    snapshot.camera_blocks.capture(overworld_.chunks(),
        core::block_pos_containing(snapshot.player.position + core::Vec3{0, 1.62, 0}));
    snapshot.chunks.reserve(committed_artifacts_.size());
    for (const ChunkArtifact& artifact : committed_artifacts_) {
      snapshot.chunks.push_back(
          ChunkSnapshot{artifact.x, artifact.z, artifact.hash, artifact.revision,
                        artifact.min_height, artifact.max_height, artifact.average_height,
                        artifact.mesh_vertices, artifact.mesh_hash, artifact.mesh});
    }
    snapshot.state_hash = state_hash_.load(std::memory_order_acquire);
    snapshots_.publish(std::move(snapshot));
  };
  controller_.start_phased(std::move(phases));
}
void IntegratedServer::stop() {
  close_lan();
  controller_.stop();
  started_.store(false, std::memory_order_release);
}
} // namespace facile::server
