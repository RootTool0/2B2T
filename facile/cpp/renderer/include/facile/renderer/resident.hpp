#pragma once

// Dense resident-section storage from gfx/resident.rs. Values move only when
// a section is removed, and column lists retain the slots used by culling.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace facile::renderer {

struct ResidentSectionKey {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
  friend bool operator==(const ResidentSectionKey&, const ResidentSectionKey&) = default;
};

struct ResidentSectionKeyHash {
  std::size_t operator()(const ResidentSectionKey& key) const noexcept {
    std::size_t h = std::hash<std::int32_t>{}(key.x);
    h ^= std::hash<std::int32_t>{}(key.y) + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
    h ^= std::hash<std::int32_t>{}(key.z) + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
    return h;
  }
};

struct ResidentBounds {
  std::array<float, 3> low{};
  std::array<float, 3> high{};
};

struct ResidentColumnKeyHash {
  std::size_t operator()(const std::pair<std::int32_t, std::int32_t>& key) const noexcept {
    std::size_t h = std::hash<std::int32_t>{}(key.first);
    h ^= std::hash<std::int32_t>{}(key.second) + 0x9e3779b97f4a7c15ULL + (h << 6U) + (h >> 2U);
    return h;
  }
};

struct ResidentVisible {
  std::uint64_t distance_bits = 0;
  ResidentSectionKey key{};
  std::uint32_t slot = 0;
  std::array<float, 3> origin{};
};

[[nodiscard]] inline bool resident_in_view_distance(
    std::pair<std::int32_t, std::int32_t> center, std::int32_t radius,
    std::int32_t x, std::int32_t z) {
  const auto gap = [](std::int32_t d) -> std::int64_t {
    return std::max<std::int32_t>(std::abs(d) - 1, 0);
  };
  const auto dx = gap(x - center.first);
  const auto dz = gap(z - center.second);
  return dx * dx + dz * dz < static_cast<std::int64_t>(radius) * radius;
}

[[nodiscard]] inline std::array<double, 3> resident_origin(
    ResidentSectionKey key, std::int32_t min_y, std::array<double, 3> camera) {
  return {static_cast<double>(key.x * 16) - camera[0],
          static_cast<double>(min_y + key.y * 16) - camera[1],
          static_cast<double>(key.z * 16) - camera[2]};
}

[[nodiscard]] inline std::pair<std::int32_t, std::int32_t> resident_camera_column(
    std::array<double, 3> camera) {
  return {static_cast<std::int32_t>(std::floor(camera[0])) >> 4,
          static_cast<std::int32_t>(std::floor(camera[2])) >> 4};
}

template <typename T>
class Resident {
 public:
  [[nodiscard]] std::size_t size() const { return items_.size(); }
  [[nodiscard]] bool contains(ResidentSectionKey key) const { return slots_.contains(key); }
  [[nodiscard]] std::int32_t min_y() const { return min_y_; }
  void set_min_y(std::int32_t min_y) { min_y_ = min_y; }

  [[nodiscard]] T* find(ResidentSectionKey key) {
    const auto found = slots_.find(key);
    return found == slots_.end() ? nullptr : &items_[found->second].second;
  }
  [[nodiscard]] const T* find(ResidentSectionKey key) const {
    const auto found = slots_.find(key);
    return found == slots_.end() ? nullptr : &items_[found->second].second;
  }
  [[nodiscard]] T& get(std::uint32_t slot) { return items_.at(slot).second; }
  [[nodiscard]] const T& get(std::uint32_t slot) const { return items_.at(slot).second; }
  [[nodiscard]] std::optional<ResidentBounds> bounds(std::uint32_t slot) const {
    return bounds_.at(slot);
  }
  [[nodiscard]] bool marked(std::uint32_t slot) const { return marked_.at(slot); }

