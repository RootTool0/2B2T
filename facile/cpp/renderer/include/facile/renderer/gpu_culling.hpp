#pragma once

#include <bit>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <array>
#include <optional>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "facile/core/gfx_occlusion.hpp"
#include "facile/renderer/arena.hpp"

namespace facile::renderer::gpu_culling {

inline constexpr std::uint32_t kRuns = 4;
inline constexpr std::uint64_t kRunWords = 1 + 2 * kRuns + 2;
inline constexpr std::uint32_t kUnbounded = 1u << 31;
inline constexpr std::int32_t kCodeOffset = 8;
inline constexpr std::uint32_t kWorkgroup = 64;
inline constexpr std::uint32_t kRow = 65535;
inline constexpr std::uint32_t kUpdateBytes = 96;
inline constexpr std::uint32_t kCullWords = 5 * 4;
// Rust cull.rs stores each phase-2 indirect draw as five u32 words.
inline constexpr std::uint32_t kPhase2DrawWords = 5;
inline constexpr std::uint32_t kPhase2DrawBytes = kPhase2DrawWords * sizeof(std::uint32_t);
inline constexpr std::uint32_t kOcclusionTestBytes = 48;
inline constexpr std::size_t kDirtyLimit = (1u << 20) / kUpdateBytes;
inline constexpr double kScale = 256.0;
inline constexpr double kUnit = std::numeric_limits<float>::epsilon() / 2.0;
inline constexpr double kHeadroom = 1073741824.0;
inline constexpr float kSectionBoundsPad = 0.5f;
inline constexpr std::uint32_t kRetestPeriod = 8;
inline constexpr std::size_t kTiledMinSections = 1600;
[[nodiscard]] constexpr std::optional<std::uint64_t> next_power_of_two(
    std::uint64_t value) {
  if (value == 0) return 0;
  std::uint64_t power = 1;
  while (power < value) {
    if (power > UINT64_MAX / 2) return std::nullopt;
    power *= 2;
  }
  return power;
}
struct OcclusionBufferSizes {
  std::uint64_t phase2_capacity = 0;
  std::uint64_t tests_capacity = 0;
  std::uint64_t results_bytes = 0;
};
[[nodiscard]] constexpr std::optional<OcclusionBufferSizes> occlusion_buffer_sizes(
    std::uint64_t draws, std::uint64_t tests) {
  const auto phase2 = next_power_of_two(draws);
  const auto test_capacity = next_power_of_two(tests);
  if (!phase2 || !test_capacity ||
      *test_capacity > UINT64_MAX / sizeof(std::uint32_t)) return std::nullopt;
  return OcclusionBufferSizes{*phase2, *test_capacity,
                              *test_capacity * sizeof(std::uint32_t)};
}
[[nodiscard]] constexpr std::optional<std::uint64_t> grown_capacity(
    std::uint64_t current, std::uint64_t requested, std::uint64_t max_buffer,
    std::uint64_t max_storage, bool storage) {
  if (requested <= current) return current;
  const auto limit = storage ? std::min(max_buffer, max_storage) : max_buffer;
  if (requested > limit) return std::nullopt;
  std::uint64_t power = 1;
  while (power < requested && power <= UINT64_MAX / 2) power *= 2;
  if (power < requested) power = UINT64_MAX;
  return std::min(power, limit & ~std::uint64_t{3});
}
inline constexpr std::uint32_t kRecordBytes = 80;
inline constexpr std::uint32_t kFading = 1;
inline constexpr std::uint32_t kReach = 1;
inline constexpr std::uint32_t kSky = 2;
inline constexpr std::uint32_t kEye = 4;
inline constexpr std::uint32_t kOcclude = 8;
inline constexpr std::uint32_t kProbe = 16;
inline constexpr std::uint32_t kProbePeriod = 64;
inline constexpr float kMinimumHiddenShare = 0.1f;
inline constexpr float kBigBoxShare = 0.25f;
inline constexpr std::uint64_t kStatsWords = 12;
inline constexpr std::size_t kQuadStat = 2;
inline constexpr std::size_t kHiddenQuadStat = 3;
inline constexpr std::uint64_t kBoxStat = 4;
inline constexpr std::size_t kHiddenStat = 9;
inline constexpr std::size_t kReadbacks = 3;
inline constexpr std::uint32_t kAdrenoVendor = 0x5143;
enum class CullingBackend { Vulkan, Gl, Metal, Dx12, Other };
enum class CullingDepthTest { Early, InShader };
enum class GpuCullingOffer { Offered, Software, Unsupported, Dx12 };
struct CullingCapabilities {
  CullingBackend backend = CullingBackend::Other;
  std::uint32_t vendor = 0;
  bool early_depth_test = false;
  bool indirect_first_instance = false;
  bool vertex_storage = false;
  bool fragment_writable_storage = false;
};
[[nodiscard]] constexpr bool loses_base_vertex(CullingBackend backend,
                                               bool flat_page_groups) {
  return backend == CullingBackend::Dx12 && flat_page_groups;
}
struct GpuCullingAdapter {
  CullingBackend backend = CullingBackend::Other;
  std::uint32_t vendor{}, device{};
  std::string_view name, driver_info;
  bool multi_draw{}, multi_draw_indirect_count{}, compute_shaders{};
  std::uint32_t max_storage_buffers_per_shader_stage{};
  bool vertex_storage{};
  std::uint64_t max_storage_buffer_binding_size{};
};

using MesaVersion = std::array<std::uint32_t, 3>;
[[nodiscard]] constexpr std::optional<MesaVersion> parse_mesa_version(std::string_view info) {
  if (!info.starts_with("Mesa ")) return std::nullopt;
  info.remove_prefix(5);
  constexpr std::string_view spaces = " \t\n\r\f\v";
  const auto first = info.find_first_not_of(spaces);
  if (first == info.npos) return std::nullopt;
  info.remove_prefix(first);
  auto version = info.substr(0, info.find_first_of(spaces));
  if (const auto dash = version.find('-'); dash != version.npos) {
    const auto suffix = version.substr(dash + 1);
    if (suffix.starts_with("devel") || suffix.starts_with("rc")) return std::nullopt;
    version = version.substr(0, dash);
  }
  MesaVersion result{};
  for (std::size_t i = 0; i < result.size(); ++i) {
    const auto dot = version.find('.');
    if ((dot == version.npos) != (i == 2)) return std::nullopt;
    auto part = version.substr(0, dot);
    if (part.starts_with('+')) part.remove_prefix(1);
    if (part.empty()) return std::nullopt;
    for (char c : part) {
      if (c < '0' || c > '9') return std::nullopt;
      const auto digit = static_cast<std::uint32_t>(c - '0');
      if (result[i] > (UINT32_MAX - digit) / 10) return std::nullopt;
      result[i] = result[i] * 10 + digit;
    }
    if (dot != version.npos) version.remove_prefix(dot + 1);
  }
  return result;
}

// gfx/flat.rs: affected drivers use another section's first_instance origin.
[[nodiscard]] constexpr bool is_broken_intel_vulkan(const GpuCullingAdapter& adapter) {
  if (adapter.backend != CullingBackend::Vulkan || adapter.vendor != 0x8086) return false;
  const auto id = adapter.device;
  const auto named = [&](std::string_view tag) { return adapter.name.find(tag) != std::string_view::npos; };
  if ((id >= 0xa700 && id <= 0xa7ff) || named("RPL") || named("Raptor Lake")) {
    const auto version = parse_mesa_version(adapter.driver_info);
    return !version || *version < MesaVersion{26, 0, 8};
  }
  return (id >= 0x8a50 && id <= 0x8a71) || (id >= 0x9a40 && id <= 0x9a7f) ||
         (id >= 0x4c80 && id <= 0x4c9a) || (id >= 0x4600 && id <= 0x46ff) ||
         named("ICL") || named("Ice Lake") || named("TGL") || named("Tiger Lake") ||
         named("RKL") || named("Rocket Lake") || named("ADL") || named("Alder Lake");
}

[[nodiscard]] constexpr bool is_adreno_dx12(const GpuCullingAdapter& adapter) {
  return adapter.backend == CullingBackend::Dx12 &&
         (adapter.vendor == 0x4d4f4351 || adapter.vendor == kAdrenoVendor);
}

// gfx/flat.rs::wanted and gfx.rs's Flat::new threshold. The zero-threshold
// cases already cover every backend selected by flat::for_vanilla.
[[nodiscard]] constexpr std::optional<std::size_t> flat_min_sections(
    const GpuCullingAdapter& adapter, std::string_view horizon_flat_draws = {}) {
  if (horizon_flat_draws == "0" || !adapter.vertex_storage || !adapter.compute_shaders ||
      adapter.max_storage_buffers_per_shader_stage < 3 ||
      adapter.max_storage_buffer_binding_size < kArenaPageBytes) {
    return std::nullopt;
  }
  if (horizon_flat_draws == "1" || adapter.backend == CullingBackend::Metal ||
      is_broken_intel_vulkan(adapter) || is_adreno_dx12(adapter)) {
    return 0;
  }
  return std::numeric_limits<std::size_t>::max();  // Shader pack terrain and shadows only.
}

[[nodiscard]] constexpr bool gpu_culling_supported(
    const GpuCullingAdapter& adapter, std::string_view horizon_flat_draws = {}) {
  const auto flat = flat_min_sections(adapter, horizon_flat_draws);
  return adapter.multi_draw && adapter.backend != CullingBackend::Gl &&
         (!flat || *flat == std::numeric_limits<std::size_t>::max()) &&
         adapter.multi_draw_indirect_count && adapter.compute_shaders &&
         adapter.max_storage_buffers_per_shader_stage >= 8 &&
         !is_broken_intel_vulkan(adapter) && !loses_base_vertex(adapter.backend, flat.has_value());
}

[[nodiscard]] constexpr GpuCullingOffer gpu_culling_offer(
    bool supported, bool software_adapter, CullingBackend backend,
    bool flat_page_groups) {
  if (!supported) {
    return loses_base_vertex(backend, flat_page_groups) ? GpuCullingOffer::Dx12
                                                        : GpuCullingOffer::Unsupported;
  }
  return software_adapter ? GpuCullingOffer::Software : GpuCullingOffer::Offered;
}
[[nodiscard]] constexpr std::optional<CullingDepthTest> supported_depth_test(
    const CullingCapabilities& capabilities) {
  std::optional<CullingDepthTest> depth_test;
  switch (capabilities.backend) {
    case CullingBackend::Vulkan:
      depth_test = capabilities.vendor == kAdrenoVendor ? CullingDepthTest::InShader
                                                         : CullingDepthTest::Early;
      if (capabilities.vendor != kAdrenoVendor && !capabilities.early_depth_test) {
        return std::nullopt;
      }
      break;
    case CullingBackend::Gl:
      if (!capabilities.early_depth_test) return std::nullopt;
      depth_test = CullingDepthTest::Early;
      break;
    case CullingBackend::Metal:
    case CullingBackend::Dx12:
      depth_test = CullingDepthTest::InShader;
      break;
    case CullingBackend::Other:
      return std::nullopt;
  }
  if (!capabilities.indirect_first_instance || !capabilities.vertex_storage ||
      !capabilities.fragment_writable_storage) {
    return std::nullopt;
  }
  return depth_test;
}
[[nodiscard]] constexpr float hidden_quad_share(std::uint32_t hidden_quads,
                                                std::uint32_t quads) {
  return static_cast<float>(hidden_quads) /
         static_cast<float>(std::max(quads, std::uint32_t{1}));
}
struct ReadbackStats {
  std::uint64_t frame = 0;
  std::array<std::size_t, 3> cpu{};
  std::array<std::size_t, 2> hidden{};
  bool occluded = false;
};
[[nodiscard]] constexpr std::array<std::size_t, 2> hidden_counts(
    std::uint32_t hidden_quads, std::uint32_t hidden_boxes) {
  return {hidden_quads, hidden_boxes};
}
[[nodiscard]] constexpr ReadbackStats merge_readback_stats(
    std::uint64_t frame, const ReadbackStats& cpu, std::uint32_t kept,
    std::uint32_t draws) {
  return {frame, {cpu.cpu[0] + kept, cpu.cpu[1] + draws, cpu.cpu[2]}, cpu.hidden,
          cpu.occluded};
}

// The newest occlusion share a readback carries, for the gate: gpu_culling.rs
// `collect`'s share update over the mapped words.
struct OcclusionShare {
  std::uint64_t frame = 0;
  float share = 1.0F;
};

inline void apply_readback_share(std::span<const std::uint32_t> words, std::uint64_t frame,
                                 bool occluded, OcclusionShare& share,
                                 std::optional<std::array<std::size_t, 2>>& hidden) {
  if (!occluded || frame <= share.frame) return;
  const std::uint32_t quads = std::max(words[kQuadStat], std::uint32_t{1});
  share.frame = frame;
  share.share = static_cast<float>(words[kHiddenQuadStat]) / static_cast<float>(quads);
  hidden = std::array<std::size_t, 2>{words[kHiddenStat], words[kBoxStat + 1]};
}

// The newest frame's counts, the pass's kept sections and draws added to the
// CPU's part: gpu_culling.rs `collect`'s newest merge.
inline void merge_newest_frame(std::uint64_t frame, std::span<const std::uint32_t> words,
                               std::array<std::size_t, 3> cpu,
                               std::optional<std::pair<std::uint64_t, std::array<std::size_t, 3>>>& newest) {
  const std::size_t kept = words[0];
  const std::size_t draws = words[1];
  if (!newest.has_value() || frame > newest->first) {
    newest = std::make_pair(frame, std::array<std::size_t, 3>{cpu[0] + kept, cpu[1] + draws, cpu[2]});
  }
}

[[nodiscard]] inline std::optional<std::pair<std::array<std::size_t, 2>, float>> occlusion_hidden(
    const OcclusionShare& share, const std::optional<std::array<std::size_t, 2>>& hidden) {
  if (!hidden.has_value()) return std::nullopt;
  return std::make_pair(*hidden, share.share);
}

// The statistics layout `prepare` sizes its buffers with: gpu_culling.rs
// prepare_buffers' word arithmetic.
struct OcclusionCountLayout {
  std::uint64_t blocks = 0;
  std::uint64_t phase1_end = 0;
  std::uint64_t tests_at = 0;
  std::uint64_t count_words = 0;
};

[[nodiscard]] inline OcclusionCountLayout occlusion_count_layout(std::uint32_t ids,
                                                                std::uint32_t pass_pages,
                                                                bool has_test) {
  OcclusionCountLayout out;
  out.blocks = (ids + kWorkgroup - 1) / kWorkgroup;
  out.phase1_end = kStatsWords + static_cast<std::uint64_t>(pass_pages) * (2 + out.blocks);
  out.tests_at = out.phase1_end + static_cast<std::uint64_t>(pass_pages) * out.blocks;
  out.count_words = has_test ? out.tests_at + ids : out.phase1_end;
  return out;
}

enum class ReadbackState : std::uint8_t { Free = 0, Pending = 1, Mapped = 2, Failed = 3 };
enum class Prepared : std::uint8_t { Gpu, Cpu, OutOfMemory };
struct ReadbackFrame {
  std::uint64_t capacity = 0;
  ReadbackState state = ReadbackState::Free;
  std::uint32_t stamp = 0;
  std::vector<std::uint32_t> slots;
  std::vector<std::uint32_t> indices;
  std::uint64_t total = 0;
  std::uint64_t frame = 0;
  std::array<std::size_t, 3> cpu{};
  bool occluded = false;
};
[[nodiscard]] constexpr std::uint32_t workgroups_for(std::uint32_t count) {
  return count == 0 ? 0 : 1 + (count - 1) / kWorkgroup;
}
[[nodiscard]] constexpr std::uint32_t dirty_limit(std::uint32_t update_bytes) {
  return update_bytes == 0 ? 0 : (1u << 20) / update_bytes;
}
[[nodiscard]] constexpr bool dirty_overflow(std::size_t dirty_count,
                                            std::size_t limit) {
  return dirty_count >= limit;
}
[[nodiscard]] constexpr bool fade_due(std::uint64_t end_ms, std::uint64_t now_ms) {
  return end_ms <= now_ms;
}
[[nodiscard]] constexpr bool fade_pending(std::uint64_t end_ms, std::uint64_t now_ms) {
  return end_ms > now_ms;
}
struct OcclusionGate {
  bool occludes = false;
  bool probe = false;
};
struct OcclusionTest {
  std::array<std::uint32_t, 4> data{};
  std::array<float, 4> low{};
  std::array<float, 4> high{};
};
static_assert(sizeof(OcclusionTest) == kOcclusionTestBytes);
struct OcclusionParams {
  std::uint32_t stamp{};
  float big = kBigBoxShare;
  std::array<std::uint32_t, 2> pad{};
};
static_assert(sizeof(OcclusionParams) == 16);
[[nodiscard]] constexpr OcclusionGate occlusion_gate(float hidden_share,
                                                     std::uint32_t stamp) {
  const bool probe = hidden_share < kMinimumHiddenShare;
  return {!probe || stamp % kProbePeriod == 0, probe};
}
[[nodiscard]] constexpr bool should_retest(std::uint32_t slot, std::uint32_t stamp,
                                           bool probe) {
  return probe || (slot + stamp) % kRetestPeriod == 0;
}
[[nodiscard]] constexpr std::array<std::uint32_t, 2> dispatch_grid(std::uint32_t count) {
  const auto groups = workgroups_for(count);
  return {groups < kRow ? groups : kRow, groups == 0 ? 0 : 1 + (groups - 1) / kRow};
}
[[nodiscard]] inline std::uint32_t threshold_key(float threshold, bool positive);

struct Record {
  std::array<std::int32_t, 4> key{0, 0, 0, -1};
  std::array<std::uint32_t, 4> a{};
  std::array<std::uint32_t, 6> ends{};
  std::array<std::uint32_t, 6> keys{};
};
static_assert(sizeof(Record) == kRecordBytes);

struct Update {
  std::array<std::uint32_t, 4> id{};
  Record record{};
};
static_assert(sizeof(Update) == kUpdateBytes);

struct Params {
  std::uint32_t ids{}, updates{}, pages{}, regions{}, signs{};
  std::int32_t near_distance{}, cam_x{}, cam_z{};
  std::array<std::int32_t, 4> first{};
  std::array<std::uint32_t, 4> cells{};
  std::array<std::array<std::int32_t, 4>, 2> w{};
  std::array<std::int32_t, 4> reach{};
  std::int32_t reach_height{}, reach_sections{};
  std::uint32_t flags{}, eyes{};
  std::array<std::uint32_t, 4> occl{};
  std::array<std::array<float, 4>, 4> view_proj{};
};
static_assert(sizeof(Params) == 208);

struct FrustumTables {
  std::uint32_t signs = 0;
  std::array<std::int32_t, 6> w{};
  // Plane-origin products, followed by the three 32-entry bound-code tables
  // for each of six planes, in the order consumed by the compute shader.
  std::vector<std::uint32_t> terms;
};

struct AxisOriginTables {
  std::int32_t camera_x = 0;
  std::int32_t camera_z = 0;
  std::array<std::int32_t, 4> first{};
  std::array<std::uint32_t, 4> cells{};
  std::array<std::vector<float>, 3> origins;
  std::array<double, 3> reach{};
};

[[nodiscard]] constexpr std::uint32_t order_key(float value);

struct EyeKeyTable {
  std::uint32_t offset = 0;
  bool enabled = false;
};

// Appends the CPU-facing eye/origin keys in the axis order used by
// gpu_culling.rs `tables`; a NaN subtraction makes the GPU table unusable.
[[nodiscard]] inline std::optional<EyeKeyTable> append_eye_keys(
    std::vector<std::uint32_t>& words,
    const std::array<std::span<const float>, 3>& origins,
    std::optional<std::array<float, 3>> eye) {
  if (!eye) return EyeKeyTable{};
  if (words.size() > UINT32_MAX) return std::nullopt;
  std::vector<std::uint32_t> keys;
  for (std::size_t axis = 0; axis < origins.size(); ++axis) {
    for (float origin : origins[axis]) {
      const float difference = (*eye)[axis] - origin;
      if (std::isnan(difference)) return std::nullopt;
      keys.push_back(order_key(difference));
    }
  }
  if (keys.size() > UINT32_MAX - words.size()) return std::nullopt;
  const auto offset = static_cast<std::uint32_t>(words.size());
  words.insert(words.end(), keys.begin(), keys.end());
  return EyeKeyTable{offset, true};
}

// Axis origins and their conservative section-box reach from gpu_culling.rs
// `tables`, before the plane and eye words are appended.
[[nodiscard]] inline std::optional<AxisOriginTables> prepare_axis_origins(
    std::array<double, 3> camera, std::int32_t min_y, std::int32_t radius,
    std::int32_t sections) {
  if (!std::all_of(camera.begin(), camera.end(),
                   [](double value) { return std::isfinite(value); })) {
    return std::nullopt;
  }
  const auto camera_column = [](double value) {
    const double block = std::clamp(std::floor(value), static_cast<double>(INT32_MIN),
                                    static_cast<double>(INT32_MAX));
    return static_cast<std::int32_t>(block) >> 4;
  };
  AxisOriginTables out;
  out.camera_x = camera_column(camera[0]);
  out.camera_z = camera_column(camera[2]);
  const std::int64_t r = std::max(radius, 0);
  const std::int64_t side = 2 * r + 1;
  const std::int64_t height = std::max(sections, 0);
  const std::int64_t x0 = static_cast<std::int64_t>(out.camera_x) - r;
  const std::int64_t z0 = static_cast<std::int64_t>(out.camera_z) - r;
  if (side > UINT32_MAX || height > UINT32_MAX ||
      x0 < INT32_MIN || x0 + side - 1 > INT32_MAX ||
      z0 < INT32_MIN || z0 + side - 1 > INT32_MAX ||
      static_cast<std::int64_t>(min_y) + std::max<std::int64_t>(height - 1, 0) * 16 > INT32_MAX) {
    return std::nullopt;
  }
  out.first = {static_cast<std::int32_t>(x0), 0, static_cast<std::int32_t>(z0), 0};
  out.cells = {static_cast<std::uint32_t>(side), static_cast<std::uint32_t>(height),
               static_cast<std::uint32_t>(side), 0};
  out.origins[0].reserve(static_cast<std::size_t>(side));
  out.origins[1].reserve(static_cast<std::size_t>(height));
  out.origins[2].reserve(static_cast<std::size_t>(side));
  for (std::int64_t x = x0; x < x0 + side; ++x) {
    out.origins[0].push_back(static_cast<float>(static_cast<double>(x * 16) - camera[0]));
  }
  for (std::int64_t y = 0; y < height; ++y) {
    out.origins[1].push_back(static_cast<float>(
        static_cast<double>(static_cast<std::int64_t>(min_y) + y * 16) - camera[1]));
  }
  for (std::int64_t z = z0; z < z0 + side; ++z) {
    out.origins[2].push_back(static_cast<float>(static_cast<double>(z * 16) - camera[2]));
  }
  for (std::size_t axis = 0; axis < out.origins.size(); ++axis) {
    double largest = 0.0;
    for (float origin : out.origins[axis]) {
      largest = std::max(largest, std::abs(static_cast<double>(origin)));
    }
    out.reach[axis] = largest + 24.0;
  }
  return out;
}

// CPU arithmetic for the frustum portion of gpu_culling.rs `tables`. Origins
// are already camera-relative f32 values, grouped x/y/z as in its word table.
[[nodiscard]] inline std::optional<FrustumTables> prepare_frustum_tables(
    const std::array<std::span<const float>, 3>& origins,
    const std::array<std::array<double, 4>, 6>& input_planes,
    const std::array<double, 3>& reach) {
  if (!std::all_of(reach.begin(), reach.end(),
                   [](double value) { return std::isfinite(value); })) {
    return std::nullopt;
  }
  std::array<std::array<double, 4>, 6> planes = input_planes;
  for (auto& plane : planes) {
    if (!std::all_of(plane.begin(), plane.end(),
                     [](double value) { return std::isfinite(value); })) {
      plane.fill(0.0);
    }
  }
  FrustumTables out;
  std::array<double, 6> largest{};
  for (std::size_t j = 0; j < planes.size(); ++j) {
    for (std::size_t axis = 0; axis < origins.size(); ++axis) {
      double most = 0.0;
      for (float origin : origins[axis]) {
        const double term = std::ceil(kScale * (planes[j][axis] * static_cast<double>(origin)));
        if (!std::isfinite(term) || std::abs(term) > kHeadroom) return std::nullopt;
        most = std::max(most, std::abs(term));
        out.terms.push_back(static_cast<std::uint32_t>(static_cast<std::int32_t>(term)));
      }
      largest[j] += most;
    }
  }
  for (std::size_t j = 0; j < planes.size(); ++j) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
      if (planes[j][axis] >= 0.0) out.signs |= 1u << (3 * j + axis);
      double most = 0.0;
      for (std::int32_t code = 0; code < 32; ++code) {
        const double term = std::ceil(kScale * planes[j][axis] * (code - kCodeOffset));
        if (!std::isfinite(term) || std::abs(term) > kHeadroom) return std::nullopt;
        most = std::max(most, std::abs(term));
        out.terms.push_back(static_cast<std::uint32_t>(static_cast<std::int32_t>(term)));
      }
      largest[j] += most;
    }
  }
  for (std::size_t j = 0; j < planes.size(); ++j) {
    double rounding = 0.0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      rounding += std::abs(planes[j][axis]) * reach[axis];
    }
    const double margin = std::ceil(kScale * (6.0 * kUnit * rounding +
                                               2.0 * kUnit * std::abs(planes[j][3]))) + 1.0;
    const double w = std::ceil(kScale * planes[j][3]) + margin;
    if (!std::isfinite(w) || largest[j] + std::abs(w) > kHeadroom) return std::nullopt;
    out.w[j] = static_cast<std::int32_t>(w);
  }
  return out;
}

