#include "facile/world/block_ids.hpp"
#include "facile/world/generation.hpp"
#include "facile/world/end_islands.hpp"
#include "facile/core/density_arithmetic.hpp"
#include "facile/core/density_interpolation.hpp"
#include "facile/core/density_selection.hpp"
#include "facile/core/density_round_ops.hpp"
#include "facile/core/density_spline.hpp"
#include "facile/core/noise_normal.hpp"
#include "facile/core/terrain_density.hpp"
#include "trees.hpp"

#include <bit>
#include <compare>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace facile::world {
namespace {
namespace fs = std::filesystem;
using Json = core::json::Value;
namespace terrain = core::terrain;
using namespace core::interpolation;
using SamplerPtr = std::shared_ptr<const DensitySampler>;
using Position = std::array<std::int32_t, 3>;
using Value = DensityResult<float>;


double number(const Json& value, std::string_view field, double low, double high) {
  const auto n = value.as_f64();
  if (!n || !std::isfinite(*n) || *n < low || *n > high)
    throw std::invalid_argument("invalid worldgen number: " + std::string(field));
  return *n;
}

int integer_value(const Json& value, std::string_view field, int low, int high) {
  const double n = number(value, field, low, high);
  if (std::trunc(n) != n) throw std::invalid_argument("expected integer: " + std::string(field));
  return static_cast<int>(n);
}

int integer(const Json& object, std::string_view field, int low, int high) {
  return integer_value(object[field], field, low, high);
}

float noise_value(const Json& value, std::string_view field) {
  const float result = static_cast<float>(number(value, field, -std::numeric_limits<float>::max(),
                                                std::numeric_limits<float>::max()));
  if (result < -1e6F || result > 1e6F)
    throw std::invalid_argument("invalid density value: " + std::string(field));
  return result;
}

std::string identifier(const Json& value) {
  const auto* text = value.as_string();
  if (!text) throw std::invalid_argument("expected worldgen identifier");
  const auto colon = text->find(':');
  const std::string ns = colon == 0 || colon == std::string::npos ? "minecraft" : text->substr(0, colon);
  const std::string path = colon == std::string::npos ? *text : text->substr(colon + 1);
  constexpr auto valid = "abcdefghijklmnopqrstuvwxyz0123456789_.-";
  // Registry names are also relative file paths here. Reject dot segments before joining.
  if (ns.find_first_not_of(valid) != std::string::npos || ns.back() == '.' || path.empty() ||
      path.front() == '/' || path.back() == '/' || path.find("//") != std::string::npos ||
      path.find_first_not_of(std::string(valid) + '/') != std::string::npos ||
      path.find("./") != std::string::npos || path.back() == '.')
    throw std::invalid_argument("invalid worldgen identifier: " + *text);
  return ns + ':' + path;
}

BlockStateId terrain_block(const Json& value) {
  const auto name = identifier(value.is_object() ? value["id"] : value);
  if (auto block = known_block(name)) return *block;
  throw std::invalid_argument("unsupported terrain block: " + name);
}

// The terrain noise port has its own sampler interface. Only pointwise leaves
// cross this boundary; interpolation and arithmetic share one volume context.
class TerrainLeaf final : public DensitySampler {
public:
  explicit TerrainLeaf(terrain::SamplerPtr sampler) : sampler_(std::move(sampler)) {}
  Value sample_value(SamplerContext&, Position p) const override {
    terrain::SamplerContext context;
    return Value::ok(terrain::value_of(sampler_->sample_value(context, p)));
  }
private:
  terrain::SamplerPtr sampler_;
};

class Unary final : public DensitySampler {
public:
  Unary(core::UnaryOp op, SamplerPtr input) : op_(op), input_(std::move(input)) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    const auto value = input_->sample_value(ctx, p);
    if (!value) return value;
    return Value::ok(op_.apply(*value));
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    auto result = input_->sample_volume(ctx, output, volume);
    if (result) op_.apply_bulk(output.first(volume.size()));
    return result;
  }
private:
  core::UnaryOp op_;
  SamplerPtr input_;
};

class Binary final : public DensitySampler {
public:
  Binary(core::BinaryOp op, SamplerPtr left, SamplerPtr right)
      : op_(op), left_(std::move(left)), right_(std::move(right)) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    const auto a = left_->sample_value(ctx, p);
    if (!a) return a;
    if (auto result = core::binary_sample_short_circuit(op_, *a)) return Value::ok(*result);
    const auto b = right_->sample_value(ctx, p);
    if (!b) return b;
    return Value::ok(op_.apply(*a, *b));
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    auto left = left_->sample_volume(ctx, output, volume);
    if (!left) return left;
    return ctx.with_buffer(volume.size(), [&](SamplerContext& context, std::span<float> values) {
      auto right = right_->sample_volume(context, values, volume);
      if (!right) return right;
      op_.apply_bulk(output, values);
      return right;
    });
  }
private:
  core::BinaryOp op_;
  SamplerPtr left_, right_;
};

// Graph cycles are rejected while resolving named functions. Keep cached samples
// local to the worker evaluating this chunk, including the exact lattice stride.
class Cache final : public DensitySampler {
public:
  explicit Cache(SamplerPtr input) : input_(std::move(input)) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    auto& cell = ctx.cache(*this);
    if (cell.position == p && !std::isnan(cell.value)) return Value::ok(cell.value);
    if (cell.volume) {
      if (auto index = cell.volume->index_of_block(p)) return Value::ok(cell.buffer[*index]);
    }
    const auto result = input_->sample_value(ctx, p);
    if (result) {
      cell.position = p;
      cell.value = *result;
    }
    return result;
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    if (auto checked = check_buffer(output, volume); !checked) return checked;
    auto& cell = ctx.cache(*this);
    if (cell.volume != volume) {
      cell.volume.reset();
      cell.buffer.resize(volume.size());
      auto result = input_->sample_volume(ctx, cell.buffer, volume);
      if (!result) return result;
      cell.volume = volume;
    }
    std::copy(cell.buffer.begin(), cell.buffer.end(), output.begin());
    return DensityResult<void>::ok();
  }
private:
  SamplerPtr input_;
};

