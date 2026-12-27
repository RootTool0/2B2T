#pragma once

#include "facile/renderer/block_item.hpp"
#include "facile/ui/image.hpp"
#include "sprite_sheet.hpp"
#include "water_assets.hpp"
#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>

namespace facile::app {
inline bool load_world_assets(renderer::Renderer& renderer, const std::filesystem::path& root,
                              const std::filesystem::path& resources, std::string& error) {
  const auto* base = SDL_GetBasePath();
  ui::Image skin;
  if (!base) return false;
  const std::filesystem::path dir(std::u8string(base, base + std::char_traits<char>::length(base)));
  if (!ui::load_png(dir / "facile.png", skin, &error)) return false;
  if (skin.width != 64 || skin.height != 64) {
    error = "Expected a 64x64 player skin";
    return false;
  }
  constexpr unsigned side = renderer::WaterSprites::side;
  constexpr unsigned stride = side * side * 4;
  std::vector<std::uint8_t> pixels(renderer::Renderer::kWorldLayers * stride);
  ui::Image grass, overlay;
  if (!ui::load_png(root / "grass_colormap.png", grass, &error) ||
      !ui::load_png(root / "grass_block_side_overlay.png", overlay, &error)) return false;
  const auto sample = [](const ui::Image& image, unsigned x, unsigned y) {
    const auto w = static_cast<unsigned>(image.width), h = static_cast<unsigned>(image.height);
    return image.rgba.data() + 4ULL * ((y * h / side) * w + x * w / side);
  };
  // Plains temperature 0.8, downfall 0.4 until snapshots carry biome data.
  const auto* tint = sample(grass, 50, 173);
  const char* names[]{"grass_block_top", "grass_block_side", "dirt", "stone", "clouds", "sun"};
  for (unsigned layer = 0; layer <= renderer::Renderer::kSkinLayer; ++layer) {
    const std::string name = layer < std::size(names) ? std::string(names[layer]) :
                             "moon_" + std::to_string(layer - std::size(names));
    ui::Image image;
    if (layer == renderer::Renderer::kSkinLayer) image = skin;
    else if (!ui::load_png(root / (name + ".png"), image, &error)) return false;
    if (image.width != image.height) {
      error = "expected a square texture: " + name;
      return false;
    }
    auto* dst = pixels.data() + layer * stride;
    for (unsigned y = 0; y < side; ++y) {
      for (unsigned x = 0; x < side; ++x, dst += 4) {
        const auto* src = sample(image, x, y);
        std::copy_n(src, 4, dst);
        if (layer > 1) continue;
        const auto* ink = layer == 0 ? src : sample(overlay, x, y);
        for (unsigned c = 0; c < 3; ++c) {
          const unsigned color = ink[c] * tint[c] / 255U;
          dst[c] = static_cast<std::uint8_t>((color * ink[3] + src[c] * (255U - ink[3])) / 255U);
        }
      }
    }
  }
  // Tree blocks are part of the same array as terrain. Resolve them from the
  // player's extracted Minecraft resources when the small app asset bundle does
  // not contain them.
  const auto block_texture = [&](std::string_view name, ui::Image& image) {
    if (ui::load_png(root / (std::string(name) + ".png"), image, nullptr)) return true;
    if (!resources.empty() && ui::load_png(resources / "assets/minecraft/textures/block" /
                                           (std::string(name) + ".png"), image, nullptr)) return true;
    const std::array<std::filesystem::path, 2> fallbacks{
        std::filesystem::path("C:/Games/Horizon/.local/horizon-client/26.3/assets/minecraft/textures/block"),
        std::filesystem::path("C:/Games/Horizon/assets/minecraft/textures/block")};
    for (const auto& base : fallbacks)
      if (ui::load_png(base / (std::string(name) + ".png"), image, nullptr)) return true;
    if (const char* appdata = SDL_getenv("APPDATA")) {
      const auto base = std::filesystem::path(appdata) / ".minecraft/assets/minecraft/textures/block";
      if (ui::load_png(base / (std::string(name) + ".png"), image, nullptr)) return true;
    }
    return false;
  };
  ui::Image oak_log, oak_log_top, oak_leaves;
  if (!block_texture("oak_log", oak_log) || !block_texture("oak_log_top", oak_log_top) ||
      !block_texture("oak_leaves", oak_leaves)) {
    error = "Missing oak textures in assets or resources/assets/minecraft/textures/block";
    return false;
  }
  const auto copy_layer = [&](std::uint32_t layer, const ui::Image& image) {
    auto* dst = pixels.data() + static_cast<std::size_t>(layer) * stride;
    for (unsigned y = 0; y < side; ++y) for (unsigned x = 0; x < side; ++x) {
      const auto* src = sample(image, x, y);
      std::copy_n(src, 4, dst + (static_cast<std::size_t>(y) * side + x) * 4);
    }
  };
  ui::Image planks, table_top, table_front, table_side, coal_ore, iron_ore, cobblestone;
  for (const auto& [name, image] : std::array<std::pair<const char*, ui::Image*>, 7>{
            {{"oak_planks", &planks}, {"crafting_table_top", &table_top},
             {"crafting_table_front", &table_front}, {"crafting_table_side", &table_side},
              {"coal_ore", &coal_ore}, {"iron_ore", &iron_ore},
              {"cobblestone", &cobblestone}}}) {
    if (!block_texture(name, *image)) {
      error = std::string("Missing block texture: ") + name;
      return false;
    }
  }
  copy_layer(renderer::Renderer::kOakLogLayer, oak_log);
  copy_layer(renderer::Renderer::kOakLogTopLayer, oak_log_top);
  copy_layer(renderer::Renderer::kOakLeavesLayer, oak_leaves);
  copy_layer(renderer::Renderer::kPlanksLayer, planks);
  copy_layer(renderer::Renderer::kCraftingTableTopLayer, table_top);
  copy_layer(renderer::Renderer::kCraftingTableSideLayer, table_side);
  copy_layer(renderer::Renderer::kCoalOreLayer, coal_ore);
  copy_layer(renderer::Renderer::kIronOreLayer, iron_ore);
  copy_layer(renderer::Renderer::kCobblestoneLayer, cobblestone);
  constexpr const char* decorations[]{"vine", "red_mushroom", "brown_mushroom", "bee_nest_top",
                                      "bee_nest_bottom", "bee_nest_side", "bee_nest_front"};
  static_assert(std::size(decorations) == renderer::Renderer::kOakLogLayer - renderer::Renderer::kVineLayer);
  for (unsigned i = 0; i < std::size(decorations); ++i) {
    ui::Image image;
    if (!block_texture(decorations[i], image)) {
      error = std::string("Missing tree texture: ") + decorations[i];
      return false;
    }
    copy_layer(renderer::Renderer::kVineLayer + i, image);
  }
  // Apply the same foliage tint to the world, held block and inventory icon.
  for (const auto index : {renderer::Renderer::kOakLeavesLayer, renderer::Renderer::kVineLayer}) {
    auto* leaves = pixels.data() + index * stride;
    for (unsigned i = 0; i < stride; i += 4) {
      leaves[i] = static_cast<std::uint8_t>(leaves[i] * .56F);
      leaves[i + 1] = static_cast<std::uint8_t>(leaves[i + 1] * .82F);
      leaves[i + 2] = static_cast<std::uint8_t>(leaves[i + 2] * .44F);
    }
  }
  renderer::WaterSprites water;
  auto layer = std::span(pixels).subspan(renderer::Renderer::kWaterLayer * stride, stride);
  if (!load_water_assets(root, resources, layer, water, error)) return false;
  // The block strip feeds inventory icons and first-person held blocks.
  constexpr unsigned kStripLayers = renderer::block_item::kBlockStripLayers;
  std::vector<std::uint8_t> block_pixels(static_cast<std::size_t>(side) * side * kStripLayers * 4, 0);
  for (unsigned atlas_layer = 0; atlas_layer < 4; ++atlas_layer)
    std::copy_n(pixels.data() + static_cast<std::size_t>(atlas_layer) * stride, stride,
                block_pixels.data() + static_cast<std::size_t>(atlas_layer) * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kOakLogLayer) * stride,
              stride, block_pixels.data() + 4ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kOakLogTopLayer) * stride,
              stride, block_pixels.data() + 5ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kOakLeavesLayer) * stride,
              stride, block_pixels.data() + 6ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kPlanksLayer) * stride,
              stride, block_pixels.data() + 7ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kCraftingTableTopLayer) * stride,
              stride, block_pixels.data() + 8ULL * stride);
  for (unsigned y = 0; y < side; ++y) for (unsigned x = 0; x < side; ++x)
    std::copy_n(sample(table_front, x, y), 4,
                block_pixels.data() + (9ULL * side * side + y * side + x) * 4);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kCraftingTableSideLayer) * stride,
              stride, block_pixels.data() + 10ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kCoalOreLayer) * stride,
              stride, block_pixels.data() + 11ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kIronOreLayer) * stride,
              stride, block_pixels.data() + 12ULL * stride);
  std::copy_n(pixels.data() + static_cast<std::size_t>(renderer::Renderer::kCobblestoneLayer) * stride,
              stride, block_pixels.data() + 13ULL * stride);

  // Pack HUD and item sprites into a single 2D atlas in slot kSpriteSlot.
  load_title_sprites(root, resources);
  const auto sprite_texture = [&](const std::string& name, const std::string& rel) {
    if (g_sprites.add(name, root / "sprites" / (rel + ".png"))) return;
    g_sprites.add(name, resources / "assets/minecraft/textures/gui/sprites" / (rel + ".png"));
  };
  for (const char* heart : {"container", "container_blinking", "full", "full_blinking", "half",
                            "half_blinking"})
    sprite_texture(std::string("hud/heart/") + heart, std::string("hud/heart/") + heart);
  for (const char* food : {"food_empty", "food_half", "food_full"})
    sprite_texture(std::string("hud/") + food, std::string("hud/") + food);
  for (const char* icon : {"pause_menu/bug", "pause_menu/social_interactions",
                           "pause_menu/player_reporting", "friends/friends"})
    sprite_texture(icon, icon);
  for (const char* item : {"stick", "wooden_pickaxe", "wooden_axe", "wooden_shovel", "wooden_sword",
                           "stone_pickaxe", "stone_axe", "stone_shovel", "stone_sword"}) {
    const std::string name = std::string("item/") + item;
    if (g_sprites.add(name, root / (std::string("item_") + item + ".png"))) continue;
    g_sprites.add(name, resources / "assets/minecraft/textures/item" / (std::string(item) + ".png"));
  }
  for (int stage = 0; stage < 10; ++stage) {
    const auto suffix = std::to_string(stage) + ".png";
    const auto name = "block/destroy_stage_" + std::to_string(stage);
    if (g_sprites.add(name, root / "sprites" / ("destroy_stage_" + suffix))) continue;
    g_sprites.add(name, resources / "assets/minecraft/textures/block" /
                            ("destroy_stage_" + suffix));
  }

  if (renderer.upload_world_atlas(side, pixels, water) &&
      renderer.upload_rgba_texture(renderer::block_item::kBlockSlot, block_pixels.data(), side,
                                   kStripLayers * side) &&
      renderer.upload_rgba_texture(renderer::block_item::kArmSlot, skin.rgba.data(), 64, 64) &&
      renderer.upload_rgba_texture(renderer::block_item::kSpriteSlot, g_sprites.atlas.rgba.data(),
                                   static_cast<std::uint32_t>(g_sprites.atlas.width),
                                   static_cast<std::uint32_t>(g_sprites.atlas.height))) return true;
  error = "Vulkan world texture upload failed";
  return false;
}
} // namespace facile::app