struct PreparedTables {
  Params params{};
  std::vector<std::uint32_t> words;
};

// Complete CPU table and initial Params assembly from gpu_culling.rs `tables`.
[[nodiscard]] inline std::optional<PreparedTables> prepare_tables(
    std::array<double, 3> camera, std::int32_t min_y, std::int32_t radius,
    std::int32_t sections, const std::array<std::array<double, 4>, 6>& planes,
    std::optional<std::array<float, 3>> eye) {
  auto axes = prepare_axis_origins(camera, min_y, radius, sections);
  if (!axes) return std::nullopt;
  const std::array<std::span<const float>, 3> origins{
      axes->origins[0], axes->origins[1], axes->origins[2]};
  auto frustum = prepare_frustum_tables(origins, planes, axes->reach);
  if (!frustum) return std::nullopt;

  PreparedTables out;
  for (const auto& axis : axes->origins) {
    for (float origin : axis) out.words.push_back(std::bit_cast<std::uint32_t>(origin));
  }
  out.words.insert(out.words.end(), frustum->terms.begin(), frustum->terms.end());
  const auto eyes = append_eye_keys(out.words, origins, eye);
  if (!eyes) return std::nullopt;

  out.params.signs = frustum->signs;
  out.params.near_distance = std::max(radius, 0);
  out.params.cam_x = axes->camera_x;
  out.params.cam_z = axes->camera_z;
  out.params.first = axes->first;
  out.params.cells = axes->cells;
  out.params.w = {{{frustum->w[0], frustum->w[1], frustum->w[2], frustum->w[3]},
                   {frustum->w[4], frustum->w[5], 0, 0}}};
  if (eyes->enabled) {
    out.params.flags = kEye;
    out.params.eyes = eyes->offset;
  }
  return out;
}