class Slice final : public DensitySampler {
public:
  Slice(SamplerPtr input, int axis, int coordinate)
      : input_(std::move(input)), axis_(axis), coordinate_(coordinate) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    p[axis_] = coordinate_;
    return input_->sample_value(ctx, p);
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    if (auto checked = check_buffer(output, volume); !checked) return checked;
    auto minimum = volume.minimum();
    minimum[axis_] = coordinate_;
    const auto [sx, sy, sz] = volume.sizes();
    Position shape{static_cast<int>(sx), static_cast<int>(sy), static_cast<int>(sz)};
    shape[axis_] = 1;
    auto plane = DensityVolume::make(shape, minimum, volume.steps());
    if (!plane) return discard_value(plane);
    const auto run = axis_ == 1 ? 1 : axis_ == 0 ? sy : sx * sy;
    const auto copies = volume.sizes()[axis_];
    return ctx.with_buffer(plane->size(), [&](SamplerContext& context, std::span<float> values) {
      auto result = input_->sample_volume(context, values, *plane);
      if (!result) return result;
      for (std::size_t i = 0; i < values.size(); i += run)
        for (std::size_t j = 0; j < copies; ++j)
          std::copy_n(values.data() + i, run, output.data() + i * copies + j * run);
      return result;
    });
  }
private:
  SamplerPtr input_;
  int axis_, coordinate_;
};

class DistancePoint final : public DensitySampler {
public:
  enum class Metric { Euclidean, Squared, Manhattan, Chebyshev };
  DistancePoint(Position point, Metric metric) : point_(point), metric_(metric) {}
  Value sample_value(SamplerContext&, Position p) const override {
    const auto delta = [&](int i) {
      return static_cast<float>(core::density_detail::wrapping_sub(point_[i], p[i]));
    };
    const float x = delta(0), y = delta(1), z = delta(2);
    if (metric_ == Metric::Manhattan) return Value::ok(std::abs(x) + std::abs(y) + std::abs(z));
    if (metric_ == Metric::Chebyshev) return Value::ok(std::max({std::abs(x), std::abs(y), std::abs(z)}));
    const float sum = x*x + y*y + z*z;
    return Value::ok(metric_ == Metric::Squared ? sum : static_cast<float>(std::sqrt(double(sum))));
  }
private:
  Position point_;
  Metric metric_;
};

// Preserve the separate scalar and bulk paths of both operands.
class PowerOrRound final : public DensitySampler {
public:
  PowerOrRound(SamplerPtr input, SamplerPtr operand, std::optional<core::RoundMode> mode)
      : input_(std::move(input)), operand_(std::move(operand)), mode_(mode) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    const auto a = input_->sample_value(ctx, p);
    if (!a) return a;
    const auto b = operand_->sample_value(ctx, p);
    if (!b) return b;
    return Value::ok(apply(*a, *b));
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    auto result = input_->sample_volume(ctx, output, volume);
    if (!result) return result;
    return ctx.with_buffer(volume.size(), [&](SamplerContext& context, std::span<float> values) {
      auto rhs = operand_->sample_volume(context, values, volume);
      if (!rhs) return rhs;
      for (std::size_t i = 0; i < values.size(); ++i) output[i] = apply(output[i], values[i]);
      return rhs;
    });
  }
private:
  float apply(float a, float b) const {
    return mode_ ? core::round_mode_apply(*mode_, a, b) : static_cast<float>(core::java_power(a, b));
  }
  SamplerPtr input_, operand_;
  std::optional<core::RoundMode> mode_;
};

using Curve = core::CubicSpline<SamplerPtr>;
class Spline final : public DensitySampler {
public:
  explicit Spline(Curve curve) : curve_(std::move(curve)) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    auto coordinate = [&](const SamplerPtr& input) { return input->sample_value(ctx, p); };
    auto result = curve_.sample<SampleError>(coordinate);
    return result.error ? Value::err(*result.error) : Value::ok(*result);
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    if (auto checked = check_buffer(output, volume); !checked) return checked;
    // Nested curves often share the same named erosion and ridge coordinates.
    std::map<const DensitySampler*, std::vector<float>> samples;
    for (std::size_t i = 0; i < volume.size(); ++i) {
      auto coordinate = [&](const SamplerPtr& input) {
        auto [it, inserted] = samples.try_emplace(input.get());
        if (inserted) {
          it->second.resize(volume.size());
          auto result = input->sample_volume(ctx, it->second, volume);
          if (!result) return Value::err(*result.error);
        }
        return Value::ok(it->second[i]);
      };
      auto result = curve_.sample<SampleError>(coordinate);
      if (result.error) return DensityResult<void>::err(*result.error);
      output[i] = *result;
    }
    return DensityResult<void>::ok();
  }
private:
  Curve curve_;
};

class SurfaceSearch final : public DensitySampler {
public:
  SurfaceSearch(SamplerPtr density, SamplerPtr upper, int lower, int height)
      : density_(std::move(density)), upper_(std::move(upper)), lower_(lower), height_(height) {}
  Value sample_value(SamplerContext& ctx, Position p) const override {
    const auto upper = upper_->sample_value(ctx, p);
    if (!upper) return upper;
    const int cell = terrain::detail::floor_i32(double(*upper / static_cast<float>(height_)));
    int y = core::density_detail::wrapping_mul(cell, height_);
    if (y <= lower_) return Value::ok(static_cast<float>(lower_));
    while (y >= lower_) {
      const auto density = density_->sample_value(ctx, {p[0], y, p[2]});
      if (!density) return density;
      if (*density > 0) return Value::ok(static_cast<float>(y));
      if (y < INT32_MIN + height_) return Value::err(SampleError::of(SampleError::Kind::SurfaceSearchOverflow));
      y -= height_;
    }
    return Value::ok(static_cast<float>(lower_));
  }
private:
  SamplerPtr density_, upper_;
  int lower_, height_;
};

class Gradient final : public DensitySampler {
public:
  explicit Gradient(const Json& node) {
    const auto* axis = node["axis"].as_string();
    if (!axis || axis->size() != 1 || axis->front() < 'x' || axis->front() > 'z')
      throw std::invalid_argument("invalid gradient axis");
    axis_ = axis->front() - 'x';
    const auto* tiling = node["tiling"].as_string();
    if (node.contains("tiling") && (!tiling || *tiling != "clamp_to_edge"))
      throw std::invalid_argument("unsupported gradient tiling");
    from_ = integer(node, "from_coordinate", INT32_MIN, INT32_MAX);
    to_ = integer(node, "to_coordinate", INT32_MIN, INT32_MAX);
    if (from_ == to_) throw std::invalid_argument("zero gradient period");
    low_ = static_cast<float>(number(node["from_value"], "from_value", -1e6, 1e6));
    const float high = static_cast<float>(number(node["to_value"], "to_value", -1e6, 1e6));
    factor_ = (high - low_) / distance(to_);
  }
  Value sample_value(SamplerContext&, Position p) const override {
    const int coordinate = std::clamp(p[axis_], std::min(from_, to_), std::max(from_, to_));
    return Value::ok(low_ + distance(coordinate) * factor_);
  }
private:
  float distance(int coordinate) const {
    const auto delta = static_cast<std::uint32_t>(coordinate) - static_cast<std::uint32_t>(from_);
    return static_cast<float>(std::bit_cast<std::int32_t>(delta));
  }
  int axis_, from_, to_;
  float low_, factor_;
};

