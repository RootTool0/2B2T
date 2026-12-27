#pragma once
#include "facile/core/block_box_iter.hpp"
#include "facile/core/terrain_vertex.hpp"
#include "facile/core/vec3.hpp"
#include "facile/server/inventory.hpp"
#include "facile/server/mob.hpp"
#include "facile/world/chunk_map.hpp"
#include "facile/world/chunk.hpp"
#include "facile/world/generation.hpp"
#include "facile/world/water.hpp"
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
namespace facile::server {
// Authoritative simulation-facing types. Values crossing the snapshot boundary
// are plain data and must remain immutable once published.
struct InputState {
  double forward = 0.0;
  double strafe = 0.0;
  bool jump = false;
  bool sprint = false;
  bool attack = false;
  float yaw = 0.0F;
  float pitch = 0.0F;
};
struct MobDamage {
  std::uint64_t mob_id = 0;
  float amount = 0.0F;
};
struct MobInteraction {
  std::uint64_t mob_id = 0;
};
struct SimCommand {
  std::uint64_t sequence = 0;
  InputState input{};
  std::vector<Interaction> actions;
  std::vector<MobDamage> mob_damage;
  std::vector<MobInteraction> mob_interactions;
};
struct PlayerPose {
  facile::core::Vec3 position{0.0, 64.0, 0.0};
  facile::core::Vec3 velocity{};
  float yaw = 0.0F;
  float pitch = 0.0F;
  bool on_ground = true;
  float health = 20.0F;
};
struct ChunkArtifact {
  std::int32_t x = 0;
  std::int32_t z = 0;
  std::uint64_t hash = 0;
  std::uint32_t revision = 0;
  std::int32_t min_height = 0;
  std::int32_t max_height = 0;
  double average_height = 0.0;
  std::uint32_t mesh_vertices = 0;
  std::uint64_t mesh_hash = 0;
  std::shared_ptr<const std::vector<facile::core::TerrainVertex>> mesh;
};
struct ChunkSnapshot {
  std::int32_t x = 0;
  std::int32_t z = 0;
  std::uint64_t hash = 0;
  std::uint32_t revision = 0;
  std::int32_t min_height = 0;
  std::int32_t max_height = 0;
  double average_height = 0.0;
  std::uint32_t mesh_vertices = 0;
  std::uint64_t mesh_hash = 0;
  std::shared_ptr<const std::vector<facile::core::TerrainVertex>> mesh;
};
// Four blocks of zoom, the camera corners and one tick of interpolation.
struct CameraBlocks {
  static constexpr int radius = 6, side = 2 * radius + 1;
  core::BlockPos origin;
  std::bitset<side * side * side> solid;
  std::array<std::uint8_t, side * side * side> water{};

  void capture(const world::ChunkMap& chunks, core::BlockPos eye) {
    origin = eye.offset(-radius, -radius, -radius);
    solid.reset();
    water.fill(0);
    for (int z = 0; z < side; ++z) for (int x = 0; x < side; ++x) {
      const auto p = origin.offset(x, 0, z);
      const auto chunk = chunks.get(p.chunk());
      if (!chunk) continue;
      for (int y = 0; y < side; ++y) {
        const auto i = (z * side + x) * side + y;
        const auto state = chunk->get_block(p.offset(0,y,0));
        solid[i] = world::heightmap_state(state).blocks_motion_in_heightmap;
        if (world::is_water(state)) water[i] = static_cast<std::uint8_t>(
            world::is_water(chunk->get_block(p.offset(0,y+1,0))) ? 9 : world::water_amount(state));
      }
    }
  }

  bool submerged(core::Vec3 eye) const {
    const auto p = core::block_pos_containing(eye);
    const int x = p.x - origin.x, y = p.y - origin.y, z = p.z - origin.z;
    if (x < 0 || y < 0 || z < 0 || x >= side || y >= side || z >= side) return false;
    const int amount = water[(z * side + x) * side + y];
    return amount && eye.y - p.y < amount / 9.F;
  }