inline void set_frustum_dispatch(
    Params& params, std::uint32_t signs, std::int32_t near_distance,
    std::int32_t cam_x, std::int32_t cam_z,
    std::array<std::int32_t, 4> first, std::array<std::uint32_t, 4> cells,
    std::array<std::array<std::int32_t, 4>, 2> w) {
  params.signs = signs;
  params.near_distance = near_distance;
  params.cam_x = cam_x;
  params.cam_z = cam_z;
  params.first = first;
  params.cells = cells;
  params.w = w;
}
inline void set_dispatch_counts(Params& params, std::uint32_t ids,
                                std::uint32_t updates, std::uint32_t pages,
                                std::uint32_t regions) {
  params.ids = ids;
  params.updates = updates;
  params.pages = pages;
  params.regions = regions;
}
inline void set_occlusion_dispatch(Params& params, std::uint32_t stamp,
                                   std::uint32_t tests_at, bool probe) {
  params.occl = {stamp, tests_at, 0, 0};
  params.flags |= kOcclude | (probe ? kProbe : 0u);
}
inline void set_reach_dispatch(Params& params, std::array<std::int32_t, 4> reach,
                               std::int32_t height, std::int32_t sections,
                               bool sky_reached) {
  params.reach = reach;
  params.reach_height = height;
  params.reach_sections = sections;
  params.flags |= kReach | (sky_reached ? kSky : 0u);
}
inline void set_view_dispatch(
    Params& params, const std::array<std::array<float, 4>, 4>& view_proj,
    std::optional<std::uint32_t> eyes) {
  params.view_proj = view_proj;
  params.flags &= ~kEye;
  if (eyes) {
    params.eyes = *eyes;
    params.flags |= kEye;
  } else {
    params.eyes = 0;
  }
}