class NormalStack final : public terrain::Noise {
public:
  explicit NormalStack(core::normal_detail::NoiseStack stack) : stack_(std::move(stack)) {}
  terrain::Range range() const override { return stack_.range(); }
  float get2(double x, double z) const override { return stack_.get2(x, z); }
  float get3(double x, double y, double z) const override { return stack_.get3(x, y, z); }
private:
  core::normal_detail::NoiseStack stack_;
};

// shift_a and shift_b are constant along a column. B uses the noise's XY plane.
class ColumnShift final : public DensitySampler {
public:
  ColumnShift(terrain::NoisePtr noise, bool transpose) : noise_(std::move(noise)), transpose_(transpose) {}

  Value sample_value(SamplerContext&, Position p) const override {
    return Value::ok(offset(p[0], p[2]));
  }
  DensityResult<void> sample_volume(SamplerContext&, std::span<float> output,
                                    DensityVolume volume) const override {
    if (auto checked = check_buffer(output, volume); !checked) return checked;
    const auto [sx, sy, sz] = volume.sizes();
    for (std::size_t z = 0; z < sz; ++z) {
      for (std::size_t x = 0; x < sx; ++x) {
        const float shift = offset(volume.coordinate(0, x), volume.coordinate(2, z));
        std::fill_n(output.begin() + (x + z * sx) * sy, sy, shift);
      }
    }
    return DensityResult<void>::ok();
  }
private:
  float offset(int x, int z) const {
    return 4.0F * (transpose_ ? noise_->get3(z * 0.25, x * 0.25, 0.0)
                             : noise_->get3(x * 0.25, 0.0, z * 0.25));
  }
  terrain::NoisePtr noise_;
  bool transpose_;
};

class ShiftedNoise final : public DensitySampler {
public:
  ShiftedNoise(terrain::NoisePtr noise, double xz_scale, double y_scale,
               SamplerPtr x, SamplerPtr y, SamplerPtr z)
      : noise_(std::move(noise)), xz_scale_(xz_scale), y_scale_(y_scale),
        x_(std::move(x)), y_(std::move(y)), z_(std::move(z)) {}

  Value sample_value(SamplerContext& ctx, Position p) const override {
    const auto x = x_->sample_value(ctx, p);
    if (!x) return x;
    double y = p[1] * y_scale_;
    if (y_) {
      const auto shift = y_->sample_value(ctx, p);
      if (!shift) return shift;
      y += *shift;
    }
    const auto z = z_->sample_value(ctx, p);
    if (!z) return z;
    return Value::ok(noise_->get3(p[0] * xz_scale_ + *x, y, p[2] * xz_scale_ + *z));
  }
  DensityResult<void> sample_volume(SamplerContext& ctx, std::span<float> output,
                                    DensityVolume volume) const override {
    if (auto checked = check_buffer(output, volume); !checked) return checked;
    if (auto result = x_->sample_volume(ctx, output, volume); !result) return result;
    auto sample_z = [&](SamplerContext& context, std::span<const float> dy) {
      return context.with_buffer(volume.size(), [&](SamplerContext& inner, std::span<float> dz) {
        if (auto result = z_->sample_volume(inner, dz, volume); !result) return result;
        return visit(volume, [&](std::size_t i, Position p) {
          double y = p[1] * y_scale_;
          if (!dy.empty()) y += dy[i];
          output[i] = noise_->get3(p[0] * xz_scale_ + output[i], y, p[2] * xz_scale_ + dz[i]);
          return DensityResult<void>::ok();
        });
      });
    };
    if (!y_) return sample_z(ctx, {});
    return ctx.with_buffer(volume.size(), [&](SamplerContext& inner, std::span<float> dy) {
      if (auto result = y_->sample_volume(inner, dy, volume); !result) return result;
      return sample_z(inner, dy);
    });
  }
private:
  terrain::NoisePtr noise_;
  double xz_scale_, y_scale_;
  SamplerPtr x_, y_, z_;
};

core::NormalNoise decode_noise(const Json& json) {
  auto builder = core::NormalNoise::builder();
  builder.set_base_octave(integer(json, "base_octave", -32, 32));
  const int count = json.contains("octave_count") ? integer(json, "octave_count", 1, 32) : 1;
  if (builder.set_octave_count(count)) throw std::invalid_argument("invalid octave count");
  if (json.contains("base_amplitude"))
    builder.set_base_amplitude(number(json["base_amplitude"], "base_amplitude", 1e-5F, 1e6));
  if (json.contains("normalize")) {
    const auto& mode = json["normalize"];
    if (auto flag = mode.as_bool())
      builder.set_normalization(*flag ? core::Normalization::Enabled : core::Normalization::Disabled);
    else if (mode.as_string() && *mode.as_string() == "legacy")
      builder.set_normalization(core::Normalization::Legacy);
    else throw std::invalid_argument("invalid noise normalization");
  }
  if (json.contains("amplitude_modifiers")) {
    const auto* modifiers = json["amplitude_modifiers"].as_array();
    if (!modifiers || (!modifiers->empty() && modifiers->size() != static_cast<std::size_t>(count)))
      throw std::invalid_argument("invalid noise amplitude count");
    for (std::size_t i = 0; i < modifiers->size(); ++i) {
      const double v = number((*modifiers)[i], "amplitude_modifiers", 0, 1e6);
      if (std::signbit(v) || builder.set_amplitude_modifier(static_cast<int>(i), v))
        throw std::invalid_argument("invalid noise amplitude");
    }
  }
  auto result = builder.build();
  if (!result.ok()) throw std::invalid_argument("invalid normal noise");
  return std::move(*result.value);
}

class WorldgenResources {
public:
  WorldgenResources(const fs::path& data, const fs::path& base) : roots_{data, base} {}

  bool contains(const fs::path& relative) const {
    for (const auto& root : roots_)
      if (!root.empty() && fs::is_regular_file(root / relative)) return true;
    return false;
  }

  Json resource(const char* category, const std::string& name) const {
    return load(fs::path("worldgen") / category, name);
  }

