#pragma once

#include "facile/renderer/arena.hpp"
#include "facile/renderer/page_runs.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace facile::renderer::flat {

inline constexpr std::uint32_t kTranslucentKeys = 1u << 10;
inline constexpr std::uint32_t kArenaBinding = 19;
using Range = std::array<std::uint32_t, 4>;

// Flat::place fills count consecutive u32 entries with id. Only the first
// write to a page requests a new table; later writes retain its size.
struct BlockWrite {
  std::uint32_t id, page;
  std::uint64_t offset_bytes, count;
  std::optional<std::uint64_t> allocate_bytes;
};

class BlockTables {
 public:
  explicit BlockTables(std::uint64_t page_vertices)
      : blocks_(blocks_for(page_vertices)), translucent_blocks_(blocks_) {}

  void set_translucent_page_vertices(std::uint64_t vertices) {
    translucent_blocks_ = blocks_for(vertices);
  }

  [[nodiscard]] BlockWrite add(std::uint32_t page, std::uint64_t start,
                               std::uint64_t vertices) {
    const auto id = free_ids_.empty() ? next_id_ : free_ids_.back();
    auto write = place(id, page, start, vertices);
    if (free_ids_.empty()) ++next_id_;
    else free_ids_.pop_back();
    return write;
  }

  [[nodiscard]] BlockWrite place(std::uint32_t id, std::uint32_t page,
                                 std::uint64_t start, std::uint64_t vertices) {
    if (pages_.size() <= page) pages_.resize(static_cast<std::size_t>(page) + 1);
    auto& table = pages_[page];
    const auto first = start / kArenaGrain;
    const auto count = blocks_for(vertices);
    const auto capacity = table ? table->capacity
                                : (page >= kTranslucentKeys ? translucent_blocks_ : blocks_);
    if (first > capacity || count > capacity - first) {
      throw std::out_of_range("flat block range exceeds page capacity");
    }
    BlockWrite write{id, page, first * 4, count, std::nullopt};
    if (!table) {
      table = PageTable{capacity, std::nullopt};
      write.allocate_bytes = std::max<std::uint64_t>(16, capacity * 4);
    }
    return write;
  }

  void remove(std::uint32_t id) { free_ids_.push_back(id); }

  // Buffer IDs denote allocations, not page numbers. A missing arena uses
  // the empty buffer at binding 19. Commit a key only after a successful bind.
  template <class Arena, class Bind>
  [[nodiscard]] bool bind_pages(std::uint64_t origins_id, Arena&& arena, Bind&& bind) {
    for (std::size_t i = 0; i < pages_.size(); ++i) {
      auto& table = pages_[i];
      if (!table) continue;
      const auto page = static_cast<std::uint32_t>(i);
      Binding key{origins_id, std::nullopt};
      if (page < kTranslucentKeys) key.arena_id = arena(page);
      if (table->binding == key) continue;
      if (!bind(page, origins_id, key.arena_id)) return false;
      table->binding = key;
    }
    return true;
  }

  template <class Live>
  void trim(Live live) {
    for (std::size_t page = 0; page < pages_.size(); ++page) {
      if (pages_[page] && !live(static_cast<std::uint32_t>(page))) pages_[page].reset();
    }
  }

  void clear() {
    pages_.clear();
    free_ids_.clear();
    next_id_ = 0;
  }

 private:
  static constexpr std::uint64_t blocks_for(std::uint64_t vertices) {
    return vertices / kArenaGrain + (vertices % kArenaGrain != 0);
  }
  std::uint64_t blocks_, translucent_blocks_;
  struct Binding {
    std::uint64_t origins_id;
    std::optional<std::uint64_t> arena_id;
    bool operator==(const Binding&) const = default;
  };
  struct PageTable {
    std::uint64_t capacity;
    std::optional<Binding> binding;
  };
  std::vector<std::optional<PageTable>> pages_;
  std::vector<std::uint32_t> free_ids_;
  std::uint32_t next_id_ = 0;
};

struct Source {
  enum Kind { Quads, Seen, Sorted } kind;
  std::uint32_t page = 0;
  bool operator==(const Source&) const = default;
};

struct Call {
  std::uint32_t page, first, count;
};

struct Segment {
  Source source;
  std::uint64_t first, count;
};

struct Plan {
  std::vector<Call> calls;
  std::vector<Range> ranges;
  std::vector<Segment> segments;
  std::size_t phase1_calls{}, solid_calls{};
  std::array<std::size_t, 2> shadow_calls{};
  std::array<std::size_t, 3> pass_calls{};
  std::uint64_t total{};
};