// The frame's parameters as prepare_buffers fills them over the frustum's:
// gpu_culling.rs prepare_buffers' Params assembly.
inline void set_frame_params(Params& params, std::uint32_t ids, std::uint32_t updates,
                            std::uint32_t pages, std::uint32_t regions, std::uint32_t stamp,
                            std::uint32_t tests_at,
                            const std::array<std::array<float, 4>, 4>& view_proj,
                            std::uint32_t occl_flags) {
  params.ids = ids;
  params.updates = updates;
  params.pages = pages;
  params.regions = regions;
  params.occl = {stamp, tests_at, 0, 0};
  params.view_proj = view_proj;
  params.flags |= occl_flags;
}

// The counts buffer's words cleared before the pass: the boxes to test with
// them when the frame occludes. gpu_culling.rs prepare_buffers.
[[nodiscard]] constexpr std::uint64_t occlusion_clear_words(bool occluding,
                                                            std::uint64_t tests_at,
                                                            std::uint64_t phase1_end) {
  return occluding ? tests_at : phase1_end;
}

[[nodiscard]] constexpr Record make_record(std::array<std::int32_t, 3> section,
                                           std::uint32_t page, std::uint64_t start,
                                           std::uint32_t quads, std::uint32_t boxed) {
  Record r{};
  r.key = {section[0], section[1], section[2], static_cast<std::int32_t>(page)};
  r.a = {static_cast<std::uint32_t>(start), quads, boxed, 0};
  r.ends = {0, 0, quads, quads, quads, quads};
  return r;
}
inline void set_fading(Record& r, bool on) {
  if (on) r.a[3] |= kFading;
  else r.a[3] &= ~kFading;
}
[[nodiscard]] constexpr bool is_fading(const Record& r) { return (r.a[3] & kFading) != 0; }
inline void set_facing_buckets(Record& r, const std::array<std::uint32_t, 7>& ends,
                               const std::array<float, 7>& thresholds) {
  const auto quads = r.a[1];
  constexpr std::array<std::size_t, 6> bucket_end_indices{0, 1, 2, 3, 4, 5};
  constexpr std::array<std::size_t, 6> threshold_indices{0, 1, 3, 4, 5, 6};
  for (std::size_t i = 0; i < 6; ++i) {
    const auto bucket = bucket_end_indices[i];
    r.ends[i] = std::min(ends[bucket], quads);
    r.keys[i] = threshold_key(thresholds[threshold_indices[i]], threshold_indices[i] < 4);
  }
}
[[nodiscard]] constexpr bool record_has_page(const Record& r) { return r.key[3] >= 0; }