  std::vector<BlockStateId> block_tag(const std::string& name) const {
    std::vector<BlockStateId> blocks;
    std::set<std::string> visited;
    const auto collect = [&](auto&& self, const std::string& tag, int depth) -> void {
      if (depth > 128) throw std::invalid_argument("block tag nesting exceeds 128");
      if (!visited.insert(tag).second) return;
      const auto json = load("tags/block", tag);
      const auto* entries = json["values"].as_array();
      if (!entries) throw std::invalid_argument("invalid block tag: " + tag);
      for (const auto& entry : *entries) {
        const auto* id = entry.as_string();
        if (!id) throw std::invalid_argument("expected block tag entry: " + tag);
        if (id->starts_with('#')) self(self, identifier(id->substr(1)), depth + 1);
        // A vanilla tag may also list blocks outside the local block palette.
        else if (auto block = known_block(identifier(entry))) {
          blocks.push_back(*block);
          if (is_vine(*block))
            for (auto face = kVineWestState; face <= kVineNorthState; ++face) blocks.push_back(face);
          if (*block == kOakLogState) {
            blocks.push_back(kOakLogXState);
            blocks.push_back(kOakLogZState);
          }
          // A block tag includes every state, including flowing and falling levels.
          if (*block == kWaterState)
            for (auto level = kWaterFlowStart; level <= kFallingWater; ++level) blocks.push_back(level);
        }
      }
    };
    collect(collect, name, 0);
    return blocks;
  }

private:
  Json load(const fs::path& category, const std::string& name) const {
    const auto colon = name.find(':');
    const auto relative = fs::path(name.substr(0, colon)) / category / (name.substr(colon + 1) + ".json");
    for (const auto& root : roots_) {
      if (!root.empty() && fs::is_regular_file(root / relative))
        return OverworldGenerator::load_density_resource(root / relative);
    }
    throw std::invalid_argument("missing worldgen " + category.filename().string() + ": " + name);
  }
  std::array<fs::path, 2> roots_;
};

class DensityLoader {
public:
  DensityLoader(std::int64_t seed, const fs::path& data, const fs::path& base,
                bool legacy_random = false)
      : seed_(seed), legacy_random_(legacy_random),
        root_(core::XoroshiroRandom(seed).fork_positional()),
        legacy_root_(core::LegacyRandom(seed).fork_positional()), resources_(data, base) {}

  // Standalone settings for installations without a prepared overworld data pack.
  SamplerPtr standalone() {
    noises_["facile:relief"] = make_noise("facile:relief", core::json::parse(
        R"({"base_octave":-7,"octave_count":4})"));
    return compile(core::json::parse(R"({
      "type":"interpolated", "cell_size_xz":4, "cell_size_y":8,
      "input":{"type":"add",
        "left":{"type":"gradient", "axis":"y", "from_coordinate":-64, "to_coordinate":192,
                "from_value":1, "to_value":-1},
        "right":{"type":"add",
          "left":{"type":"mul", "left":0.22,
                  "right":{"type":"noise", "noise":"facile:relief", "xz_scale":1, "y_scale":0}},
          "right":{"type":"mul", "left":0.035,
                   "right":{"type":"old_blended_noise", "xz_scale":0.25, "y_scale":0.125,
                            "xz_factor":40, "y_factor":120, "smear_scale_multiplier":8}}
        }
      }
    })"));
  }

