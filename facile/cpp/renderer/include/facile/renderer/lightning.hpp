#pragma once

// Seeded lightning geometry and retained mesh cache from gfx/lightning.rs.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "facile/core/random.hpp"

namespace facile::renderer::lightning {

struct Bolt {
  std::array<double, 3> at{};
  std::int64_t seed = 0;
};

struct Vertex {
  std::array<float, 3> pos{};
  std::array<float, 2> uv{};
  std::uint32_t layer = 0;
  std::uint32_t color = 0;
  std::uint32_t light = 0;
  std::array<std::int8_t, 4> normal{};
  std::array<float, 2> glint_uv{};
};
static_assert(sizeof(Vertex) == 44);

inline constexpr std::uint32_t kQuads = 4 * 14 * 4;

[[nodiscard]] inline std::array<float, 3> offset(const Bolt& bolt,
                                                  std::array<double, 3> camera) {
  return {static_cast<float>(bolt.at[0] - camera[0]),
          static_cast<float>(bolt.at[1] - camera[1]),
          static_cast<float>(bolt.at[2] - camera[2])};
}

[[nodiscard]] inline std::vector<Vertex> geometry(std::int64_t seed,
                                                   std::array<float, 2> uv) {
  std::vector<Vertex> out;
  out.reserve(static_cast<std::size_t>(kQuads) * 4);
  constexpr std::uint32_t color = (76u << 24) | (127u << 16) | (114u << 8) | 114u;
  constexpr std::uint32_t layer = 2u | (4u << 16);
  constexpr std::uint32_t light = 240u | (240u << 8);
  facile::core::LegacyRandom random(seed);
  std::array<float, 8> xs{}, zs{};
  float x_off = 0.0F, z_off = 0.0F;
  for (int i = 7; i >= 0; --i) {
    xs[static_cast<std::size_t>(i)] = x_off;
    zs[static_cast<std::size_t>(i)] = z_off;
    x_off += static_cast<float>(random.next_int_bound(11) - 5);
    z_off += static_cast<float>(random.next_int_bound(11) - 5);
  }

  constexpr std::array<std::array<bool, 4>, 4> sides{{
      {{false, false, true, false}}, {{true, false, true, true}},
      {{true, true, false, true}}, {{false, true, false, false}},
  }};
  for (int layer_index = 0; layer_index < 4; ++layer_index) {
    random.set_seed(seed);
    for (int branch = 0; branch < 3; ++branch) {
      const bool trunk = branch == 0;
      const int start = 7 - branch;
      const int end = trunk ? 0 : start - 3 + 1;
      float sx = xs[static_cast<std::size_t>(start)] - x_off;
      float sz = zs[static_cast<std::size_t>(start)] - z_off;
      for (int segment = start; segment >= end; --segment) {
        const float ex = sx, ez = sz;
        const int spread = trunk ? 11 : 31;
        sx += static_cast<float>(random.next_int_bound(spread) - spread / 2);
        sz += static_cast<float>(random.next_int_bound(spread) - spread / 2);
        float top = 0.1F + static_cast<float>(layer_index) * 0.2F;
        float bottom = top;
        if (trunk) {
          top *= static_cast<float>(segment) * 0.1F + 1.0F;
          bottom *= (static_cast<float>(segment) - 1.0F) * 0.1F + 1.0F;
        }
        for (const auto& side : sides) {
          const auto sign = [](bool positive, float radius) { return positive ? radius : -radius; };
          const float y0 = static_cast<float>(segment) * 16.0F;
          const std::array<std::array<float, 3>, 4> corners{{
              {sx + sign(side[0], bottom), y0, sz + sign(side[1], bottom)},
              {ex + sign(side[0], top), y0 + 16.0F, ez + sign(side[1], top)},
              {ex + sign(side[2], top), y0 + 16.0F, ez + sign(side[3], top)},
              {sx + sign(side[2], bottom), y0, sz + sign(side[3], bottom)},
          }};
          for (const auto& position : corners)
            out.push_back(Vertex{position, uv, layer, color, light, {}, {0.0F, 0.0F}});
        }
      }
    }
  }
  return out;
}

template <typename Mesh>
class Cache {
 public:
  template <typename Build>
  void prepare(const std::vector<Bolt>& bolts, std::array<float, 2> uv, Build&& build) {
    if (!uv_.has_value() || *uv_ != uv) {
      meshes_.clear();
      uv_ = uv;
    }
    for (auto& [seed, mesh] : meshes_) mesh.used = false;
    for (const Bolt& bolt : bolts) {
      auto [it, inserted] = meshes_.try_emplace(bolt.seed);
      if (inserted) it->second.mesh = build(bolt.seed, uv);
      it->second.used = true;
    }
    for (auto it = meshes_.begin(); it != meshes_.end();) {
      if (!it->second.used) it = meshes_.erase(it);
      else ++it;
    }
    if (meshes_.empty()) meshes_ = {};
  }

  [[nodiscard]] const Mesh& get(std::int64_t seed) const { return meshes_.at(seed).mesh; }
  [[nodiscard]] std::size_t size() const { return meshes_.size(); }

 private:
  struct Cached { Mesh mesh{}; bool used = false; };
  std::optional<std::array<float, 2>> uv_;
  std::unordered_map<std::int64_t, Cached> meshes_;
};

} // namespace facile::renderer::lightning