  void insert_marked(ResidentSectionKey key, T value, std::optional<ResidentBounds> bounds,
                    bool marked) {
    if (const auto found = slots_.find(key); found != slots_.end()) {
      items_[found->second].second = std::move(value);
      bounds_[found->second] = bounds;
      mark_slot(found->second, marked);
      return;
    }
    const auto slot = static_cast<std::uint32_t>(items_.size());
    items_.emplace_back(key, std::move(value));
    bounds_.push_back(bounds);
    marked_.push_back(marked);
    slots_.emplace(key, slot);
    const auto column_key = std::pair{key.x, key.z};
    auto found = column_index_.find(column_key);
    if (found == column_index_.end()) {
      const auto index = static_cast<std::uint32_t>(columns_.size());
      column_index_.emplace(column_key, index);
      columns_.push_back(Column{key.x, key.z, {}, {}, key.y, key.y});
      found = column_index_.find(column_key);
    }
    auto& column = columns_[found->second];
    column.sections.emplace_back(key.y, slot);
    if (marked) column.marked.emplace_back(key.y, slot);
    column.low = std::min(column.low, key.y);
    column.high = std::max(column.high, key.y);
  }

  void set_marked(ResidentSectionKey key, bool marked) {
    if (const auto found = slots_.find(key); found != slots_.end()) mark_slot(found->second, marked);
  }

  [[nodiscard]] std::optional<T> remove(ResidentSectionKey key) {
    const auto found = slots_.find(key);
    if (found == slots_.end()) return std::nullopt;
    const auto slot = found->second;
    T removed = std::move(items_[slot].second);
    slots_.erase(found);
    mark_slot(slot, false);
    const auto column_key = std::pair{key.x, key.z};
    const auto column_index = this->column_index_.at(column_key);
    auto& column = columns_[column_index];
    std::erase_if(column.sections, [slot](auto entry) { return entry.second == slot; });
    if (column.sections.empty()) {
      column_index_.erase(column_key);
      columns_.erase(columns_.begin() + column_index);
      for (std::uint32_t i = column_index; i < columns_.size(); ++i)
        column_index_[{columns_[i].x, columns_[i].z}] = i;
    } else {
      recompute_bounds(column);
    }
    const auto last = static_cast<std::uint32_t>(items_.size() - 1);
    std::swap(items_[slot], items_.back());
    std::swap(bounds_[slot], bounds_.back());
    std::swap(marked_[slot], marked_.back());
    items_.pop_back(); bounds_.pop_back(); marked_.pop_back();
    if (slot != last) {
      const auto moved = items_[slot].first;
      slots_[moved] = slot;
      auto& moved_column = columns_[column_index_.at({moved.x, moved.z})];
      for (auto& entry : moved_column.sections) if (entry.second == last) entry.second = slot;
      for (auto& entry : moved_column.marked) if (entry.second == last) entry.second = slot;
    }
    return removed;
  }

  void clear() {
    items_.clear(); bounds_.clear(); marked_.clear(); slots_.clear();
    columns_.clear(); column_index_.clear();
  }

  [[nodiscard]] const std::vector<std::pair<ResidentSectionKey, T>>& items() const { return items_; }

 private:
  struct Column {
    std::int32_t x, z;
    std::vector<std::pair<std::int32_t, std::uint32_t>> sections, marked;
    std::int32_t low, high;
  };
  void mark_slot(std::uint32_t slot, bool value) {
    const bool was = marked_.at(slot);
    marked_[slot] = value;
    if (was == value) return;
    const auto key = items_[slot].first;
    auto& column = columns_[column_index_.at({key.x, key.z})];
    if (value) column.marked.emplace_back(key.y, slot);
    else std::erase_if(column.marked, [slot](auto entry) { return entry.second == slot; });
  }
  static void recompute_bounds(Column& column) {
    column.low = column.high = column.sections.front().first;
    for (const auto& entry : column.sections) {
      column.low = std::min(column.low, entry.first);
      column.high = std::max(column.high, entry.first);
    }
  }
  std::int32_t min_y_ = -64;
  std::vector<std::pair<ResidentSectionKey, T>> items_;
  std::vector<std::optional<ResidentBounds>> bounds_;
  std::vector<bool> marked_;
  std::unordered_map<ResidentSectionKey, std::uint32_t, ResidentSectionKeyHash> slots_;
  std::vector<Column> columns_;
  std::unordered_map<std::pair<std::int32_t, std::int32_t>, std::uint32_t,
                     ResidentColumnKeyHash> column_index_;
};

} // namespace facile::renderer
