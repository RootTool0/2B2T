#pragma once

#include "facile/core/controller.hpp"
#include "facile/core/message_queue.hpp"
#include "facile/core/snapshot.hpp"
#include "facile/server/simulation.hpp"
#include "facile/server/lan_transport.hpp"
#include "facile/world/generation.hpp"
#include "facile/world/level.hpp"
#include "facile/world/water.hpp"
#include "facile/world/world.hpp"

#include <chrono>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace facile::server {

// Single-player simulation thread. A controller core owns the four tick phases:
// input ingest, worker-scheduled artifact generation, authoritative commit and
// immutable snapshot publication. Presentation never mutates this state.
class IntegratedServer {
public:
  struct Config {
    std::size_t worker_threads = 0;              // 0 => auto
    std::uint64_t max_ticks = 0;                 // 0 => run until stop()
    std::chrono::milliseconds tick_interval{50}; // 20 TPS by default
    std::int64_t seed = 1;
    bool creative = false;
    std::filesystem::path density_resource;
    std::filesystem::path worldgen_data;
    std::int32_t view_distance = 2;         // chunk radius used by the vertical slice
    std::size_t max_pending_commands = 256; // 0 => unbounded
  };

  using SnapshotPtr = std::shared_ptr<const WorldSnapshot>;

  explicit IntegratedServer(Config config = {});
  ~IntegratedServer();

  void start();
  void stop();
  void set_paused(bool paused) { controller_.set_paused(paused); }
  void set_creative(bool creative) { creative_.store(creative, std::memory_order_relaxed); }
  [[nodiscard]] bool creative() const { return creative_.load(std::memory_order_relaxed); }
  [[nodiscard]] bool open_to_lan(std::uint16_t port, std::string& error);
  void close_lan();
  [[nodiscard]] bool lan_open() const;
  [[nodiscard]] std::uint16_t lan_port() const;

  [[nodiscard]] bool running() const { return controller_.running(); }
  [[nodiscard]] bool paused() const { return controller_.paused(); }
  [[nodiscard]] std::uint64_t ticks() const { return controller_.current_tick(); }
  [[nodiscard]] facile::core::Controller::Stats stats() const { return controller_.stats(); }

  facile::world::World& world() { return world_; }
  facile::world::Level& overworld() { return overworld_; }
  [[nodiscard]] const facile::world::Level& overworld() const { return overworld_; }

  // Mobs are added before start so the simulation thread owns all later mutation.
  [[nodiscard]] std::optional<std::uint64_t> spawn_cow(core::Vec3 position, int age = 0);

  [[nodiscard]] facile::core::MessageQueue<SimCommand>& commands() { return commands_; }
  [[nodiscard]] facile::core::SnapshotBuffer<WorldSnapshot>& snapshots() { return snapshots_; }
  [[nodiscard]] SnapshotPtr latest_snapshot() { return snapshots_.latest(); }
  [[nodiscard]] LocalPlayer& player() { return player_; }
  [[nodiscard]] const LocalPlayer& player() const { return player_; }
  [[nodiscard]] Inventory& inventory() { return inventory_; }
  [[nodiscard]] std::uint64_t state_hash() const {
    return state_hash_.load(std::memory_order_acquire);
  }
  [[nodiscard]] std::uint64_t commands_drained() const {
    return commands_drained_.load(std::memory_order_relaxed);
  }

private:
  struct GeneratedResult {
    facile::world::Chunk chunk;
    bool generated = false;
  };

  struct PendingArtifact {
    facile::core::ChunkPos pos;
    std::size_t index = 0;
    std::shared_ptr<GeneratedResult> result;
  };

  void initialize_chunks();
  void apply_interactions();
  void interact_with_cow(std::uint64_t id);

  Config config_;
  std::atomic<bool> creative_{false};
  facile::world::World world_;
  facile::world::Level overworld_{"overworld"};
  facile::world::OverworldGenerator generator_;
  facile::core::Controller controller_;
  facile::core::MessageQueue<SimCommand> commands_;
  facile::core::SnapshotBuffer<WorldSnapshot> snapshots_;
  LocalPlayer player_;
  std::vector<Cow> mobs_;
  std::uint64_t next_mob_id_ = 1;
  std::vector<facile::core::ChunkPos> loaded_chunks_;
  std::vector<PendingArtifact> pending_artifacts_;
  std::vector<ChunkArtifact> committed_artifacts_;
  InputState input_{};
  Inventory inventory_;
  std::optional<core::BlockPos> breaking_;
  world::BlockStateId breaking_item_ = world::kAirState;
  float break_progress_ = 0.0F;
  world::WaterTicks water_;
  std::vector<SimCommand> interactions_;
  std::vector<MobDamage> mob_damage_;
  std::vector<MobInteraction> mob_interactions_;
  int full_ticks_ = 0;
  std::uint64_t last_command_sequence_ = 0;
  std::atomic<std::uint64_t> commands_drained_{0};
  double game_time_ = 0.0;
  std::atomic<std::uint64_t> state_hash_{0};
  std::atomic<bool> started_{false};
  std::unique_ptr<LanTransport> lan_;
};

} // namespace facile::server
