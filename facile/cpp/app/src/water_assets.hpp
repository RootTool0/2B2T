#pragma once

#include "facile/core/json.hpp"
#include "facile/renderer/water_sprite.hpp"
#include "facile/ui/image.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>

namespace facile::app {

inline bool pack_water_strip(const ui::Image& image, const core::json::Value& metadata,
                             std::span<std::uint8_t> half, renderer::WaterSprites::Clip& clip) {
  using Sprites = renderer::WaterSprites;
  const auto& animation = metadata["animation"];
  const auto ticks = animation.contains("frametime") ? animation["frametime"].as_i64().value_or(0) : 1;
  if (!animation.is_object() || ticks < 1 || ticks > INT32_MAX || animation.contains("frames") ||
      animation["interpolate"].as_bool().value_or(false) || image.width <= 0 || image.height <= 0 ||
      image.height % image.width || image.height / image.width > int(Sprites::frames) ||
      image.rgba.size() != 4ULL * image.width * image.height ||
      half.size() != Sprites::side * Sprites::side * 2) return false;

  const auto edge = static_cast<unsigned>(image.width);
  clip = {static_cast<unsigned>(image.height) / edge, static_cast<unsigned>(ticks)};
  // Plains water_color (#3F76E4) until biome colors are available in chunk snapshots.
  constexpr unsigned tint[] = {63, 118, 228};
  constexpr unsigned columns = Sprites::side / Sprites::cell;
  for (unsigned i = 0; i < clip.count; ++i) {
    const auto x0 = (i % columns) * Sprites::cell, y0 = (i / columns) * Sprites::cell;
    for (unsigned y = 0; y < Sprites::cell; ++y) {
      const auto row = i * edge + y * edge / Sprites::cell;
      for (unsigned x = 0; x < Sprites::cell; ++x) {
        const auto* src = image.rgba.data() + 4ULL * (std::size_t(row) * edge + x * edge / Sprites::cell);
        auto* dst = half.data() + 4 * ((y0 + y) * Sprites::side + x0 + x);
        for (unsigned c = 0; c < 3; ++c) dst[c] = static_cast<std::uint8_t>(src[c] * tint[c] / 255);
        dst[3] = src[3];
      }
    }
  }
  return true;
}

inline bool load_water_assets(const std::filesystem::path& assets, const std::filesystem::path& resources,
                              std::span<std::uint8_t> layer, renderer::WaterSprites& sprites,
                              std::string& error) {
  namespace fs = std::filesystem;
  const fs::path blocks = "assets/minecraft/textures/block";
  fs::path dir = resources / blocks;
  if (resources.empty()) {
    dir = assets;
    if (!fs::is_regular_file(dir / "water_still.png")) dir = fs::path(".local/horizon-client/26.3") / blocks;
#ifdef _WIN32
    if (!fs::is_regular_file(dir / "water_still.png")) dir = fs::path("C:/Games/Horizon/.local/horizon-client/26.3") / blocks;
#endif
  }
  const auto load = [&](const char* name, auto half, auto& clip) {
    ui::Image strip;
    if (!ui::load_png(dir / name, strip, &error)) return false;
    const auto path = dir / (std::string(name) + ".mcmeta");
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      error = "Missing water animation: " + path.string();
      return false;
    }
    const std::string text(std::istreambuf_iterator<char>{in}, {});
    try {
      if (pack_water_strip(strip, core::json::parse(text), half, clip)) return true;
      error = "Unsupported water animation: " + path.string();
    } catch (const std::runtime_error& e) {
      error = path.string() + ": " + e.what();
    }
    return false;
  };
  return load("water_still.png", layer.first(layer.size()/2), sprites.still) &&
         load("water_flow.png", layer.subspan(layer.size()/2), sprites.flow);
}

} // namespace facile::app