  bool operator()(core::BlockPos p) const {
    const int x = p.x - origin.x, y = p.y - origin.y, z = p.z - origin.z;
    return x >= 0 && y >= 0 && z >= 0 && x < side && y < side && z < side &&
           solid[(z * side + x) * side + y];
  }
};
struct WorldSnapshot {
  std::uint64_t tick = 0;
  double game_time = 0.0;
  PlayerPose player{};
  std::vector<MobSnapshot> mobs;
  std::vector<ChunkSnapshot> chunks;
  std::uint64_t state_hash = 0;
  Inventory inventory;
  std::optional<BlockTarget> target;
  std::optional<core::BlockPos> breaking;
  float break_progress = 0.0F;
  bool inventory_full = false;
  bool creative = false;
  CameraBlocks camera_blocks;
};
namespace detail {
inline constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
[[nodiscard]] inline std::uint64_t mix64(std::uint64_t hash, std::uint64_t value) {
  for (int i = 0; i < 8; ++i) {
    hash ^= value & 0xFFULL;
    hash *= kFnvPrime;
    value >>= 8;
  }
  return hash;
}
[[nodiscard]] inline std::uint64_t hash_double(double value) {
  return std::bit_cast<std::uint64_t>(value);
}
[[nodiscard]] inline std::uint64_t hash_i32(std::int32_t value) {
  return static_cast<std::uint64_t>(static_cast<std::uint32_t>(value));
}
} // namespace detail
[[nodiscard]] inline std::uint64_t chunk_hash(std::int64_t seed, std::int32_t x, std::int32_t z,
                                              std::uint32_t revision) {
  std::uint64_t hash = detail::kFnvOffset;
  hash = detail::mix64(hash, static_cast<std::uint64_t>(seed));
  hash = detail::mix64(hash, detail::hash_i32(x));
  hash = detail::mix64(hash, detail::hash_i32(z));
  hash = detail::mix64(hash, static_cast<std::uint64_t>(revision));
  return hash;
}
[[nodiscard]] inline std::uint64_t pose_hash(const PlayerPose& pose) {
  std::uint64_t hash = detail::kFnvOffset;
  hash = detail::mix64(hash, detail::hash_double(pose.position.x));
  hash = detail::mix64(hash, detail::hash_double(pose.position.y));
  hash = detail::mix64(hash, detail::hash_double(pose.position.z));
  hash = detail::mix64(hash, detail::hash_double(pose.velocity.x));
  hash = detail::mix64(hash, detail::hash_double(pose.velocity.y));
  hash = detail::mix64(hash, detail::hash_double(pose.velocity.z));
  hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(pose.yaw));
  hash = detail::mix64(hash, std::bit_cast<std::uint32_t>(pose.pitch));
  hash = detail::mix64(hash, pose.on_ground ? 1ULL : 0ULL);
  return hash;
}
// Player travel follows Horizon's living_air::travel_in_air tick order.
class LocalPlayer {
public:
  explicit LocalPlayer(facile::core::Vec3 spawn = {0.0, 64.0, 0.0}) { pose_.position = spawn; }
  void apply(const InputState& input, double dt, const facile::world::OverworldGenerator& terrain,
             const world::ChunkMap* chunks = nullptr) {
    pose_.yaw = input.yaw;
    pose_.pitch = input.pitch;
    // Horizon's Entity.getInputVector normalizes above unit length and rotates
    // (strafe, forward) by yaw. Inputs are held per server tick, as in vanilla.
    double strafe = input.strafe;
    double forward = input.forward;
    const double input_length_sq = strafe * strafe + forward * forward;
    if (input_length_sq < 1.0e-7) {
      strafe = 0.0;
      forward = 0.0;
    } else if (input_length_sq > 1.0) {
      const double inverse_length = 1.0 / std::sqrt(input_length_sq);
      strafe *= inverse_length;
      forward *= inverse_length;
    }
    const double c = std::cos(static_cast<double>(pose_.yaw));
    const double s = std::sin(static_cast<double>(pose_.yaw));
    const double dx = strafe * c - forward * s;
    const double dz = forward * c + strafe * s;
    constexpr double kHalfWidth = 0.3;
    constexpr double kStepHeight = 0.6;
    constexpr double kGravity = 0.08;
    constexpr double kJumpSpeed = 0.42;
    constexpr double kGroundFriction = 0.6;
    constexpr double kAirDrag = 0.91;
    constexpr double kVerticalDrag = 0.98;
    constexpr double kWalkSpeed = 0.1;
    constexpr double kSprintSpeed = 0.13;
    constexpr double height = 1.8;
    const auto floor_at = [&](double x, double z) {
      double floor = -64.0;
      for (double ox : {-kHalfWidth, kHalfWidth - core::kCollisionEpsilon}) {
        for (double oz : {-kHalfWidth, kHalfWidth - core::kCollisionEpsilon}) {
          const int bx = static_cast<int>(std::floor(x + ox));
          const int bz = static_cast<int>(std::floor(z + oz));
          const auto chunk = chunks ? chunks->get({bx >> 4, bz >> 4}) : nullptr;
          if (!chunk) {
            floor = std::max(floor, terrain.column_height(bx, bz) + 1.0);
            continue;
          }
          // A roof above the player must not pull them onto its top.
          const int head = static_cast<int>(std::floor(pose_.position.y + height - core::kCollisionEpsilon));
          for (int y = head; y >= floor; --y) {
            if (chunk->block_state(bx, y, bz).blocks_motion_in_heightmap) {
              floor = y + 1.0;
              break;
            }
          }
        }
      }
      return floor;
    };
    const auto box_at = [=](core::Vec3 p) {
      return core::AABB{p.x-kHalfWidth, p.y, p.z-kHalfWidth, p.x+kHalfWidth, p.y+height, p.z+kHalfWidth};
    };
    const auto old_y = pose_.position.y;
    const auto water = chunks ? world::player_water(*chunks, box_at(pose_.position), pose_.velocity)
                              : world::WaterContact{};
    const bool wet = water.depth > 0;
    pose_.velocity = pose_.velocity + water.impulse;
    const bool grounded_before_move = pose_.on_ground;
    const double friction = grounded_before_move ? kGroundFriction : 1.0;
    const double speed = wet ? .02F : grounded_before_move
                             ? (input.sprint ? kSprintSpeed : kWalkSpeed) *
                                   (friction > 0.6 ? 0.216 / (friction * friction * friction) : 1.0)
                             : (input.sprint ? 0.026 : 0.02);
    pose_.velocity.x += dx * speed;
    pose_.velocity.z += dz * speed;
    if (input.jump && wet && !(grounded_before_move && water.depth <= .4)) {
      pose_.velocity.y += .04F;
    } else if (input.jump && grounded_before_move) {
      pose_.velocity.y = kJumpSpeed;
      if (input.sprint) {
        pose_.velocity.x += -s * 0.2;
        pose_.velocity.z += c * 0.2;
      }
    }
    // Server ticks are fixed at 20 TPS. Scale for custom tick intervals while
    // retaining vanilla's per-tick acceleration, movement, gravity and drag.
    const double tick_scale = std::clamp(dt / 0.05, 0.0, 4.0);
    const bool falling = pose_.velocity.y <= 0;
    bool horizontal_collision = false;
    const double move_x = pose_.velocity.x * tick_scale;
    const double next_x = pose_.position.x + move_x;
    if (move_x == 0.0 || floor_at(next_x, pose_.position.z) <= pose_.position.y + kStepHeight) {
      pose_.position.x = next_x;
    } else {
      horizontal_collision = true;
      pose_.velocity.x = 0.0;
    }
    const double move_z = pose_.velocity.z * tick_scale;
    const double next_z = pose_.position.z + move_z;
    if (move_z == 0.0 || floor_at(pose_.position.x, next_z) <= pose_.position.y + kStepHeight) {
      pose_.position.z = next_z;
    } else {
      horizontal_collision = true;
      pose_.velocity.z = 0.0;
    }
    const double floor = floor_at(pose_.position.x, pose_.position.z);
    double next_y = pose_.position.y + pose_.velocity.y * tick_scale;
    if (chunks && next_y > pose_.position.y) {
      const auto& p = pose_.position;
      for (double ox : {-kHalfWidth, kHalfWidth - core::kCollisionEpsilon}) {
        for (double oz : {-kHalfWidth, kHalfWidth - core::kCollisionEpsilon}) {
          const int bx = static_cast<int>(std::floor(p.x + ox));
          const int bz = static_cast<int>(std::floor(p.z + oz));
          const auto chunk = chunks->get({bx >> 4, bz >> 4});
          for (int y = static_cast<int>(std::ceil(p.y + height - core::kCollisionEpsilon));
               chunk && y < next_y + height; ++y) {
            if (chunk->block_state(bx, y, bz).blocks_motion_in_heightmap) {
              next_y = y - height;
              pose_.velocity.y = 0;
            }
          }
        }
      }
    }
    if (next_y <= floor) {
      pose_.position.y = floor;
      pose_.velocity.y = 0.0;
      pose_.on_ground = true;
    } else {
      pose_.position.y = next_y;
      pose_.on_ground = false;
    }
    const double drag = wet ? (input.sprint ? .9F : .8F) : friction * kAirDrag;
    pose_.velocity.x *= std::pow(drag, tick_scale);
    pose_.velocity.z *= std::pow(drag, tick_scale);
    if (wet) {
      fall_distance_ = 0.0;
      // living_fluid::travel_in_water applies gravity after slowing the vertical motion.
      auto& vy = pose_.velocity.y;
      vy *= std::pow(.8F, tick_scale);
      if (!input.sprint) {
        const double gravity = kGravity / 16 * tick_scale;
        vy = falling && std::abs(vy - .005) >= .003 && std::abs(vy - gravity) < .003 ? -.003 : vy - gravity;
      }
      if (horizontal_collision) {
        const auto probe = box_at(pose_.position).offset(pose_.velocity.x, vy + .6F - pose_.position.y + old_y,
                                                         pose_.velocity.z);
        const auto low = core::block_pos_containing(probe.min_position());
        for (int x = low.x; x < probe.max_x; ++x) for (int y = low.y; y < probe.max_y; ++y)
          for (int z = low.z; z < probe.max_z; ++z)
            if (world::water_neighbor(*chunks, {x,y,z}) != world::kAirState) return;
        vy = .3F;
      }
      return;
    }
    if (pose_.on_ground) {
      const double landed_distance = std::max(0.0, fall_distance_ + (old_y - pose_.position.y));
      if (!grounded_before_move && landed_distance > 3.0) {
        const float damage = static_cast<float>(std::floor(landed_distance - 3.0));
        pose_.health = std::max(0.0F, pose_.health - damage);
      }
      fall_distance_ = 0.0;
    } else {
      fall_distance_ = std::max(0.0, fall_distance_ - (pose_.position.y - old_y));
    }
    pose_.velocity.y = (pose_.velocity.y - kGravity * tick_scale) *
                       std::pow(kVerticalDrag, tick_scale);
  }
  [[nodiscard]] const PlayerPose& pose() const { return pose_; }
  [[nodiscard]] std::uint64_t hash() const { return pose_hash(pose_); }

private:
  PlayerPose pose_;
  double fall_distance_ = 0.0;
};
} // namespace facile::server