// Maps every non-NaN float to an unsigned key with the same ordering as the
// float comparison. Both signs of zero share one key.
[[nodiscard]] constexpr std::uint32_t order_key(float value) {
  auto bits = std::bit_cast<std::uint32_t>(value);
  if ((bits & 0x7fffffffu) == 0) bits = 0;
  return bits < 0x80000000u ? bits | 0x80000000u : ~bits;
}

[[nodiscard]] inline std::uint32_t threshold_key(float threshold, bool positive) {
  if (!std::isnan(threshold)) return order_key(threshold);
  return positive ? UINT32_MAX : 0u;
}

// Packed five-bit low/high block bounds from gpu_culling::rounded_box.
[[nodiscard]] inline std::uint32_t rounded_box(
    std::optional<std::array<std::array<float, 3>, 2>> bounds) {
  const std::array<float, 3> zero{0, 0, 0}, cell{16, 16, 16};
  const auto& lo = bounds ? (*bounds)[0] : zero;
  const auto& hi = bounds ? (*bounds)[1] : cell;
  std::uint32_t packed = 0;
  for (unsigned axis = 0; axis < 3; ++axis) {
    if (!std::isfinite(lo[axis]) || !std::isfinite(hi[axis])) return kUnbounded;
    const double low = std::min(std::floor(static_cast<double>(lo[axis])), 16.0);
    const double high = std::max(std::ceil(static_cast<double>(hi[axis])), 0.0);
    if (low < -kCodeOffset || high > 31 - kCodeOffset) return kUnbounded;
    packed |= (static_cast<std::uint32_t>(static_cast<std::int32_t>(low) + kCodeOffset)
               << (5 * axis)) |
              (static_cast<std::uint32_t>(static_cast<std::int32_t>(high) + kCodeOffset)
               << (15 + 5 * axis));
  }
  return packed;
}
[[nodiscard]] inline std::array<std::array<float, 3>, 2> section_box(
    std::optional<std::array<std::array<float, 3>, 2>> bounds) {
  if (!bounds) return {{{-1.0f, -1.0f, -1.0f}, {17.0f, 17.0f, 17.0f}}};
  const auto pad = 1.0f - kSectionBoundsPad;
  return {{{(*bounds)[0][0] - pad, (*bounds)[0][1] - pad, (*bounds)[0][2] - pad},
            {(*bounds)[1][0] + pad, (*bounds)[1][1] + pad, (*bounds)[1][2] + pad}}};
}

