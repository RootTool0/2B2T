#pragma once

// Distance-band/page grouping from crates/horizon-client-render/src/gfx/page_runs.rs.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace facile::renderer {

inline constexpr double kPageRunBand = 64.0;
inline constexpr std::uint32_t kPageRunGroupShift = 62;

struct PageRun {
  std::uint64_t key = 0;
  std::uint32_t start = 0;
  std::uint32_t len = 0;
  std::array<std::uint32_t, 3> tag{};
};

class PageRuns {
 public:
  using Draw = std::array<std::uint32_t, 5>;
  using Page = std::pair<std::uint32_t, std::optional<std::uint32_t>>;

  void clear() { runs_.clear(); }

  // distance_bits is the bit representation of squared distance, as in Rust.
  void push(std::uint64_t distance_bits, std::uint32_t page,
            std::size_t start, std::size_t len,
            std::array<std::uint32_t, 3> tag = {}) {
    push_in(0, distance_bits, page, start, len, tag);
  }

  void push_in(std::uint8_t group, std::uint64_t distance_bits,
               std::uint32_t page, std::size_t start, std::size_t len,
               std::array<std::uint32_t, 3> tag = {}) {
    if (len == 0) return;
    double squared = 0.0;
    std::memcpy(&squared, &distance_bits, sizeof(squared));
    const auto band = static_cast<std::uint64_t>(std::sqrt(squared) / kPageRunBand);
    runs_.push_back(PageRun{
        (static_cast<std::uint64_t>(group) << kPageRunGroupShift) |
            (band << 32U) | static_cast<std::uint64_t>(page),
        static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(len), tag});
  }

  // Regroups the draw/page suffix beginning at base. Each run's original
  // entries remain in distance order after runs are sorted by group, band,
  // then page. A list already in one group/band/page is left untouched.
  [[nodiscard]] const std::vector<PageRun>& regroup(std::vector<Draw>& draws,
                                                     std::vector<Page>& pages,
                                                     std::size_t base) {
    const auto page_key = [](const PageRun& run) {
      return run.key & ((std::uint64_t{3} << kPageRunGroupShift) |
                        std::numeric_limits<std::uint32_t>::max());
    };
    if (std::adjacent_find(runs_.begin(), runs_.end(), [&](const auto& a, const auto& b) {
          return page_key(a) != page_key(b);
        }) == runs_.end()) {
      return runs_;
    }

    std::stable_sort(runs_.begin(), runs_.end(),
                     [](const PageRun& a, const PageRun& b) { return a.key < b.key; });
    scratch_.clear();
    for (auto& run : runs_) {
      const std::size_t begin = run.start;
      const std::size_t end = begin + run.len;
      run.start = static_cast<std::uint32_t>(base + scratch_.size());
      for (std::size_t i = begin; i < end; ++i)
        scratch_.emplace_back(draws.at(i), pages.at(i));
    }
    for (std::size_t i = 0; i < scratch_.size(); ++i) {
      draws.at(base + i) = scratch_[i].first;
      pages.at(base + i) = scratch_[i].second;
    }
    return runs_;
  }

  [[nodiscard]] const std::vector<PageRun>& runs() const { return runs_; }

 private:
  std::vector<PageRun> runs_;
  std::vector<std::pair<Draw, Page>> scratch_;
};

} // namespace facile::renderer