  SamplerPtr compile(const Json& node, unsigned depth = 0) {
    if (depth > 256) throw std::invalid_argument("density nesting exceeds 256");
    if (node.is_string()) {
      const auto name = identifier(node);
      if (auto it = functions_.find(name); it != functions_.end()) return it->second;
      if (!active_.insert(name).second) throw std::invalid_argument("cyclic density: " + name);
      auto sampler = compile(resources_.resource("density_function", name), depth + 1);
      active_.erase(name);
      return functions_[name] = std::move(sampler);
    }
    const auto kind = node.is_number() ? "minecraft:constant" : identifier(node["type"]);
    if (kind == "minecraft:end_outer_islands") return make_end_islands(seed_);
    if (kind == "minecraft:constant") {
      const auto& value = node.is_number() ? node : node["value"];
      return std::make_shared<core::SelectionConstantSampler>(noise_value(value, "density"));
    }
    if (kind == "minecraft:cache") return std::make_shared<Cache>(compile(node["input"], depth + 1));
    // WorldField::fallback and EmptyBlender for fresh terrain without structures.
    if (kind == "minecraft:blend_alpha") return std::make_shared<core::SelectionConstantSampler>(1.F);
    if (kind == "minecraft:blend_offset" || kind == "minecraft:beardifier")
      return std::make_shared<core::SelectionConstantSampler>(0.F);
    if (kind == "minecraft:blend_density") return compile(node["input"], depth + 1);
    if (kind == "minecraft:spline") return std::make_shared<Spline>(spline(node["spline"], depth + 1));
    if (kind == "minecraft:find_top_surface") {
      auto density = compile(node["density"], depth + 1);
      auto upper = compile(node["upper_bound"], depth + 1);
      auto search = std::make_shared<SurfaceSearch>(std::move(density), std::move(upper),
          integer(node, "lower_bound", -4064, 4062), integer(node, "cell_height", 1, INT32_MAX));
      return std::make_shared<Slice>(std::move(search), 1, 0);
    }
    if (kind == "minecraft:pow") {
      auto base = compile(node["base"], depth + 1);
      return std::make_shared<PowerOrRound>(std::move(base), compile(node["exponent"], depth + 1), std::nullopt);
    }
    using core::RoundMode;
    static const std::map<std::string_view, RoundMode> rounding{
        {"minecraft:floor", RoundMode::Floor}, {"minecraft:round", RoundMode::Round},
        {"minecraft:ceil", RoundMode::Ceil}, {"minecraft:truncate", RoundMode::Truncate}};
    if (auto it = rounding.find(kind); it != rounding.end()) {
      auto input = compile(node["input"], depth + 1);
      auto step = node.contains("multiple") ? compile(node["multiple"], depth + 1)
                                          : std::make_shared<core::SelectionConstantSampler>(1.F);
      return std::make_shared<PowerOrRound>(std::move(input), std::move(step), it->second);
    }
    if (kind == "minecraft:slice") {
      const auto* axis = node["axis"].as_string();
      if (!axis || axis->size() != 1 || axis->front() < 'x' || axis->front() > 'z')
        throw std::invalid_argument("invalid slice axis");
      return std::make_shared<Slice>(compile(node["input"], depth + 1), axis->front() - 'x',
                                     integer(node, "coordinate", INT32_MIN, INT32_MAX));
    }
    if (kind == "minecraft:distance_to_point") {
      using Metric = DistancePoint::Metric;
      static const std::map<std::string_view, Metric> metrics{
          {"euclidean", Metric::Euclidean}, {"euclidean_squared", Metric::Squared},
          {"manhattan", Metric::Manhattan}, {"chebyshev", Metric::Chebyshev}};
      const auto* point = node["point"].as_array();
      const auto* metric = node["metric"].as_string();
      if (!point || point->size() != 3 || !metric || !metrics.contains(*metric))
        throw std::invalid_argument("invalid distance_to_point");
      Position value{};
      for (int i = 0; i < 3; ++i) value[i] = integer_value((*point)[i], "point", INT32_MIN, INT32_MAX);
      return std::make_shared<DistancePoint>(value, metrics.at(*metric));
    }
    if (kind == "minecraft:gradient") return std::make_shared<Gradient>(node);
    if (kind == "minecraft:interpolated") {
      const int xz = integer(node, "cell_size_xz", 1, INT32_MAX);
      const int y = integer(node, "cell_size_y", 1, INT32_MAX);
      auto sampler = InterpolatedSampler::make(compile(node["input"], depth + 1), xz, y);
      return std::make_shared<InterpolatedSampler>(std::move(*sampler));
    }
    using core::UnaryOp;
    using core::BinaryOp;
    if (kind == "minecraft:range_choice") {
      auto input = compile(node["input"], depth + 1);
      const float min = noise_value(node["min_inclusive"], "min_inclusive");
      const float max = noise_value(node["max_exclusive"], "max_exclusive");
      auto inside = compile(node["when_in_range"], depth + 1);
      auto outside = compile(node["when_out_of_range"], depth + 1);
      const auto* a = dynamic_cast<const core::SelectionConstantSampler*>(inside.get());
      const auto* b = dynamic_cast<const core::SelectionConstantSampler*>(outside.get());
      if (a && b)
        return std::make_shared<Unary>(UnaryOp::constant_range_choice(min, max, a->value, b->value),
                                       std::move(input));
      return std::make_shared<core::RangeChoiceSampler>(std::move(input), min, max,
                                                        std::move(inside), std::move(outside));
    }
    if (kind == "minecraft:lerp") {
      auto alpha = compile(node["alpha"], depth + 1);
      auto first = compile(node["first"], depth + 1);
      auto second = compile(node["second"], depth + 1);
      using core::DensityValue;
      auto low = DensityValue::sampler(first);
      auto high = DensityValue::sampler(second);
      if (const auto* a = dynamic_cast<const core::SelectionConstantSampler*>(first.get()))
        low = DensityValue::constant(a->value);
      else if (const auto* b = dynamic_cast<const core::SelectionConstantSampler*>(second.get()))
        high = DensityValue::constant(b->value);
      return std::make_shared<core::LerpSampler>(std::move(alpha), std::move(low), std::move(high));
    }
    if (kind == "minecraft:interval_select") {
      const auto* raw = node["thresholds"].as_array();
      const auto* functions = node["functions"].as_array();
      if (!raw || !functions || functions->size() < 2 || functions->size() > 256 ||
          raw->size() != functions->size() - 1)
        throw std::invalid_argument("invalid interval selection");
      std::vector<float> thresholds;
      for (const auto& threshold : *raw) {
        const float value = noise_value(threshold, "thresholds");
        // Rust's f32::total_cmp orders -0 before +0 and allows repeated thresholds.
        if (!thresholds.empty() && std::strong_order(thresholds.back(), value) > 0)
          throw std::invalid_argument("unordered interval thresholds");
        thresholds.push_back(value);
      }
      auto input = compile(node["input"], depth + 1);
      std::vector<SamplerPtr> branches;
      for (const auto& branch : *functions) branches.push_back(compile(branch, depth + 1));
      auto result = core::IntervalSelectSampler::make(std::move(input), std::move(thresholds),
                                                      std::move(branches));
      if (!result.ok()) throw std::invalid_argument(core::InvalidIntervals::message());
      return std::make_shared<core::IntervalSelectSampler>(std::move(*result.value));
    }
    static const std::map<std::string_view, UnaryOp> unary{
        {"minecraft:abs", UnaryOp::abs()}, {"minecraft:square", UnaryOp::square()},
        {"minecraft:cube", UnaryOp::cube()}, {"minecraft:sqrt", UnaryOp::sqrt()},
        {"minecraft:half_negative", UnaryOp::leaky_relu(0.5F)},
        {"minecraft:quarter_negative", UnaryOp::leaky_relu(0.25F)},
        {"minecraft:reciprocal", UnaryOp::reciprocal()}, {"minecraft:negate", UnaryOp::negate()},
        {"minecraft:squeeze", UnaryOp::squeeze()}, {"minecraft:log", UnaryOp::log()},
        {"minecraft:sign", UnaryOp::sign()}};
    if (auto it = unary.find(kind); it != unary.end())
      return std::make_shared<Unary>(it->second, compile(node["input"], depth + 1));
    if (kind == "minecraft:clamp") {
      const float low = static_cast<float>(number(node["min"], "min", -1e6, 1e6));
      const float high = static_cast<float>(number(node["max"], "max", -1e6, 1e6));
      if (high < low) throw std::invalid_argument("invalid density clamp bounds");
      return std::make_shared<Unary>(UnaryOp::clamp(low, high), compile(node["input"], depth + 1));
    }
    // Until graph compilation infers the right input's range, use conservative bounds.
    constexpr float infinity = std::numeric_limits<float>::infinity();
    static const std::map<std::string_view, BinaryOp> binary{
        {"minecraft:add", BinaryOp::add()}, {"minecraft:sub", BinaryOp::subtract()},
        {"minecraft:mul", BinaryOp::multiply()}, {"minecraft:div", BinaryOp::divide()},
        {"minecraft:min", BinaryOp::minimum(-infinity)}, {"minecraft:max", BinaryOp::maximum(infinity)}};
    if (auto it = binary.find(kind); it != binary.end()) {
      auto left = compile(node["left"], depth + 1);
      return std::make_shared<Binary>(it->second, std::move(left), compile(node["right"], depth + 1));
    }
    if (kind == "minecraft:noise" || kind == "minecraft:shift" ||
        kind == "minecraft:shift_a" || kind == "minecraft:shift_b") {
      const auto name = identifier(node["noise"]);
      auto& noise = noises_[name];
      if (!noise) noise = make_noise(name, resources_.resource("noise", name));
      if (kind == "minecraft:shift_a" || kind == "minecraft:shift_b")
        return std::make_shared<ColumnShift>(noise, kind == "minecraft:shift_b");
      if (kind == "minecraft:shift") {
        auto input = std::make_shared<TerrainLeaf>(std::make_shared<terrain::NoiseSampler>(noise, 0.25, 0.25));
        return std::make_shared<Unary>(UnaryOp::multiply(4.0F), std::move(input));
      }
      constexpr auto limit = std::numeric_limits<double>::max();
      const double xz_scale = number(node["xz_scale"], "xz_scale", -limit, limit);
      const double y_scale = number(node["y_scale"], "y_scale", -limit, limit);
      // Only a literal positive zero can be elided. In particular, omitting
      // the Y addition preserves the sign of a scaled negative zero.
      auto shift = [&](std::string_view field) -> SamplerPtr {
        if (!node.contains(field)) return {};
        auto input = compile(node[field], depth + 1);
        const auto* c = dynamic_cast<const core::SelectionConstantSampler*>(input.get());
        if (!node[field].is_string() && c && std::bit_cast<std::uint32_t>(c->value) == 0) return {};
        return input;
      };
      auto x = shift("shift_x");
      auto z = shift("shift_z");
      auto y = shift("shift_y");
      if (!x && !y && !z)
        return std::make_shared<TerrainLeaf>(std::make_shared<terrain::NoiseSampler>(noise, xz_scale, y_scale));
      if (!x) x = std::make_shared<core::SelectionConstantSampler>(0.0F);
      if (!z) z = std::make_shared<core::SelectionConstantSampler>(0.0F);
      return std::make_shared<ShiftedNoise>(noise, xz_scale, y_scale, std::move(x), std::move(y), std::move(z));
    }
    if (kind == "minecraft:old_blended_noise") {
      const auto scale = [&](std::string_view key) { return number(node[key], key, 0.001, 1000); };
      const terrain::BlendedNoise blended{scale("xz_scale"), scale("y_scale"), scale("xz_factor"),
                                 scale("y_factor"), number(node["smear_scale_multiplier"],
                                                          "smear_scale_multiplier", 1, 8)};
      if (legacy_random_) {
        auto random = core::LegacyRandom(seed_);
        auto compiled = blended.compile(random);
        if (auto* sampler = std::get_if<terrain::SamplerPtr>(&compiled))
          return std::make_shared<TerrainLeaf>(*sampler);
        throw std::invalid_argument("invalid blended terrain noise");
      }
      auto random = root_.from_hash_of("minecraft:terrain");
      auto compiled = blended.compile(random);
      if (auto* sampler = std::get_if<terrain::SamplerPtr>(&compiled))
        return std::make_shared<TerrainLeaf>(*sampler);
      throw std::invalid_argument("invalid blended terrain noise");
    }
    throw std::invalid_argument("unsupported density function: " + kind);
  }

private:
  std::int64_t seed_;
  bool legacy_random_;

