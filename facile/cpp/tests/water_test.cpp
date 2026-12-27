#include "water_assets.hpp"
#include "facile/world/generation.hpp"
#include "facile/world/water.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace {
using namespace facile;
using core::BlockPos;
using renderer::WaterSprites;

bool animation() {
  // Mark each frame in alpha, and one corner in RGB to check row and column order.
  ui::Image strip{16, 512, std::vector<std::uint8_t>(16 * 512 * 4, 255)};
  for (unsigned y = 0; y < 512; ++y)
    for (unsigned x = 0; x < 16; ++x)
      strip.rgba[4 * (16 * y + x) + 3] = static_cast<std::uint8_t>(y / 16 + 100);
  strip.rgba[4 * (16 * 511 + 15)] = 0;
  std::vector<std::uint8_t> layer(256 * 256 * 4);
  auto still = std::span(layer).first(layer.size() / 2);
  auto flow = std::span(layer).last(layer.size() / 2);
  WaterSprites sprites;
  const auto slow = core::json::parse(R"({"animation":{"frametime":2}})");
  const auto fast = core::json::parse(R"({"animation":{}})");
  if (!app::pack_water_strip(strip, slow, still, sprites.still)) return false;
  ui::Image large{32, 1024, std::vector<std::uint8_t>(32 * 1024 * 4, 255)};
  large.rgba[7] = 180;
  if (!app::pack_water_strip(large, fast, flow, sprites.flow)) return false;
  if (still[0] != 63 || still[1] != 118 || still[2] != 228 || still[3] != 100 ||
      still[4 * 256 * 32 + 3] != 108 || still.back() != 131 ||
      still[still.size() - 8] != 0 || still[still.size() - 12] != 63 ||
      flow[3] != 255 || flow[7] != 180) return false;
  return sprites.slots(1, 15) == std::array{0.F, 33.F, 15.F} &&
         sprites.slots(2, 15) == std::array{1.F, 34.F, 15.F} &&
         sprites.slots(32, 15) == std::array{16.F, 32.F, 15.F} &&
         sprites.slots(63, 15) == std::array{31.F, 63.F, 15.F} &&
         sprites.slots(64, 15) == std::array{0.F, 32.F, 15.F};
}

bool invalid_strip() {
  WaterSprites::Clip clip;
  std::vector<std::uint8_t> half(256 * 128 * 4);
  ui::Image image{1, 1, {255, 255, 255, 180}};
  for (auto text : {R"({})", R"({"animation":{"frametime":0}})",
                    R"({"animation":{"frametime":1.5}})", R"({"animation":{"frames":[0]}})"})
    if (app::pack_water_strip(image, core::json::parse(text), half, clip)) return false;
  image.height = 33;
  image.rgba.resize(132);
  return !app::pack_water_strip(image, core::json::parse(R"({"animation":{}})"), half, clip);
}

bool coordinates() {
  using renderer::water_uv;
  return water_uv(1, 0, false, 0, 0) == std::array{1.F, 0.F} &&
         water_uv(0, 0, false, 1, 0) == std::array{.75F, .25F} &&
         water_uv(0, 1, false, 1, 0) == std::array{.25F, .25F} &&
         water_uv(1, 1, false, 0, -1) == std::array{.25F, .25F} &&
         water_uv(1, .25F, true, 0, 0) == std::array{0.F, .125F} &&
         water_uv(0, 1, true, 0, 0) == std::array{.5F, .5F};
}

bool stream() {
  using namespace world;
  ChunkMap chunks;
  auto left = chunks.get_or_create({-1, 0});
  auto right = chunks.get_or_create({0, 0});
  for (int x = -1; x <= 8; ++x) {
    const BlockPos p{x, 0, 8};
    auto chunk = chunks.get(p.chunk());
    chunk->set_block(p.offset(0, -1, 0), kStoneState);
    chunk->set_block(p.offset(0, 0, -1), kStoneState);
    chunk->set_block(p.offset(0, 0, 1), kStoneState);
  }
  left->set_block({-2, 0, 8}, kStoneState);
  const BlockPos spring{-1, 0, 8};
  left->set_block(spring, kWaterState);
  WaterTicks ticks;
  ticks.changed(chunks, spring, 0);
  if (!ticks.advance(chunks, 4).empty()) return false;
  for (int i = 0; i < 7; ++i) {
    ticks.advance(chunks, (i + 1) * 5);
    if (water_amount(right->get_block({i, 0, 8})) != 7 - i ||
        right->get_block({i + 1, 0, 8}) != kAirState) return false;
  }
  ticks.advance(chunks, 40);
  if (right->get_block({7, 0, 8}) != kAirState || water_current(chunks, spring).x < .999) return false;
  const auto mesh = mesh_chunk(chunks, *left);
  return std::count_if(mesh.vertices.begin(), mesh.vertices.end(), [](const auto& v) {
    return v.material == core::TerrainMaterial::Water && v.flow_x > .999F && v.flow_z == 0;
  }) == 6 && std::abs(water_corner(chunks, spring, 1, 1) - 87.F / 99) < .00001F;
}
} // namespace

int main() {
  if (!animation()) { std::cerr << "Water atlas or frame selection failed\n"; return 1; }
  if (!invalid_strip()) { std::cerr << "Invalid water animation accepted\n"; return 1; }
  if (!coordinates()) { std::cerr << "Water texture mapping failed\n"; return 1; }
  if (!stream()) { std::cerr << "Cross-chunk water flow or mesh failed\n"; return 1; }
  return 0;
}