[[nodiscard]] inline std::optional<std::uint32_t> record_page(const Record& r);
[[nodiscard]] inline bool section_key_greater(const facile::core::gfx_occlusion::SectionKey& a,
                                             const facile::core::gfx_occlusion::SectionKey& b);

// The section table as the CPU keeps it, by id: gpu_culling.rs `Records`.
struct SectionRecords {
  std::vector<Record> records;
  std::vector<std::uint64_t> free;
  std::size_t first_free = 0;
  std::vector<std::uint32_t> dirty;
  bool all_dirty = false;
  std::vector<std::uint32_t> page_sections;
  std::uint32_t fading = 0;

  [[nodiscard]] static constexpr Record free_record() { return Record{}; }

  [[nodiscard]] std::uint32_t insert(Record record) {
    std::uint32_t id;
    if (auto taken = take_free()) {
      id = *taken;
    } else {
      records.push_back(free_record());
      id = static_cast<std::uint32_t>(records.size() - 1);
    }
    records[id] = record;
    add_to(static_cast<std::uint32_t>(record.key[3]));
    fading += is_fading(record) ? 1u : 0u;
    mark(id);
    return id;
  }

  void remove(std::uint32_t id) { remove_all(std::span<const std::uint32_t>(&id, 1)); }

  void remove_all(std::span<const std::uint32_t> ids) {
    for (std::uint32_t id : ids) {
      if (id >= records.size()) continue;
      const auto page = record_page(records[id]);
      if (!page) continue;
      const std::size_t p = *page;
      if (p < page_sections.size()) page_sections[p] -= 1;
      fading -= is_fading(records[id]) ? 1u : 0u;
      records[id] = free_record();
      mark(id);
      const std::size_t word = id / 64;
      if (free.size() <= word) free.resize(word + 1, 0);
      free[word] |= std::uint64_t{1} << (id % 64);
      first_free = std::min(first_free, word);
    }
    while (!records.empty() && !record_has_page(records.back())) {
      records.pop_back();
      const std::size_t id = records.size();
      const std::size_t word = id / 64;
      if (word < free.size()) free[word] &= ~(std::uint64_t{1} << (id % 64));
    }
    free.resize((records.size() + 63) / 64);
    first_free = std::min(first_free, free.size());
  }

