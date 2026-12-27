#pragma once

#include "facile/core/density_interpolation.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

namespace facile::core {

namespace density_selection_detail {

using SelectionPosition = std::array<std::int32_t, 3>;

using SelectionDensityError = interpolation::DensityError;
using SelectionSampleError = interpolation::SampleError;
using SelectionScalarResult = interpolation::DensityResult<float>;
using SelectionVolumeResult = interpolation::DensityResult<void>;
using SelectionDensityVolume = interpolation::DensityVolume;
using SelectionDensityVolumeResult = interpolation::DensityResult<SelectionDensityVolume>;
using SelectionSampler = interpolation::DensitySampler;
using SelectionSamplerContext = interpolation::SamplerContext;
using SelectionSamplerPtr = std::shared_ptr<const SelectionSampler>;

[[nodiscard]] inline SelectionVolumeResult check_exact_buffer(std::span<const float> buffer,
                                                              const SelectionDensityVolume& volume) {
  if (buffer.size() > volume.size())
    return SelectionVolumeResult::err(SelectionSampleError::of(SelectionSampleError::Kind::ExactBufferSizeRequired));
  return check_buffer(buffer, volume);
}

class SelectionConstantSampler final : public SelectionSampler {
 public:
  explicit SelectionConstantSampler(float v) noexcept : value(v) {}

  [[nodiscard]] SelectionScalarResult sample_value(SelectionSamplerContext&,
                                                   SelectionPosition) const override {
    return SelectionScalarResult::ok(value);
  }

  [[nodiscard]] SelectionVolumeResult sample_volume(SelectionSamplerContext&, std::span<float> buffer,
                                                     SelectionDensityVolume volume) const override {
    if (auto result = check_buffer(buffer, volume); !result) return result;
    std::fill(buffer.begin(), buffer.end(), value);
    return SelectionVolumeResult::ok();
  }

  float value;
};

class RangeChoiceSampler final : public SelectionSampler {
 public:
  RangeChoiceSampler(SelectionSamplerPtr selector, float min, float max, SelectionSamplerPtr inside,
                     SelectionSamplerPtr outside)
      : input(std::move(selector)),
        min_inclusive(min),
        max_exclusive(max),
        when_in_range(std::move(inside)),
        when_out_of_range(std::move(outside)) {
    if (!input || !when_in_range || !when_out_of_range) {
      throw std::invalid_argument("RangeChoiceSampler requires three samplers");
    }
  }

  [[nodiscard]] bool contains(float value) const noexcept {
    return value >= min_inclusive && value < max_exclusive;
  }

  // Rust selects on the float bits, preserving NaN payloads and signed zeros.
  void choose(std::span<float> in_range, std::span<const float> selector,
              std::span<const float> outside) const noexcept {
    const auto count = std::min({in_range.size(), selector.size(), outside.size()});
    for (std::size_t index = 0; index < count; ++index) {
      const auto flag = static_cast<std::uint32_t>(contains(selector[index]) ? 1u : 0u);
      const std::uint32_t keep = 0u - flag;  // wrapping_neg: 0xffff'ffff when kept
      const auto value_bits = std::bit_cast<std::uint32_t>(in_range[index]);
      const auto outside_bits = std::bit_cast<std::uint32_t>(outside[index]);
      in_range[index] = std::bit_cast<float>((value_bits & keep) | (outside_bits & ~keep));
    }
  }

  [[nodiscard]] SelectionScalarResult sample_value(SelectionSamplerContext& context,
                                                   SelectionPosition position) const override {
    auto selected = input->sample_value(context, position);
    if (selected.error) return selected;
    if (contains(*selected)) return when_in_range->sample_value(context, position);
    return when_out_of_range->sample_value(context, position);
  }

