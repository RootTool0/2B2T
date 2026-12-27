#pragma once

#include "facile/core/vec3.hpp"
#include <cstdint>

namespace facile::server {

struct MobDimensions {
  double width = 0.0;
  double height = 0.0;
  double eye_height = 0.0;
};

enum class MobKind : std::uint8_t { Cow };

struct MobSnapshot {
  std::uint64_t id = 0;
  MobKind kind = MobKind::Cow;
  core::Vec3 position{};
  MobDimensions dimensions{};
  core::AABB bounds{};
  int age = 0;
  float health = 10.0F;
  int invulnerable_time = 0;
  int hurt_time = 0;
};

struct Cow {
  std::uint64_t id = 0;
  core::Vec3 position{};
  // AgeableMob.isBaby uses a negative age; the server advances it toward zero.
  int age = 0;
  float health = 10.0F;
  int invulnerable_time = 0;
  int hurt_time = 0;
  float last_hurt = 0.0F;

  [[nodiscard]] constexpr bool is_baby() const { return age < 0; }

  constexpr void tick_age() {
    if (age < 0) ++age;
    else if (age > 0) --age;
    if (invulnerable_time > 0) --invulnerable_time;
    if (hurt_time > 0) --hurt_time;
  }

  constexpr bool hurt(float damage) {
    if (!(damage > 0.0F) || !alive()) return false;
    float applied = damage;
    if (invulnerable_time > 10) {
      if (damage <= last_hurt) return false;
      applied -= last_hurt;
    } else {
      invulnerable_time = 20;
      hurt_time = 10;
    }
    last_hurt = damage;
    health = applied >= health ? 0.0F : health - applied;
    return true;
  }

  [[nodiscard]] constexpr bool alive() const { return health > 0.0F; }

  [[nodiscard]] static constexpr MobDimensions dimensions(bool baby = false) {
    return baby ? MobDimensions{0.45, 0.7, 0.69} : MobDimensions{0.9, 1.4, 1.3};
  }

  [[nodiscard]] static constexpr core::AABB bounds(core::Vec3 feet, bool baby = false) {
    const MobDimensions size = dimensions(baby);
    const double half_width = size.width * 0.5;
    return {feet.x - half_width, feet.y, feet.z - half_width,
            feet.x + half_width, feet.y + size.height, feet.z + half_width};
  }

  [[nodiscard]] constexpr MobDimensions current_dimensions() const {
    return dimensions(is_baby());
  }

  [[nodiscard]] constexpr core::AABB current_bounds(core::Vec3 feet) const {
    return bounds(feet, is_baby());
  }

  [[nodiscard]] constexpr MobSnapshot snapshot() const {
    return {id, MobKind::Cow, position, current_dimensions(), current_bounds(position), age,
            health, invulnerable_time, hurt_time};
  }
};

} // namespace facile::server