  Curve spline(const Json& node, unsigned depth) {
    if (depth > 256) throw std::invalid_argument("spline nesting exceeds 256");
    const auto scalar = [](const Json& value) {
      constexpr double limit = std::numeric_limits<float>::max();
      return static_cast<float>(number(value, "spline", -limit, limit));
    };
    if (node.is_number()) return Curve::constant(scalar(node));
    auto coordinate = compile(node["coordinate"], depth + 1);
    const auto* raw = node["points"].as_array();
    if (!raw) throw std::invalid_argument("missing spline points");
    std::vector<core::SplinePoint<SamplerPtr>> points;
    points.reserve(raw->size());
    for (const auto& point : *raw) {
      points.emplace_back(scalar(point["location"]), spline(point["value"], depth + 1),
                          scalar(point["derivative"]));
    }
    auto curve = Curve::multipoint(std::move(coordinate), std::move(points));
    if (curve.error) throw std::invalid_argument(std::string(core::spline_error_message(*curve.error)));
    return std::move(*curve);
  }

  terrain::NoisePtr make_noise(const std::string& name, const Json& definition) const {
    const auto decoded = decode_noise(definition);
    if (legacy_random_) {
      auto random = legacy_root_.from_hash_of(name);
      auto stack = decoded.create(random);
      if (!stack.ok()) throw std::invalid_argument("invalid noise stack: " + name);
      return std::make_shared<NormalStack>(std::move(*stack.value));
    }
    auto random = root_.from_hash_of(name);
    auto stack = decoded.create(random);
    if (!stack.ok()) throw std::invalid_argument("invalid noise stack: " + name);
    return std::make_shared<NormalStack>(std::move(*stack.value));
  }

  core::XoroshiroPositionalRandom root_;
  core::LegacyPositionalRandom legacy_root_;
  WorldgenResources resources_;
  std::map<std::string, SamplerPtr> functions_;
  std::map<std::string, terrain::NoisePtr> noises_;
  std::set<std::string> active_;
};

const core::json::Array& array_field(const Json& node, const char* key, std::size_t limit = 8192) {
  const auto* entries = node[key].as_array();
  if (!entries || entries->size() > limit) throw std::invalid_argument(std::string("invalid array: ") + key);
  return *entries;
}

TreePlacement tree_modifier(const Json& modifier) {
  const auto kind = identifier(modifier["type"]);
  if (kind == "minecraft:count") {
    TreePlacement result{TreePlacement::Count};
    const auto& count = modifier["count"];
    if (count.is_number()) result.value = integer_value(count, "count", 0, 4096);
    else {
      if (identifier(count["type"]) != "minecraft:weighted_list")
        throw std::invalid_argument("unsupported tree count provider");
      for (const auto& entry : array_field(count, "distribution")) {
        result.value += integer(entry, "weight", 0, INT32_MAX - result.value);
        result.counts.emplace_back(result.value, integer(entry, "data", 0, 4096));
      }
      if (!result.value) throw std::invalid_argument("zero total tree count weight");
    }
    return result;
  }
  if (kind == "minecraft:in_square") return {TreePlacement::InSquare};
  if (kind == "minecraft:biome") return {TreePlacement::Biome};
  if (kind == "minecraft:surface_water_depth_filter")
    return {TreePlacement::WaterDepth, integer(modifier, "max_water_depth", INT32_MIN, INT32_MAX)};
  if (kind == "minecraft:heightmap") {
    const auto* map = modifier["heightmap"].as_string();
    if (map && (*map == "OCEAN_FLOOR" || *map == "OCEAN_FLOOR_WG")) return {TreePlacement::Floor};
    if (map && (*map == "WORLD_SURFACE" || *map == "WORLD_SURFACE_WG")) return {TreePlacement::Surface};
  }
  if (kind == "minecraft:block_predicate_filter") {
    const auto& predicate = modifier["predicate"];
    if (identifier(predicate["type"]) == "minecraft:would_survive" && !predicate.contains("offset") &&
        identifier(predicate["state"]) == "minecraft:oak_sapling") return {TreePlacement::Sapling};
  }
  throw std::invalid_argument("unsupported tree placement modifier: " + kind);
}