  [[nodiscard]] SelectionVolumeResult sample_volume(SelectionSamplerContext& context,
                                                     std::span<float> buffer,
                                                     SelectionDensityVolume volume) const override {
    if (auto result = check_exact_buffer(buffer, volume); !result) return result;
    // Vanilla evaluates the in-range branch before the selector in bulk.
    if (auto result = when_in_range->sample_volume(context, buffer, volume); !result) return result;
    return context.with_buffer(volume.size(), [&](SelectionSamplerContext& inner,
                                                  std::span<float> selector) -> SelectionVolumeResult {
      if (auto result = input->sample_volume(inner, selector, volume); !result) return result;
      return inner.with_buffer(volume.size(), [&](SelectionSamplerContext& nested,
                                                  std::span<float> outside) -> SelectionVolumeResult {
        if (auto result = when_out_of_range->sample_volume(nested, outside, volume); !result) return result;
        choose(buffer, std::span<const float>(selector.data(), selector.size()),
               std::span<const float>(outside.data(), outside.size()));
        return SelectionVolumeResult::ok();
      });
    });
  }

  SelectionSamplerPtr input;
  float min_inclusive;
  float max_exclusive;
  SelectionSamplerPtr when_in_range;
  SelectionSamplerPtr when_out_of_range;
};

class SelectionValues {
 public:
  [[nodiscard]] static SelectionValues constant(float value) noexcept {
    return SelectionValues(value, std::span<const float>{}, false);
  }
  [[nodiscard]] static SelectionValues from_buffer(std::span<const float> buffer) noexcept {
    return SelectionValues(0.0f, buffer, true);
  }

  [[nodiscard]] float get(std::size_t index) const noexcept {
    return buffered_ ? buffer_[index] : constant_;
  }

 private:
  SelectionValues(float value, std::span<const float> buffer, bool buffered) noexcept
      : constant_(value), buffer_(buffer), buffered_(buffered) {}

  float constant_;
  std::span<const float> buffer_;
  bool buffered_;
};

// An explicitly compiled value: a literal constant avoids scratch allocation.
class DensityValue {
 public:
  [[nodiscard]] static DensityValue constant(float value) { return DensityValue(value); }
  [[nodiscard]] static DensityValue sampler(SelectionSamplerPtr value) {
    if (!value) throw std::invalid_argument("DensityValue::sampler requires a sampler");
    return DensityValue(std::move(value));
  }

  [[nodiscard]] bool is_constant() const noexcept { return std::holds_alternative<float>(value_); }

  [[nodiscard]] SelectionScalarResult sample_value(SelectionSamplerContext& context,
                                                   const SelectionPosition& position) const {
    if (const auto* value = std::get_if<float>(&value_)) return SelectionScalarResult::ok(*value);
    return std::get<SelectionSamplerPtr>(value_)->sample_value(context, position);
  }

  // Bit y of each column marks the Ys whose alpha reads this value. Constants
  // and volumes taller than 64 need no mask (Rust returns None).
  [[nodiscard]] std::optional<std::vector<std::uint64_t>> needed(std::span<const float> alpha,
                                                                 const SelectionDensityVolume& volume,
                                                                 bool (*reads)(float)) const {
    const auto size_y = volume.sizes()[1];
    if (is_constant() || size_y > 64) return std::nullopt;
    const auto columns = volume.size() / size_y;
    std::vector<std::uint64_t> masks;
    masks.reserve(columns);
    for (std::size_t column = 0; column < columns; ++column) {
      std::uint64_t bits = 0;
      for (std::size_t y = 0; y < size_y; ++y) {
        if (reads(alpha[column * size_y + y])) bits |= std::uint64_t{1} << y;
      }
      masks.push_back(bits);
    }
    return masks;
  }