  [[nodiscard]] std::optional<std::uint32_t> take_free() {
    while (first_free < free.size()) {
      const std::uint64_t word = free[first_free];
      if (word != 0) {
        free[first_free] = word & (word - 1);
        return static_cast<std::uint32_t>(first_free * 64 +
                                          std::countr_zero(word));
      }
      ++first_free;
    }
    return std::nullopt;
  }

  void relocate(std::uint32_t id, std::uint32_t page, std::uint64_t start) {
    if (id >= records.size()) return;
    const auto from = record_page(records[id]);
    if (!from) return;
    Record& record = records[id];
    record.key[3] = static_cast<std::int32_t>(page);
    record.a[0] = static_cast<std::uint32_t>(start);
    if (*from < page_sections.size()) page_sections[*from] -= 1;
    add_to(page);
    mark(id);
  }

  void set_fading(std::uint32_t id, bool on) {
    if (id >= records.size()) return;
    if (!record_page(records[id])) return;
    if (is_fading(records[id]) == on) return;
    records[id].a[3] ^= kFading;
    if (on) ++fading; else --fading;
    mark(id);
  }

  void clear() {
    records.clear();
    free.clear();
    first_free = 0;
    dirty.clear();
    all_dirty = false;
    page_sections.clear();
    fading = 0;
  }

