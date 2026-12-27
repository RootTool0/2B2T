#pragma once

// CPU planning half of crates/horizon-client-render/src/gfx/cull.rs.
// GPU buffer and render-pass ownership stays in Renderer; this type keeps the
// frame-independent culling contract and phase ordering in one place.

#include "facile/core/gfx_cull.hpp"
#include "facile/renderer/gpu_culling.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace facile::renderer {

struct CullTest {
  std::array<std::uint32_t, 4> data{};
  std::array<float, 4> low{};
  std::array<float, 4> high{};
};

// Matches the backend-specific depth-test placement selected by Rust cull.rs.
enum class DepthTest { Early, InShader };

class CullPlanner {
 public:
  static constexpr std::uint32_t kTile = facile::core::gfx_cull::kTile;
  static constexpr std::uint32_t kRetest = facile::core::gfx_cull::kRetest;
  static constexpr std::size_t kReadbacks = 3;
  static constexpr std::size_t kTiledMinSections =
      facile::renderer::gpu_culling::kTiledMinSections;

  // Starts a frame after any completed result has been applied. Returns
  // whether phase 1/phase 2 culling should run and records probe mode.
  [[nodiscard]] bool begin() {
    ++stamp_;
    if (stamp_ == 0) stamp_ = 1;
    tests_.clear();
    slots_.clear();
    indices_.clear();
    total_ = 0;
    const auto result = always
                            ? facile::core::gfx_cull::GateResult{true, false}
                            : facile::core::gfx_cull::gate(hidden_share_, stamp_);
    probe_ = result.probe;
    return result.culls;
  }

  [[nodiscard]] bool first(std::uint32_t slot) const {
    const bool tile = (slot & kTile) != 0;
    const std::uint32_t index = slot & ~kTile;
    const auto& values = tile ? seen_tiles_ : seen_;
    return index < values.size() && values[index];
  }

  void drawn(std::size_t index, std::uint32_t slot, std::uint32_t solid_indices,
             const std::array<std::array<float, 3>, 2>& bounds) {
    total_ += solid_indices;
    if (solid_indices != 0 &&
        (probe_ || (slot + stamp_) % kRetest == 0)) {
      push(index, slot, solid_indices, bounds);
    }
  }

  [[nodiscard]] std::uint32_t deferred(
      std::size_t index, std::uint32_t slot, std::size_t draws,
      std::uint32_t solid_indices,
      const std::array<std::array<float, 3>, 2>& bounds) {
    total_ += solid_indices;
    if (draws == 0) return 0;
    push(index, slot, solid_indices, bounds);
    return static_cast<std::uint32_t>(tests_.size() - 1);
  }

  void place(std::uint32_t test, std::uint32_t pass, std::uint32_t first_draw,
             std::uint32_t draws) {
    if (test >= tests_.size() || pass >= 2 || draws >= (1u << 16)) return;
    auto& data = tests_[test].data;
    data[1 + 2 * pass] = first_draw;
    data[2] |= draws << (16 * pass);
  }

  // Applies one completed GPU readback. Results equal to stamp mean that the
  // box was visible in that frame, matching Cull::begin in Rust.
  void apply_results(std::span<const std::uint32_t> results,
                     std::span<const std::uint32_t> result_slots,
                     std::span<const std::uint32_t> result_indices,
                     std::uint32_t result_stamp, std::uint64_t result_total) {
    std::size_t hidden = 0;
    std::uint64_t hidden_indices = 0;
    const std::size_t count = std::min({results.size(), result_slots.size(), result_indices.size()});
    for (std::size_t i = 0; i < count; ++i) {
      const bool visible = results[i] == result_stamp;
      if (!visible) {
        ++hidden;
        hidden_indices += result_indices[i];
      }
      auto& values = (result_slots[i] & kTile) != 0 ? seen_tiles_ : seen_;
      const std::size_t slot = result_slots[i] & ~kTile;
      if (slot >= values.size()) values.resize(slot + 1, false);
      values[slot] = visible;
    }
    hidden_count_ = {hidden, count};
    hidden_share_ = static_cast<float>(hidden_indices) /
                   static_cast<float>(std::max<std::uint64_t>(result_total, 1));
  }

  [[nodiscard]] const std::vector<CullTest>& tests() const { return tests_; }
  [[nodiscard]] std::uint64_t total_indices() const { return total_; }
  [[nodiscard]] std::array<std::size_t, 2> hidden() const { return hidden_count_; }
  [[nodiscard]] float hidden_share() const { return hidden_share_; }
  [[nodiscard]] std::uint32_t stamp() const { return stamp_; }

  bool always = false;
  std::size_t min_sections = 0;

 private:
  void push(std::size_t index, std::uint32_t slot, std::uint32_t solid_indices,
            const std::array<std::array<float, 3>, 2>& bounds) {
    CullTest test;
    test.data[0] = static_cast<std::uint32_t>(index);
    test.low = {bounds[0][0], bounds[0][1], bounds[0][2], 0.0F};
    test.high = {bounds[1][0], bounds[1][1], bounds[1][2], 0.0F};
    tests_.push_back(test);
    slots_.push_back(slot);
    indices_.push_back(solid_indices);
  }

  std::vector<CullTest> tests_;
  std::vector<std::uint32_t> slots_;
  std::vector<std::uint32_t> indices_;
  std::vector<bool> seen_;
  std::vector<bool> seen_tiles_;
  std::uint64_t total_ = 0;
  std::uint32_t stamp_ = 0;
  bool probe_ = false;
  std::array<std::size_t, 2> hidden_count_{0, 0};
  float hidden_share_ = 1.0F;
};

} // namespace facile::renderer
