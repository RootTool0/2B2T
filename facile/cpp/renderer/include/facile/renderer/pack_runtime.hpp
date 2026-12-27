#pragma once

// Deterministic shader-pack runtime/parsing logic ported from Horizon's
// Rust shader pack runtime:
// - crates/horizon-client-render/src/gfx/pack_post.rs (noise resolution/default,
//   noise texel generation)
// - crates/horizon-client-render/src/gfx/pack_images.rs (buffer object runtime
//   length/size resolution)
//
// This module is GPU-independent: it models the deterministic size and texel
// calculations that feed the shader-pack runtime.

#include <array>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace facile::renderer::pack_runtime {

struct SamplerBinding { std::uint32_t binding = 0; bool sampler = true; };
struct GpuCapabilities {
  bool compute = false, fragment_storage = false, vertex_storage = false;
  bool clear = false, adapter_formats = false;
};
enum class MissingCapability : std::uint8_t { Compute, FragmentStorage, VertexStorage, Clear };
inline void disable_capability(GpuCapabilities& gpu, MissingCapability capability) {
  switch (capability) {
    case MissingCapability::Compute: gpu.compute = false; break;
    case MissingCapability::FragmentStorage: gpu.fragment_storage = false; break;
    case MissingCapability::VertexStorage: gpu.vertex_storage = false; break;
    case MissingCapability::Clear: gpu.clear = false; break;
  }
}
inline constexpr std::uint32_t kImageSinkR8Unorm = 1;
enum class StorageStage : std::uint8_t { Compute = 1, Fragment = 2, Vertex = 4 };
[[nodiscard]] constexpr std::uint8_t storage_stages(GpuCapabilities gpu) {
  return static_cast<std::uint8_t>((gpu.compute ? 1 : 0) |
      (gpu.fragment_storage ? 2 : 0) | (gpu.vertex_storage ? 4 : 0));
}
[[nodiscard]] constexpr bool storable_format(GpuCapabilities gpu, bool storage_binding_allowed) {
  return (gpu.compute || gpu.fragment_storage) && storage_binding_allowed;
}
// Mirrors the first-binding rule in pack_post::share_samplers. Returns old
// sampler binding -> shared binding; non-sampler resources are ignored.
[[nodiscard]] inline std::unordered_map<std::uint32_t, std::uint32_t> shared_sampler_slots(
    const std::vector<SamplerBinding>& resources,
    const std::unordered_map<std::uint32_t, std::uint32_t>& slots) {
  std::unordered_map<std::uint32_t, std::uint32_t> result;
  std::unordered_map<std::uint32_t, std::uint32_t> first;
  for (const auto& resource : resources) {
    if (!resource.sampler) continue;
    const auto slot = slots.find(resource.binding);
    if (slot == slots.end()) continue;
    const auto [it, inserted] = first.emplace(slot->second, resource.binding);
    if (!inserted) result.emplace(resource.binding, it->second);
  }
  return result;
}

enum class SamplerKind : std::uint8_t { Linear, Nearest, Repeat, NearestRepeat, Atlas, Buffer, Comparison };
enum class SamplerBindingKind : std::uint8_t { Filtering, NonFiltering, Comparison };
[[nodiscard]] constexpr SamplerBindingKind sampler_binding_kind(SamplerKind kind) {
  switch (kind) {
    case SamplerKind::Linear: case SamplerKind::Repeat: case SamplerKind::Atlas:
    case SamplerKind::Buffer: return SamplerBindingKind::Filtering;
    case SamplerKind::Nearest: case SamplerKind::NearestRepeat:
      return SamplerBindingKind::NonFiltering;
    case SamplerKind::Comparison: return SamplerBindingKind::Comparison;
  }
  return SamplerBindingKind::NonFiltering;
}
enum class SourceKind : std::uint8_t { Color, Depth, Depth1, Depth2, Noise, Dummy, Normals, Specular, Custom, Image, Shadow, Lightmap, ShadowDepth, ShadowColor, WaterMask, Atlas };
struct SamplerSource { SourceKind kind{}; bool filtering=false; bool blur=false; bool clamp=false; bool comparison=false; };
[[nodiscard]] inline SamplerKind sampler_kind(SamplerSource s) {
  switch (s.kind) {
    case SourceKind::Depth: case SourceKind::Depth1: case SourceKind::Depth2: case SourceKind::WaterMask: return SamplerKind::Nearest;
    case SourceKind::Noise: return SamplerKind::Repeat;
    case SourceKind::Shadow: return SamplerKind::Comparison;
    case SourceKind::ShadowDepth: return s.comparison ? SamplerKind::Comparison : SamplerKind::Nearest;
    case SourceKind::Atlas: return s.filtering ? SamplerKind::Atlas : SamplerKind::NearestRepeat;
    case SourceKind::Normals: case SourceKind::Specular: return SamplerKind::NearestRepeat;
    case SourceKind::Image: return s.filtering ? SamplerKind::Linear : SamplerKind::Nearest;
    case SourceKind::Custom:
      if (s.blur && s.filtering) return s.clamp ? SamplerKind::Linear : SamplerKind::Repeat;
      return s.clamp ? SamplerKind::Nearest : SamplerKind::NearestRepeat;
    case SourceKind::Color: return s.filtering ? SamplerKind::Buffer : SamplerKind::Nearest;
    case SourceKind::ShadowColor: case SourceKind::Dummy: return s.filtering ? SamplerKind::Linear : SamplerKind::Nearest;
    case SourceKind::Lightmap: return SamplerKind::Linear;
  }
  return SamplerKind::Nearest;
}