// gfx/flat.rs::plan. Calls stay in draw order; compute ranges are grouped
// by index source in first-use order. Alignment is measured in ranges.
[[nodiscard]] inline Plan plan(std::span<const PageRuns::Draw> draws,
                               std::span<const PageRuns::Page> pages,
                               std::size_t phase1_draws, std::size_t solid_draws,
                               std::array<std::size_t, 2> shadow,
                               std::array<std::size_t, 3> passes,
                               std::size_t align, bool translucent_arena) {
  if (align == 0) throw std::invalid_argument("flat range alignment is zero");
  Plan out;
  struct Group { Source source; std::vector<Range> ranges; };
  std::vector<Group> groups;
  const std::array boundaries{phase1_draws, solid_draws, shadow[0], shadow[1],
                              passes[0], passes[1], passes[2]};
  std::array<std::size_t, 7> offsets;
  offsets.fill(SIZE_MAX);
  const auto n = std::min(draws.size(), pages.size());
  for (std::size_t i = 0; i < n; ++i) {
    bool starts = false;
    for (std::size_t k = 0; k < boundaries.size(); ++k) {
      if (boundaries[k] == i) {
        offsets[k] = out.calls.size();
        starts = true;
      }
    }
    const auto& d = draws[i];
    const auto& [page, sorted] = pages[i];
    const auto key = page + (sorted && translucent_arena ? kTranslucentKeys : 0u);
    const auto first = static_cast<std::uint32_t>(out.total);
    if (!starts && !out.calls.empty() && out.calls.back().page == key) {
      out.calls.back().count += d[0];
    } else {
      out.calls.push_back({key, first, d[0]});
    }

    Source source{Source::Quads};
    Range range{d[0], UINT32_MAX, d[3], first};
    if (sorted) {
      source = {Source::Sorted, *sorted};
      range[1] = d[2];
    } else if (i >= phase1_draws && i < solid_draws) {
      source = {Source::Seen};
      range[1] = static_cast<std::uint32_t>(i - phase1_draws);
      range[3] = static_cast<std::uint32_t>(out.calls.size() - 1 - offsets[0]);
    }
    auto group = std::find_if(groups.begin(), groups.end(),
                              [&](const Group& g) { return g.source == source; });
    if (group == groups.end()) groups.push_back({source, {range}});
    else group->ranges.push_back(range);
    out.total += d[0];
  }
  for (const auto& group : groups) {
    out.segments.push_back({group.source, out.ranges.size(), group.ranges.size()});
    out.ranges.insert(out.ranges.end(), group.ranges.begin(), group.ranges.end());
    if (const auto remainder = out.ranges.size() % align) {
      out.ranges.insert(out.ranges.end(), align - remainder, Range{});
    }
  }
  for (auto& offset : offsets) offset = std::min(offset, out.calls.size());
  out.solid_calls = offsets[1];
  out.phase1_calls = std::min(offsets[0], out.solid_calls);
  out.shadow_calls = {offsets[2], offsets[3]};
  out.pass_calls = {std::min(offsets[4], out.phase1_calls),
                    std::min(offsets[5], out.phase1_calls),
                    std::clamp(offsets[6], out.phase1_calls, out.solid_calls)};
  return out;
}

// Binding 0 covers the live ranges only, excluding inter-segment padding.
struct Dispatch {
  Source source;
  std::uint64_t offset_bytes, size_bytes;
  std::array<std::uint32_t, 3> workgroups;
};

[[nodiscard]] constexpr Dispatch dispatch_for(const Segment& segment) {
  static_assert(sizeof(Range) == 16);
  constexpr std::uint32_t limit = 65535;
  const auto count = static_cast<std::uint32_t>(segment.count);
  const auto rows = count / limit + (count % limit != 0);
  return {segment.source, segment.first * sizeof(Range), segment.count * sizeof(Range),
          {std::min(count, limit), rows, 1}};
}

struct FrameInputs {
  std::span<const PageRuns::Draw> draws;
  std::span<const PageRuns::Page> pages;
  std::span<const std::pair<std::uint32_t, std::array<float, 4>>> origins;
  std::size_t phase1_draws{}, solid_draws{};
  std::array<std::size_t, 2> shadow{};
  std::array<std::size_t, 3> passes{};
  bool has_phase2{}, translucent_arena{}, page_instances{};
};

// Flat::prepare staging data. Capacities count elements and persist across frames.
struct FrameStaging {
  Plan layout;
  std::vector<std::array<float, 4>> origins;
  std::vector<PageRuns::Draw> phase2_calls;
  std::vector<Dispatch> dispatches;
  std::optional<Dispatch> phase2_dispatch;
  std::uint64_t origin_capacity = 1, range_capacity = 1, index_capacity = 4,
                phase2_call_capacity = 1;

  [[nodiscard]] bool prepare(const FrameInputs& frame, bool indirect_execution,
                             std::uint32_t storage_offset_alignment,
                             std::uint64_t max_storage_binding_size) {
    origins.clear();
    for (const auto& [id, origin] : frame.origins) {
      if (id >= origins.size()) origins.resize(static_cast<std::size_t>(id) + 1);
      origins[id] = origin;
    }
    const auto grow = [](std::uint64_t& capacity, std::uint64_t count) {
      if (count > capacity) capacity = std::bit_ceil(count);
    };
    grow(origin_capacity, origins.size());
    const bool phase2 = indirect_execution && frame.has_phase2;
    const auto phase1 = phase2 ? frame.phase1_draws : frame.solid_draws;
    layout = plan(frame.draws, frame.pages, phase1, frame.solid_draws, frame.shadow,
                  frame.passes, std::max(1u, storage_offset_alignment / 16u),
                  frame.translucent_arena);
    phase2_calls.clear();
    dispatches.clear();
    phase2_dispatch.reset();
    if (layout.total == 0 || layout.total > max_storage_binding_size / 4) {
      layout.calls.clear();
      layout.phase1_calls = layout.solid_calls = 0;
      layout.shadow_calls = {};
      layout.pass_calls = {};
      return false;
    }
    grow(range_capacity, layout.ranges.size());
    grow(index_capacity, layout.total);
    for (auto i = layout.phase1_calls; i < layout.solid_calls; ++i) {
      const auto& call = layout.calls[i];
      phase2_calls.push_back({0, 1, call.first, 0, frame.page_instances ? call.page : 0u});
    }
    grow(phase2_call_capacity, phase2_calls.size());
    // Seen ranges wait for the occlusion results (Flat::flatten_phase2).
    for (const auto& segment : layout.segments) {
      if (segment.source.kind == Source::Seen) {
        if (phase2) phase2_dispatch = dispatch_for(segment);
      } else {
        dispatches.push_back(dispatch_for(segment));
      }
    }
    return true;
  }
};

} // namespace facile::renderer::flat
