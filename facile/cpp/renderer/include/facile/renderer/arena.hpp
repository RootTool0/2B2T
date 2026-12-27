#pragma once

// CPU allocation and compaction rules from gfx/arena.rs. GPU buffers are owned
// by Renderer; this module keeps page/range decisions deterministic.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace facile::renderer {

inline constexpr std::uint64_t kArenaGrain = 256;
inline constexpr std::uint64_t kArenaPageBytes = 256ULL << 20;
inline constexpr std::uint64_t kArenaLargePageBytes = (1ULL << 31) - (1ULL << 20);
inline constexpr std::uint64_t kArenaCompactMinFree = 128ULL << 20;
inline constexpr std::uint64_t kArenaShrinkMinBytes = 64ULL << 20;

class ArenaFreeList {
 public:
  explicit ArenaFreeList(std::uint64_t capacity = 0) {
    if (capacity != 0) ranges_.emplace(0, capacity);
  }

  [[nodiscard]] std::optional<std::uint64_t> take(std::uint64_t length) {
    const auto found = std::find_if(ranges_.begin(), ranges_.end(),
                                    [length](const auto& range) { return range.second >= length; });
    if (found == ranges_.end()) return std::nullopt;
    const auto start = found->first;
    const auto available = found->second;
    ranges_.erase(found);
    if (available > length) ranges_.emplace(start + length, available - length);
    return start;
  }

  void give(std::uint64_t start, std::uint64_t length) {
    if (length == 0) return;
    auto next = ranges_.lower_bound(start);
    if (next != ranges_.begin()) {
      auto previous = std::prev(next);
      if (previous->first + previous->second == start) {
        start = previous->first;
        length += previous->second;
        ranges_.erase(previous);
      }
    }
    next = ranges_.lower_bound(start);
    if (next != ranges_.end() && start + length == next->first) {
      length += next->second;
      ranges_.erase(next);
    }
    ranges_.emplace(start, length);
  }

  void give_all(std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (ranges.size() < 64) {
      for (const auto& range : ranges) give(range.first, range.second);
      return;
    }
    std::sort(ranges.begin(), ranges.end());
    std::map<std::uint64_t, std::uint64_t> merged;
    for (const auto& range : ranges_) merged.emplace(range);
    for (const auto& range : ranges) {
      auto [it, inserted] = merged.emplace(range);
      if (!inserted) it->second += range.second;
    }
    ranges_.clear();
    for (const auto& range : merged) {
      if (!ranges_.empty() && std::prev(ranges_.end())->first + std::prev(ranges_.end())->second == range.first) {
        std::prev(ranges_.end())->second += range.second;
      } else {
        ranges_.emplace(range);
      }
    }
  }

  [[nodiscard]] std::uint64_t free_vertices() const {
    std::uint64_t result = 0;
    for (const auto& range : ranges_) result += range.second;
    return result;
  }

  [[nodiscard]] bool entirely_free(std::uint64_t capacity) const {
    return ranges_.size() == 1 && ranges_.begin()->first == 0 && ranges_.begin()->second == capacity;
  }

 private:
  std::map<std::uint64_t, std::uint64_t> ranges_;
};

struct ArenaPageState {
  std::uint64_t capacity = 0;
  ArenaFreeList free;
  bool host = false;

  explicit ArenaPageState(std::uint64_t size = 0, bool host_memory = false)
      : capacity(size), free(size), host(host_memory) {}

  [[nodiscard]] std::uint64_t used() const { return capacity - free.free_vertices(); }
};

struct ArenaRange {
  std::uint32_t page = 0;
  std::uint64_t start = 0;
};

class CpuArena {
 public:
  CpuArena(std::uint64_t stride, std::uint64_t capacity,
           bool large_pages = false, std::uint64_t page_limit = 0)
      : stride_(stride), initial_capacity_(span(capacity)),
        page_limit_(page_limit == 0 ? ((large_pages ? kArenaLargePageBytes : kArenaPageBytes) / stride)
                                    : page_limit),
        large_pages_(large_pages) {
    page_limit_ = (page_limit_ / kArenaGrain) * kArenaGrain;
    initial_capacity_ = std::min(initial_capacity_, page_limit_);
  }

  [[nodiscard]] static std::uint64_t span(std::uint64_t vertices) {
    return vertices == 0 ? 0 : ((vertices + kArenaGrain - 1) / kArenaGrain) * kArenaGrain;
  }
  [[nodiscard]] std::uint64_t stride() const { return stride_; }
  [[nodiscard]] std::uint64_t page_vertices() const { return page_limit_; }
  [[nodiscard]] std::size_t page_count() const { return pages_.size(); }
  [[nodiscard]] std::optional<std::uint32_t> closing() const { return closing_; }

  [[nodiscard]] std::uint64_t used(std::uint32_t page) const {
    return pages_.at(page).used();
  }

  [[nodiscard]] std::optional<ArenaRange> alloc_existing(std::uint64_t vertices) {
    const auto length = std::min(span(vertices), page_limit_);
    for (std::uint32_t i = 0; i < pages_.size(); ++i) {
      if (closing_ == i) continue;
      if (auto start = pages_[i].free.take(length)) return ArenaRange{i, *start};
    }
    return std::nullopt;
  }