[[nodiscard]] inline std::uint64_t saturating_mul_u64(std::uint64_t a, std::uint64_t b) {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a) {
    return std::numeric_limits<std::uint64_t>::max();
  }
  return a * b;
}

[[nodiscard]] inline std::uint64_t next_multiple_of_u64(std::uint64_t value,
                                                        std::uint64_t multiple) {
  if (multiple == 0) {
    return value;
  }
  const std::uint64_t remainder = value % multiple;
  return remainder == 0 ? value : value + (multiple - remainder);
}

// `noiseTextureResolution`: the side of the `noisetex` Horizon makes when the
// pack gives none. Rust: `post.config.noise_resolution.unwrap_or(256)`.
[[nodiscard]] inline std::uint32_t resolve_noise_resolution(
    std::optional<std::uint32_t> configured) {
  return configured.value_or(256u);
}

// Rust `pack_post::noise`: `let size = size.min(device.limits().max_texture_dimension_2d);`
[[nodiscard]] inline std::uint32_t clamp_noise_size(
    std::uint32_t size, std::uint32_t max_texture_dimension_2d) {
  return size < max_texture_dimension_2d ? size : max_texture_dimension_2d;
}

// Deterministic `noisetex` texels, faithful to Rust `pack_post::noise`:
// xorshift64 state `0x2545_f491_4f6c_dd1d`, RGBA8, alpha always 255.
[[nodiscard]] inline std::vector<std::uint8_t> generate_noise_texels(
    std::uint32_t size, std::uint32_t max_texture_dimension_2d) {
  const std::uint32_t clamped = clamp_noise_size(size, max_texture_dimension_2d);
  const std::size_t texel_count =
      static_cast<std::size_t>(clamped) * static_cast<std::size_t>(clamped) * 4u;
  std::vector<std::uint8_t> texels(texel_count);
  std::uint64_t state = 0x2545f4914f6cdd1dULL;
  for (std::size_t i = 0; i < texel_count; ++i) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    if (i % 4 == 3) {
      texels[i] = 255u;
    } else {
      texels[i] = static_cast<std::uint8_t>(state >> 56);
    }
  }
  return texels;
}

// `bufferObject.<n>`: an SSBO's size in bytes, or bytes per pixel of the
// render size scaled. Faithful to `horizon_shaders::post::BufferObject` as
// used by `pack_images::buffer_size`.
struct BufferObjectBytes {
  std::uint64_t bytes = 0;
};

struct BufferObjectPerPixel {
  std::uint64_t bytes = 0;
  std::array<float, 2> scale{1.0f, 1.0f};
};

struct BufferObjectFile {
  std::uint64_t bytes = 0;
  // Path/data are preserved for parity with Rust's shape; size resolution uses
  // only `bytes`, as in Rust `BufferObject::size`.
  std::vector<std::uint8_t> data;
};

using BufferObject = std::variant<BufferObjectBytes, BufferObjectPerPixel, BufferObjectFile>;

// CPU state reset represented by pack_post::Pass::reset_history. Compute
// children are reset in their stored order, with no dependence on GPU objects.
struct PassHistory {
  std::vector<std::uint8_t> block;
  std::vector<std::uint8_t> initial_block;
  std::vector<std::uint64_t> groups;
  std::vector<std::uint64_t> portal_groups;
  std::vector<PassHistory> compute;
};
struct FinalTargetSize { std::array<std::uint32_t, 2> size{}; };
[[nodiscard]] constexpr FinalTargetSize final_target_size(std::array<std::uint32_t, 2> world_size) {
  return {world_size};
}
inline void reset_history(PassHistory& pass) {
  pass.block = pass.initial_block;
  pass.groups.clear();
  pass.portal_groups.clear();
  for (auto& compute : pass.compute) reset_history(compute);
}

[[nodiscard]] inline std::uint64_t buffer_object_size(const BufferObject& object,
                                                      std::array<std::uint32_t, 2> render) {
  std::uint64_t value = 0;
  if (const auto* bytes = std::get_if<BufferObjectBytes>(&object)) {
    value = bytes->bytes;
  } else if (const auto* per_pixel = std::get_if<BufferObjectPerPixel>(&object)) {
    const std::uint64_t w =
        static_cast<std::uint64_t>(static_cast<float>(render[0]) * per_pixel->scale[0]);
    const std::uint64_t h =
        static_cast<std::uint64_t>(static_cast<float>(render[1]) * per_pixel->scale[1]);
    value = saturating_mul_u64(saturating_mul_u64(per_pixel->bytes, w), h);
  } else if (const auto* file = std::get_if<BufferObjectFile>(&object)) {
    value = file->bytes;
  }
  return value < 16u ? 16u : value;
}

// Rust `pack_images::buffer_size`: size declared, or more when a shader binds it
// as a larger block (`least`), rounded up to a multiple of 4.
[[nodiscard]] inline std::uint64_t buffer_size(const BufferObject& object,
                                               std::array<std::uint32_t, 2> render,
                                               std::uint64_t least) {
  const std::uint64_t resolved = buffer_object_size(object, render);
  return next_multiple_of_u64(resolved < least ? least : resolved, 4u);
}

}  // namespace facile::renderer::pack_runtime
