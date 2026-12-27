#pragma once

// World mesh hold state from crates/horizon-client-render/src/gfx/hold.rs.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "facile/renderer/resident.hpp"

namespace facile::renderer {

inline constexpr auto kMaxHold = std::chrono::seconds(30);
inline constexpr std::uint64_t kMaxHoldBytes = 1ULL << 30;
inline constexpr std::size_t kMaxHoldAreas = 64;

struct WorldHold {
  bool all = false;
  std::vector<std::array<double, 3>> within;

  void hold() { all = true; }

  void hold_within(double x, double z, double radius) {
    if (std::isfinite(x) && std::isfinite(z) && std::isfinite(radius) && radius >= 0.0 &&
        within.size() < kMaxHoldAreas) {
      within.push_back({x, z, radius});
    }
  }

  [[nodiscard]] bool is_held() const { return all || !within.empty(); }

  [[nodiscard]] bool covers(ResidentSectionKey key) const {
    if (all) return true;
    const double x = static_cast<double>(key.x) * 16.0 + 8.0;
    const double z = static_cast<double>(key.z) * 16.0 + 8.0;
    return std::any_of(within.begin(), within.end(), [&](const auto& circle) {
      const double dx = x - circle[0];
      const double dz = z - circle[1];
      return dx * dx + dz * dz <= circle[2] * circle[2];
    });
  }

  friend bool operator==(const WorldHold&, const WorldHold&) = default;
};

enum class HoldRelease { None, Outside, All };

template <typename S>
class Hold {
 public:
  [[nodiscard]] bool holds(ResidentSectionKey key) const {
    return since_.has_value() && !spent_ && ask_.covers(key);
  }
  [[nodiscard]] bool empty() const { return waiting_.empty(); }
  [[nodiscard]] std::uint64_t bytes() const { return bytes_; }

  HoldRelease ask(const WorldHold& ask, std::chrono::steady_clock::time_point now) {
    if (!ask.is_held()) {
      const bool was = since_.has_value();
      since_.reset();
      spent_ = false;
      ask_ = {};
      return was && !waiting_.empty() ? HoldRelease::All : HoldRelease::None;
    }
    if (spent_) return HoldRelease::None;
    if (!since_) since_ = now;
    if (now - *since_ >= kMaxHold) {
      spend();
      return HoldRelease::All;
    }
    if (ask == ask_) return HoldRelease::None;
    ask_ = ask;
    return waiting_.empty() ? HoldRelease::None : HoldRelease::Outside;
  }

  void spend() { spent_ = since_.has_value(); }

  [[nodiscard]] std::pair<std::optional<S>, bool> wait(
      ResidentSectionKey key, S section, std::uint64_t bytes) {
    auto old = take(key);
    bytes_ += bytes;
    waiting_[key] = Waiting{std::move(section), bytes};
    return {std::move(old), bytes_ > kMaxHoldBytes};
  }

  [[nodiscard]] std::optional<S> take(ResidentSectionKey key) {
    const auto found = waiting_.find(key);
    if (found == waiting_.end()) return std::nullopt;
    bytes_ -= found->second.bytes;
    S section = std::move(found->second.section);
    waiting_.erase(found);
    return section;
  }

  [[nodiscard]] std::vector<std::pair<ResidentSectionKey, S>> take_all() {
    std::vector<std::pair<ResidentSectionKey, S>> out;
    out.reserve(waiting_.size());
    for (auto& [key, value] : waiting_)
      out.emplace_back(key, std::move(value.section));
    waiting_.clear();
    bytes_ = 0;
    return out;
  }

  [[nodiscard]] std::vector<std::pair<ResidentSectionKey, S>> take_outside() {
    const bool all = !since_.has_value() || spent_;
    std::vector<std::pair<ResidentSectionKey, S>> out;
    for (auto it = waiting_.begin(); it != waiting_.end();) {
      if (all || !ask_.covers(it->first)) {
        bytes_ -= it->second.bytes;
        out.emplace_back(it->first, std::move(it->second.section));
        it = waiting_.erase(it);
      } else {
        ++it;
      }
    }
    return out;
  }

  [[nodiscard]] std::vector<S> take_columns(
      const std::vector<std::pair<std::int32_t, std::int32_t>>& columns) {
    std::vector<S> out;
    for (auto it = waiting_.begin(); it != waiting_.end();) {
      const bool match = std::find(columns.begin(), columns.end(),
                                   std::pair{it->first.x, it->first.z}) != columns.end();
      if (match) {
        bytes_ -= it->second.bytes;
        out.push_back(std::move(it->second.section));
        it = waiting_.erase(it);
      } else {
        ++it;
      }
    }
    return out;
  }

  void clear() {
    waiting_.clear();
    bytes_ = 0;
    spend();
  }

 private:
  struct Waiting { S section; std::uint64_t bytes = 0; };
  WorldHold ask_;
  std::optional<std::chrono::steady_clock::time_point> since_;
  bool spent_ = false;
  std::unordered_map<ResidentSectionKey, Waiting, ResidentSectionKeyHash> waiting_;
  std::uint64_t bytes_ = 0;
};

} // namespace facile::renderer