  template <class F>
  SelectionVolumeResult with_volume(SelectionSamplerContext& context, const SelectionDensityVolume& volume,
                                    const std::optional<std::vector<std::uint64_t>>& needed,
                                    F&& use_values) const {
    if (const auto* value = std::get_if<float>(&value_)) {
      return use_values(context, SelectionValues::constant(*value));
    }
    const auto& sampler = std::get<SelectionSamplerPtr>(value_);
    return context.with_buffer(
        volume.size(), [&](SelectionSamplerContext& inner, std::span<float> buffer) -> SelectionVolumeResult {
          auto result = needed ? sampler->sample_needed(inner, buffer, volume, *needed)
                               : sampler->sample_volume(inner, buffer, volume);
          if (!result) return result;
          return use_values(inner, SelectionValues::from_buffer(std::span<const float>(buffer.data(), buffer.size())));
        });
  }

 private:
  explicit DensityValue(float value) : value_(value) {}
  explicit DensityValue(SelectionSamplerPtr value) : value_(std::move(value)) {}

  std::variant<float, SelectionSamplerPtr> value_;
};

class LerpSampler final : public SelectionSampler {
 public:
  LerpSampler(SelectionSamplerPtr alpha_sampler, DensityValue first_value, DensityValue second_value)
      : alpha(std::move(alpha_sampler)), first(std::move(first_value)), second(std::move(second_value)) {
    if (!alpha) throw std::invalid_argument("LerpSampler requires an alpha sampler");
  }

  // Rust's exact endpoint shortcuts matter for signed zeros and NaN payloads.
  [[nodiscard]] static float interpolate(float a, float first_value, float second_value) noexcept {
    if (a == 0.0f) return first_value;
    if (a == 1.0f) return second_value;
    return first_value + a * (second_value - first_value);
  }

  [[nodiscard]] SelectionScalarResult sample_value(SelectionSamplerContext& context,
                                                   SelectionPosition position) const override {
    auto a = alpha->sample_value(context, position);
    if (a.error) return a;
    if (*a == 0.0f) return first.sample_value(context, position);
    if (*a == 1.0f) return second.sample_value(context, position);
    auto low = first.sample_value(context, position);
    if (low.error) return low;
    auto high = second.sample_value(context, position);
    if (high.error) return high;
    return SelectionScalarResult::ok(interpolate(*a, *low, *high));
  }

  [[nodiscard]] SelectionVolumeResult sample_volume(SelectionSamplerContext& context, std::span<float> buffer,
                                                     SelectionDensityVolume volume) const override {
    if (auto result = check_exact_buffer(buffer, volume); !result) return result;
    if (auto result = alpha->sample_volume(context, buffer, volume); !result) return result;
    // first is unread where alpha == 1; second is unread where alpha == 0.
    const auto alpha_values = std::span<const float>(buffer.data(), buffer.size());
    const auto first_needed = first.needed(alpha_values, volume, [](float a) { return a != 1.0f; });
    const auto second_needed = second.needed(alpha_values, volume, [](float a) { return a != 0.0f; });
    return first.with_volume(
        context, volume, first_needed,
        [&](SelectionSamplerContext& inner, const SelectionValues& low) -> SelectionVolumeResult {
          return second.with_volume(
              inner, volume, second_needed,
              [&](SelectionSamplerContext&, const SelectionValues& high) -> SelectionVolumeResult {
                for (std::size_t index = 0; index < buffer.size(); ++index) {
                  buffer[index] = interpolate(buffer[index], low.get(index), high.get(index));
                }
                return SelectionVolumeResult::ok();
              });
        });
  }

  SelectionSamplerPtr alpha;
  DensityValue first;
  DensityValue second;
};

struct InvalidIntervals {
  [[nodiscard]] static constexpr const char* message() noexcept {
    return "compiled interval selection requires one more branch than thresholds, at most 256 branches";
  }
  friend bool operator==(const InvalidIntervals&, const InvalidIntervals&) = default;
};

class IntervalSelectSampler;
struct IntervalSelectResult;

// Threshold order is preserved, including NaNs and equal thresholds.
class IntervalSelectSampler final : public SelectionSampler {
 public:
  [[nodiscard]] static IntervalSelectResult make(SelectionSamplerPtr selector,
                                                  std::vector<float> thresholds,
                                                  std::vector<SelectionSamplerPtr> branches);