TreeFeature::LogDecoration attached_to_logs(const WorldgenResources& loader, const Json& decorator) {
  if (identifier(decorator["type"]) != "minecraft:attached_to_logs")
    throw std::invalid_argument("unsupported log decorator");
  TreeFeature::LogDecoration result;
  result.probability = static_cast<float>(number(decorator["probability"], "probability", 0, 1));
  for (const auto& direction : array_field(decorator, "directions", 64)) {
    const auto* name = direction.as_string();
    if (!name) throw std::invalid_argument("expected direction name");
    if (*name == "up") result.directions.emplace_back(0, 1, 0);
    else if (*name == "down") result.directions.emplace_back(0, -1, 0);
    else if (*name == "west") result.directions.emplace_back(-1, 0, 0);
    else if (*name == "east") result.directions.emplace_back(1, 0, 0);
    else if (*name == "north") result.directions.emplace_back(0, 0, -1);
    else if (*name == "south") result.directions.emplace_back(0, 0, 1);
    else throw std::invalid_argument("unknown log attachment direction");
  }
  if (result.directions.empty()) throw std::invalid_argument("empty log attachment directions");
  const auto& ref = decorator["block_provider"];
  const auto provider = ref.is_string() ? loader.resource("block_state_provider", identifier(ref)) : ref;
  if (!provider.contains("type")) result.constant = terrain_block(provider);
  else {
    if (identifier(provider["type"]) != "minecraft:weighted") throw std::invalid_argument("unsupported log provider");
    int total = 0;
    for (const auto& entry : array_field(provider, "entries")) {
      total += integer(entry, "weight", 0, INT32_MAX - total);
      result.entries.emplace_back(total, terrain_block(entry["data"]));
    }
    if (!total) throw std::invalid_argument("zero log provider weight");
  }
  return result;
}

TreeFeature decode_tree(const WorldgenResources& loader, const Json& feature) {
  TreeFeature tree;
  tree.trunk = terrain_block(feature["trunk_provider"]);
  if (identifier(feature["type"]) == "minecraft:fallen_tree") {
    tree.fallen = true;
    const auto& length = feature["log_length"];
    if (identifier(length["type"]) != "minecraft:uniform") throw std::invalid_argument("unsupported log length");
    tree.min_length = integer(length, "min_inclusive", 0, 16);
    tree.max_length = integer(length, "max_inclusive", tree.min_length, 16);
    for (const auto& decorator : array_field(feature, "stump_decorators", 1)) {
      if (identifier(decorator["type"]) != "minecraft:trunk_vine") throw std::invalid_argument("unsupported stump decorator");
      tree.stump_vine = true;
    }
    for (const auto& decorator : array_field(feature, "log_decorators"))
      tree.log_decorators.push_back(attached_to_logs(loader, decorator));
    return tree;
  }
  const auto& trunk = feature["trunk_placer"];
  const auto& foliage = feature["foliage_placer"];
  const auto& size = feature["minimum_size"];
  if (feature.contains("ignore_vines") && !feature["ignore_vines"].as_bool())
    throw std::invalid_argument("expected boolean ignore_vines");
  tree.ignore_vines = feature["ignore_vines"].as_bool().value_or(false);
  tree.fancy_trunk = identifier(trunk["type"]) == "minecraft:fancy_trunk_placer";
  tree.fancy_foliage = identifier(foliage["type"]) == "minecraft:fancy_foliage_placer";
  if (identifier(feature["type"]) != "minecraft:tree" ||
      (!tree.fancy_trunk && identifier(trunk["type"]) != "minecraft:straight_trunk_placer") ||
      (!tree.fancy_foliage && identifier(foliage["type"]) != "minecraft:blob_foliage_placer") ||
      identifier(size["type"]) != "minecraft:two_layers_feature_size" ||
      !feature["root_placer"].is_null())
    throw std::invalid_argument("unsupported oak tree configuration");
  for (const auto& decorator : array_field(feature, "decorators", 256)) {
    const auto type = identifier(decorator["type"]);
    if (type == "minecraft:trunk_vine") {
      tree.decorators.push_back({TreeFeature::DecoratorKind::TrunkVine, 0.F});
    } else if (type == "minecraft:leave_vine") {
      tree.decorators.push_back({TreeFeature::DecoratorKind::LeaveVine,
                                 static_cast<float>(number(decorator["probability"], "probability", 0, 1))});
    } else if (type == "minecraft:beehive") {
      tree.decorators.push_back({TreeFeature::DecoratorKind::Beehive,
                                 static_cast<float>(number(decorator["probability"], "probability", 0, 1))});
    } else {
      throw std::invalid_argument("unsupported tree decorator");
    }
  }
  tree.base_height = integer(trunk, "base_height", 0, 32);
  tree.height_rand_a = integer(trunk, "height_rand_a", 0, 24);
  tree.height_rand_b = integer(trunk, "height_rand_b", 0, 24);
  tree.foliage_height = integer(foliage, "height", 0, 16);
  tree.radius = integer(foliage, "radius", 0, 16);
  tree.offset = integer(foliage, "offset", 0, 16);
  tree.limit = size.contains("limit") ? integer(size, "limit", 0, 81) : 1;
  tree.lower = size.contains("lower_size") ? integer(size, "lower_size", 0, 16) : 0;
  tree.upper = size.contains("upper_size") ? integer(size, "upper_size", 0, 16) : 1;
  tree.leaves = terrain_block(feature["foliage_provider"]);
  if (size.contains("min_clipped_height"))
    tree.min_clipped_height = integer(size, "min_clipped_height", 0, 80);

  const auto& below = feature["below_trunk_provider"];
  const auto provider = below.is_string() ? loader.resource("block_state_provider", identifier(below)) : below;
  if (!provider.contains("type")) {
    tree.soil_fallback = terrain_block(provider);
  } else {
    const auto* rules = provider["rules"].as_array();
    if (identifier(provider["type"]) != "minecraft:rule_based" || !rules || rules->size() > 8192)
      throw std::invalid_argument("unsupported below-trunk provider");
    for (const auto& rule : *rules) {
      const auto& condition = rule["if_true"];
      const bool negate = identifier(condition["type"]) == "minecraft:not";
      const auto& match = negate ? condition["predicate"] : condition;
      if (identifier(match["type"]) != "minecraft:matching_block_tag" || match.contains("offset"))
        throw std::invalid_argument("unsupported below-trunk predicate");
      tree.soil_rules.push_back({loader.block_tag(identifier(match["tag"])), negate, terrain_block(rule["then"])});
    }
    if (provider.contains("fallback")) tree.soil_fallback = terrain_block(provider["fallback"]);
  }
  return tree;
}
} // namespace