  [[nodiscard]] std::optional<ArenaRange> alloc(std::uint64_t vertices) {
    const auto length = std::min(span(vertices), page_limit_);
    if (length == 0) return std::nullopt;
    if (auto existing = alloc_existing(length)) return existing;
    if (!pages_.empty() && closing_ != pages_.size() - 1 && pages_.back().capacity < page_limit_) {
      const auto current = pages_.back().capacity;
      const auto grown = grown_capacity(current, length);
      if ((grown - current >= length || grown == page_limit_) && grow_last(grown)) {
        if (auto start = pages_.back().free.take(length))
          return ArenaRange{static_cast<std::uint32_t>(pages_.size() - 1), *start};
      }
    }
    const auto capacity = std::min(std::max<std::uint64_t>(pages_.empty() ? initial_capacity_ : (1ULL << 20), length),
                                    page_limit_);
    if (capacity < length) return std::nullopt;
    pages_.emplace_back(capacity, false);
    return ArenaRange{static_cast<std::uint32_t>(pages_.size() - 1), *pages_.back().free.take(length)};
  }

  void release(std::uint32_t page, std::uint64_t start, std::uint64_t vertices) {
    pages_.at(page).free.give(start, std::min(span(vertices), page_limit_));
  }

  void release_all(const std::vector<ArenaRange>& ranges, const std::vector<std::uint64_t>& vertices) {
    std::vector<std::vector<std::pair<std::uint64_t, std::uint64_t>>> grouped(pages_.size());
    for (std::size_t i = 0; i < ranges.size() && i < vertices.size(); ++i)
      grouped.at(ranges[i].page).emplace_back(ranges[i].start, std::min(span(vertices[i]), page_limit_));
    for (std::size_t page = 0; page < grouped.size(); ++page) {
      if (grouped[page].empty()) continue;
      std::uint64_t given = 0;
      for (const auto& range : grouped[page]) given += range.second;
      if (pages_[page].free.free_vertices() + given == pages_[page].capacity)
        pages_[page].free = ArenaFreeList(pages_[page].capacity);
      else
        pages_[page].free.give_all(std::move(grouped[page]));
    }
  }

  [[nodiscard]] std::optional<std::uint32_t> sparsest() const {
    if (closing_.has_value()) return std::nullopt;
    std::uint64_t free = 0, capacity = 0, local_free = 0;
    for (const auto& page : pages_) {
      free += page.free.free_vertices();
      capacity += page.capacity;
      if (!page.host) local_free += page.free.free_vertices();
    }
    if (free * stride_ < kArenaCompactMinFree || free * 2 < capacity) return std::nullopt;
    std::optional<std::tuple<bool, std::uint64_t, std::uint32_t>> best;
    for (std::uint32_t i = 0; i < pages_.size(); ++i) {
      const auto& page = pages_[i];
      const auto used_vertices = page.used();
      const auto own = page.host ? 0 : page.free.free_vertices();
      const auto elsewhere = ((local_free - own) / 4) * 3;
      if (used_vertices == 0 || used_vertices > elsewhere) continue;
      const auto candidate = std::tuple{!page.host, used_vertices, i};
      if (!best || candidate < *best) best = candidate;
    }
    return best ? std::optional<std::uint32_t>{std::get<2>(*best)} : std::nullopt;
  }

  [[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint64_t>> oversized() const {
    if (closing_.has_value()) return std::nullopt;
    const auto saving = kArenaPageBytes / stride_;
    for (std::uint32_t i = 0; i < pages_.size(); ++i) {
      const auto& page = pages_[i];
      const auto used_vertices = page.used();
      const auto target = std::min(std::max(grown_capacity(used_vertices, 0), initial_capacity_), page_limit_);
      if (page.capacity * stride_ >= kArenaShrinkMinBytes && used_vertices > 0 &&
          (2 * target <= page.capacity || target + saving <= page.capacity))
        return std::pair{i, target};
    }
    return std::nullopt;
  }

  void close(std::uint32_t page) { closing_ = page; }
  void reopen() { closing_.reset(); }

  [[nodiscard]] std::vector<std::uint32_t> trim() {
    std::vector<std::uint32_t> released;
    for (std::uint32_t i = 0; i < pages_.size(); ++i) {
      if (pages_[i].free.entirely_free(pages_[i].capacity)) {
        released.push_back(i);
        pages_[i] = ArenaPageState{};
      }
    }
    while (!pages_.empty() && pages_.back().capacity == 0) pages_.pop_back();
    if (closing_ && *closing_ >= pages_.size()) closing_.reset();
    return released;
  }

 private:
  [[nodiscard]] std::uint64_t grown_capacity(std::uint64_t current, std::uint64_t length) const {
    const auto step = std::min(current, kArenaPageBytes / stride_);
    return std::min(std::max(current + step, current + length), page_limit_);
  }
  [[nodiscard]] bool grow_last(std::uint64_t capacity) {
    if (pages_.empty() || capacity <= pages_.back().capacity) return false;
    const auto old = pages_.back().capacity;
    pages_.back().free.give(old, capacity - old);
    pages_.back().capacity = capacity;
    return true;
  }

  std::uint64_t stride_;
  std::uint64_t initial_capacity_;
  std::uint64_t page_limit_;
  bool large_pages_;
  std::vector<ArenaPageState> pages_;
  std::optional<std::uint32_t> closing_;
};

} // namespace facile::renderer