  [[nodiscard]] SelectionScalarResult sample_value(SelectionSamplerContext& context,
                                                   SelectionPosition position) const override {
    auto value = input_->sample_value(context, position);
    if (value.error) return value;
    return branches_[select(*value)]->sample_value(context, position);
  }

  [[nodiscard]] SelectionVolumeResult sample_volume(SelectionSamplerContext& context, std::span<float> buffer,
                                                     SelectionDensityVolume volume) const override {
    if (auto result = check_exact_buffer(buffer, volume); !result) return result;
    const auto max_total = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(float);
    if (volume.size() > max_total / branches_.size()) {
      return SelectionVolumeResult::err(SelectionSampleError::from_volume(SelectionDensityError::VolumeTooLarge));
    }
    if (auto result = input_->sample_volume(context, buffer, volume); !result) return result;
    const auto total = volume.size() * branches_.size();
    return context.with_buffer(total, [&](SelectionSamplerContext& inner,
                                          std::span<float> values) -> SelectionVolumeResult {
      for (std::size_t branch = 0; branch < branches_.size(); ++branch) {
        auto result = branches_[branch]->sample_volume(
            inner, values.subspan(branch * volume.size(), volume.size()), volume);
        if (!result) return result;
      }
      // All children return before any output selection is applied.
      for (std::size_t index = 0; index < buffer.size(); ++index) {
        buffer[index] = values[select(buffer[index]) * volume.size() + index];
      }
      return SelectionVolumeResult::ok();
    });
  }

 private:
  IntervalSelectSampler(SelectionSamplerPtr selector, std::vector<float> thresholds,
                        std::vector<SelectionSamplerPtr> branches)
      : input_(std::move(selector)), thresholds_(std::move(thresholds)), branches_(std::move(branches)) {}

  [[nodiscard]] std::size_t select(float value) const noexcept {
    for (std::size_t index = 0; index < thresholds_.size(); ++index) {
      if (value < thresholds_[index]) return index;
    }
    return branches_.size() - 1;
  }

  SelectionSamplerPtr input_;
  std::vector<float> thresholds_;
  std::vector<SelectionSamplerPtr> branches_;
};

struct IntervalSelectResult {
  std::optional<IntervalSelectSampler> value;
  std::optional<InvalidIntervals> error;
  [[nodiscard]] bool ok() const noexcept { return value.has_value(); }
};

inline IntervalSelectResult IntervalSelectSampler::make(SelectionSamplerPtr selector,
                                                         std::vector<float> thresholds,
                                                         std::vector<SelectionSamplerPtr> branches) {
  const auto invalid = branches.size() > 256 ||
                       thresholds.size() == std::numeric_limits<std::size_t>::max() ||
                       thresholds.size() + 1 != branches.size();
  if (invalid || !selector) return {std::nullopt, InvalidIntervals{}};
  return {IntervalSelectSampler(std::move(selector), std::move(thresholds), std::move(branches)),
          std::nullopt};
}

}  // namespace density_selection_detail

// Public API ported from horizon-core's density::selection module.
using density_selection_detail::DensityValue;
using density_selection_detail::IntervalSelectResult;
using density_selection_detail::IntervalSelectSampler;
using density_selection_detail::InvalidIntervals;
using density_selection_detail::LerpSampler;
using density_selection_detail::RangeChoiceSampler;
using density_selection_detail::SelectionConstantSampler;
using density_selection_detail::SelectionDensityError;
using density_selection_detail::SelectionDensityVolume;
using density_selection_detail::SelectionDensityVolumeResult;
using density_selection_detail::SelectionPosition;
using density_selection_detail::SelectionSampleError;
using density_selection_detail::SelectionSampler;
using density_selection_detail::SelectionSamplerContext;
using density_selection_detail::SelectionSamplerPtr;
using density_selection_detail::SelectionScalarResult;
using density_selection_detail::SelectionVolumeResult;

}  // namespace facile::core