OverworldGenerator::OverworldGenerator(std::int64_t seed, const fs::path& data)
    : seed_(seed), noise_min_y_(kNoiseMinY), noise_height_(kNoiseHeight), sea_level_(63) {
  density_ = DensityLoader(seed, {}, {}).standalone();
  load_trees(data, {});
}

void OverworldGenerator::load_trees(const fs::path& data, const fs::path& base) {
  const WorldgenResources loader(data, base);
  TreePlan plan;
  Json placed;
  if (loader.contains("minecraft/worldgen/biome/plains.json")) {
    const auto biome = loader.resource("biome", "minecraft:plains");
    const auto& steps = array_field(biome, "features");
    // For a single possible biome, step-local order is the biome's own order.
    for (std::size_t step = 0; step < steps.size(); ++step) {
      const auto* features = steps[step].as_array();
      if (!features) throw std::invalid_argument("expected biome feature list");
      for (std::size_t i = 0; i < features->size(); ++i) {
        const auto name = identifier((*features)[i]);
        if (name != "minecraft:trees_plains") continue;
        plan.step = static_cast<int>(step);
        plan.index = static_cast<int>(i);
        placed = loader.resource("placed_feature", name);
      }
    }
    if (placed.is_null()) return;
  } else {
    // Older tree-only packs supply a sapling feature without a biome.
    if (!loader.contains("minecraft/worldgen/placed_feature/oak.json")) return;
    plan.step = 9;
    plan.placement = {{TreePlacement::InSquare}, {TreePlacement::Surface}};
    placed = loader.resource("placed_feature", "minecraft:oak");
  }
  for (const auto& modifier : array_field(placed, "placement", 1024))
    plan.placement.push_back(tree_modifier(modifier));
  plan.replaceable = loader.block_tag("minecraft:replaceable_by_trees");
  plan.logs = loader.block_tag("minecraft:logs");
  const auto resolve = [&](const char* category, const Json& ref) {
    return ref.is_string() ? loader.resource(category, identifier(ref)) : ref;
  };
  const auto nested = [&](const Json& ref) {
    const auto child = resolve("placed_feature", ref);
    auto tree = decode_tree(loader, resolve("feature", child["feature"]));
    for (const auto& modifier : array_field(child, "placement", 1024)) {
      if (tree_modifier(modifier).kind != TreePlacement::Sapling)
        throw std::invalid_argument("unsupported nested tree placement");
      tree.check_sapling = true;
    }
    return tree;
  };
  const auto feature = resolve("feature", placed["feature"]);
  if (identifier(feature["type"]) == "minecraft:random_selector") {
    for (const auto& entry : array_field(feature, "features"))
      plan.choices.emplace_back(static_cast<float>(number(entry["chance"], "chance", 0, 1)), nested(entry["feature"]));
    plan.fallback = nested(feature["default"]);
  } else plan.fallback = decode_tree(loader, feature);
  trees_ = std::make_shared<const TreePlan>(std::move(plan));
}

std::vector<float> OverworldGenerator::sample_density(int x, int z, int width) const {
  const auto volume = DensityVolume::make({width, noise_height_, width}, {x, noise_min_y_, z}, {1, 1, 1});
  if (!volume) throw std::invalid_argument("invalid worldgen density volume");
  SamplerContext context;
  std::vector<float> values(volume->size());
  if (!density_->sample_volume(context, values, *volume))
    throw std::runtime_error("worldgen density sampling failed");
  return values;
}

std::vector<OverworldGenerator::ColumnTop> OverworldGenerator::sample_tops(
    int x, int z, int width, HeightmapType kind) const {
  const auto values = sample_density(x, z, width);
  std::vector<ColumnTop> tops(width * width, {noise_min_y_ - 1, kAirState});
  for (std::size_t column = 0; column < tops.size(); ++column) {
    const int column_x = x + static_cast<int>(column % static_cast<std::size_t>(width));
    const int column_z = z + static_cast<int>(column / static_cast<std::size_t>(width));
    for (int y = noise_height_ - 1; y >= 0; --y) {
      const auto state = terrain_state(column_x, noise_min_y_ + y, column_z,
                                       values[column * noise_height_ + y]);
      if (heightmap_is_opaque(kind, heightmap_state(state))) {
        tops[column] = {noise_min_y_ + y, state};
        break;
      }
    }
  }
  return tops;
}

Json OverworldGenerator::load_density_resource(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("cannot open worldgen resource: " + path.string());
  const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
  return core::json::parse(text);
}

OverworldGenerator OverworldGenerator::from_resource(std::int64_t seed, const fs::path& path,
                                                     const fs::path& base_data) {
  fs::path data;
  for (auto dir = fs::absolute(path).parent_path(); dir != dir.root_path(); dir = dir.parent_path()) {
    if (dir.filename() == "worldgen") {
      data = dir.parent_path().parent_path();
      break;
    }
  }
  return OverworldGenerator(seed, load_density_resource(path), kNoiseMinY, kNoiseHeight, data, base_data);
}

OverworldGenerator::OverworldGenerator(std::int64_t seed, const Json& json, std::int32_t min_y,
                                       std::int32_t height, const fs::path& data, const fs::path& base)
    : seed_(seed), noise_min_y_(min_y), noise_height_(height) {
  const bool settings = json.contains("noise_router") || json["noise"].is_object();
  if (settings) {
    noise_min_y_ = integer(json["noise"], "min_y", -2032, 2031);
    noise_height_ = integer(json["noise"], "height", 0, 4064);
    if (json.contains("default_block")) default_block_ = terrain_block(json["default_block"]);
    if (json.contains("default_fluid") || json.contains("sea_level")) {
      sea_level_ = integer(json, "sea_level", INT32_MIN, INT32_MAX);
      default_fluid_ = terrain_block(json["default_fluid"]);
    }
    if (!json["aquifers"].is_null())
      throw std::invalid_argument("noise-based aquifers are unsupported");
  }
  if (noise_min_y_ < kNoiseMinY || noise_height_ <= 0 || noise_min_y_ % 16 || noise_height_ % 16 ||
      static_cast<std::int64_t>(noise_min_y_) + noise_height_ > kNoiseMaxY + 1)
    throw std::invalid_argument("invalid noise range for chunk sections");
  density_ = DensityLoader(seed, data, base,
      settings && json["legacy_random_source"].as_bool().value_or(false))
      .compile(settings ? json["noise_router"]["final_density"] : json);
  load_trees(data, base);
}
} // namespace facile::world