  [[nodiscard]] std::size_t live() const {
    std::uint32_t freed = 0;
    for (std::uint64_t word : free) freed += static_cast<std::uint32_t>(std::popcount(word));
    return records.size() - freed;
  }

  [[nodiscard]] std::uint32_t fading_count() const { return fading; }

  [[nodiscard]] const Record* at(std::uint32_t id) const {
    if (id < records.size() && record_has_page(records[id])) return &records[id];
    return nullptr;
  }

  [[nodiscard]] const std::vector<std::uint32_t>& page_sections_view() const {
    return page_sections;
  }

  [[nodiscard]] std::uint32_t ids() const {
    return static_cast<std::uint32_t>(records.size());
  }

 private:
  void add_to(std::uint32_t page) {
    const std::size_t p = page;
    if (page_sections.size() <= p) page_sections.resize(p + 1, 0);
    page_sections[p] += 1;
  }

  void mark(std::uint32_t id) {
    if (all_dirty) return;
    if (dirty.size() >= kDirtyLimit) {
      all_dirty = true;
      dirty.clear();
    } else {
      dirty.push_back(id);
    }
  }
};

[[nodiscard]] inline std::optional<std::uint32_t> record_page(const Record& r) {
  return r.key[3] >= 0 ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(r.key[3]))
                       : std::nullopt;
}

// The flagged sections by when their fade is over: gpu_culling.rs `Fades`.
struct SectionFades {
  using Due = std::pair<std::chrono::steady_clock::time_point, facile::core::gfx_occlusion::SectionKey>;
  std::vector<Due> due;
  std::optional<std::uint64_t> fade_ms;

  struct Later {
    [[nodiscard]] bool operator()(const Due& a, const Due& b) const {
      if (a.first != b.first) return a.first > b.first;
      return section_key_greater(a.second, b.second);
    }
  };

  void push(std::chrono::steady_clock::time_point end,
            facile::core::gfx_occlusion::SectionKey key) {
    due.push_back({end, key});
    std::push_heap(due.begin(), due.end(), Later{});
  }

  [[nodiscard]] std::optional<facile::core::gfx_occlusion::SectionKey> pop_due(
      std::chrono::steady_clock::time_point now) {
    if (due.empty()) return std::nullopt;
    Due& top = due.front();
    if (top.first > now) return std::nullopt;
    std::pop_heap(due.begin(), due.end(), Later{});
    Due last = due.back();
    due.pop_back();
    return last.second;
  }

  void clear_due() { due.clear(); }

  [[nodiscard]] std::vector<facile::core::gfx_occlusion::SectionKey> pending() const {
    std::vector<facile::core::gfx_occlusion::SectionKey> out;
    out.reserve(due.size());
    for (const Due& e : due) out.push_back(e.second);
    return out;
  }
};

[[nodiscard]] inline bool section_key_greater(const facile::core::gfx_occlusion::SectionKey& a,
                                             const facile::core::gfx_occlusion::SectionKey& b) {
  if (a.x != b.x) return a.x > b.x;
  if (a.y != b.y) return a.y > b.y;
  return a.z > b.z;
}

// The changed records, each once; ids past the end left with the records they
// held: gpu_culling.rs prepare_buffers' scratch build.
inline void prepare_changed_updates(SectionRecords& records, std::vector<Update>& scratch) {
  scratch.clear();
  if (records.all_dirty) return;
  auto& dirty = records.dirty;
  std::sort(dirty.begin(), dirty.end());
  dirty.erase(std::unique(dirty.begin(), dirty.end()), dirty.end());
  const std::uint32_t ids = static_cast<std::uint32_t>(records.records.size());
  for (std::uint32_t id : dirty) {
    if (id >= ids) continue;
    Update u{};
    u.id = {id, 0, 0, 0};
    u.record = records.records[id];
    scratch.push_back(u);
  }
}

// The staged changed records are written: the dirty list goes with them.
inline void reset_staged_dirty(SectionRecords& records) {
  records.dirty.clear();
  records.all_dirty = false;
}

struct PageRegion {
  std::uint32_t page = 0;
  std::uint32_t first = 0;
  std::uint32_t size = 0;
};

// Each page's region in the tables' words: [first, size] pairs, size the room
// RUNS draws of every record on it need. gpu_culling.rs prepare_buffers.
[[nodiscard]] inline void build_page_regions(const std::vector<std::uint32_t>& page_sections,
                                             std::uint32_t pass_pages,
                                             std::vector<std::uint32_t>& pairs,
                                             std::vector<PageRegion>& pages) {
  pairs.clear();
  pages.clear();
  std::uint32_t first = 0;
  for (std::uint32_t page = 0; page < pass_pages; ++page) {
    const std::uint32_t size =
        kRuns * (page < page_sections.size() ? page_sections[page] : 0u);
    pairs.push_back(first);
    pairs.push_back(size);
    if (size > 0) pages.push_back(PageRegion{page, first, size});
    first += size;
  }
}

} // namespace facile::renderer::gpu_culling
