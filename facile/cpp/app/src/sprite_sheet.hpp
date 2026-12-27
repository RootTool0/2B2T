#pragma once

#include "facile/ui/image.hpp"
#include "facile/ui/menu.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace facile::app {

// Shelf-packed RGBA atlas of vanilla GUI/item sprites for hearts, food, icons and tools.
struct SpriteSheet {
  struct Entry {
    std::array<float, 4> uv{}; // u0, v0, u1, v1
    int w = 0, h = 0;
  };
  ui::Image atlas;
  std::map<std::string, Entry, std::less<>> entries;
  int pen_x = 1, pen_y = 1, row_h = 0;

  SpriteSheet() {
    atlas.width = 512;
    atlas.height = 512;
    atlas.rgba.assign(static_cast<std::size_t>(atlas.width) * atlas.height * 4, 0);
  }

  bool add(std::string_view name, const std::filesystem::path& path) {
    if (entries.contains(std::string(name))) return true;
    ui::Image image;
    if (!ui::load_png(path, image, nullptr) || image.width <= 0 || image.height <= 0) return false;
    if (pen_x + image.width + 1 > atlas.width) {
      pen_x = 1;
      pen_y += row_h + 1;
      row_h = 0;
    }
    if (pen_y + image.height + 1 > atlas.height) return false;
    for (int y = 0; y < image.height; ++y) {
      const auto* src = image.rgba.data() + static_cast<std::size_t>(y) * image.width * 4;
      auto* dst = atlas.rgba.data() +
                  (static_cast<std::size_t>(pen_y + y) * atlas.width + pen_x) * 4;
      std::copy_n(src, static_cast<std::size_t>(image.width) * 4, dst);
    }
    Entry entry;
    entry.w = image.width;
    entry.h = image.height;
    const float inv_w = 1.F / static_cast<float>(atlas.width);
    const float inv_h = 1.F / static_cast<float>(atlas.height);
    entry.uv = {pen_x * inv_w, pen_y * inv_h, (pen_x + image.width) * inv_w,
                (pen_y + image.height) * inv_h};
    entries.emplace(std::string(name), entry);
    pen_x += image.width + 1;
    row_h = std::max(row_h, image.height);
    return true;
  }

  const Entry* find(std::string_view name) const {
    const auto it = entries.find(std::string(name));
    return it == entries.end() ? nullptr : &it->second;
  }
};

inline SpriteSheet g_sprites;

inline void load_title_sprites(const std::filesystem::path& root,
                                const std::filesystem::path& resources) {
  g_sprites = SpriteSheet{};
  const auto sprite = [&](std::string_view name, std::string_view rel) {
    if (g_sprites.add(name, root / "sprites" / (std::string(rel) + ".png"))) return;
    g_sprites.add(name, resources / "assets/minecraft/textures/gui/sprites" /
                             (std::string(rel) + ".png"));
  };
  for (const char* tab : {"tab", "tab_highlighted", "tab_selected", "tab_selected_highlighted"})
    sprite(std::string("widget/") + tab, std::string("widget/") + tab);
  sprite("icon/language", "icon/language");
  sprite("icon/accessibility", "icon/accessibility");
  sprite("friends/friends", "friends/friends");
  for (const char* file : {"tab_header_background", "header_separator", "footer_separator"}) {
    const auto name = std::string("gui/") + file;
    if (g_sprites.add(name, root / "sprites/gui" / (std::string(file) + ".png"))) continue;
    g_sprites.add(name, resources / "assets/minecraft/textures/gui" /
                             (std::string(file) + ".png"));
  }
}

inline void sprite_quad(ui::MenuScene& scene, std::string_view name, float x, float y, float w,
                        float h) {
  const auto* entry = g_sprites.find(name);
  if (!entry) return;
  const auto& uv = entry->uv;
  scene.quads.push_back({ui::MenuTexture::SpriteAtlas, x, y, w, h, uv[0], uv[1], uv[2], uv[3]});
}

inline void sprite_nine_slice(ui::MenuScene& scene, std::string_view name, float x, float y,
                              float w, float h, int left = 2, int top = 2, int right = 2,
                              int bottom = 0) {
  const auto* entry = g_sprites.find(name);
  if (!entry || entry->w <= 0 || entry->h <= 0) return;
  const auto [u0, v0, u1, v1] = entry->uv;
  const float su[4] = {0, static_cast<float>(left), static_cast<float>(entry->w - right),
                       static_cast<float>(entry->w)};
  const float sv[4] = {0, static_cast<float>(top), static_cast<float>(entry->h - bottom),
                       static_cast<float>(entry->h)};
  const float dx[4] = {x, x + left, x + w - right, x + w};
  const float dy[4] = {y, y + top, y + h - bottom, y + h};
  for (int row = 0; row < 3; ++row) for (int col = 0; col < 3; ++col) {
    const float dw = dx[col + 1] - dx[col], dh = dy[row + 1] - dy[row];
    if (dw <= 0 || dh <= 0) continue;
    const float a = u0 + (u1 - u0) * su[col] / entry->w;
    const float b = v0 + (v1 - v0) * sv[row] / entry->h;
    const float c = u0 + (u1 - u0) * su[col + 1] / entry->w;
    const float d = v0 + (v1 - v0) * sv[row + 1] / entry->h;
    scene.quads.push_back({ui::MenuTexture::SpriteAtlas, dx[col], dy[row], dw, dh, a, b, c, d});
  }
}

inline void sprite_tiled(ui::MenuScene& scene, std::string_view name, float x, float y, float w,
                         float h) {
  const auto* entry = g_sprites.find(name);
  if (!entry || entry->w <= 0 || entry->h <= 0) return;
  const auto [u0, v0, u1, v1] = entry->uv;
  for (float yy = 0; yy < h; yy += entry->h) for (float xx = 0; xx < w; xx += entry->w) {
    const float cw = std::min(static_cast<float>(entry->w), w - xx);
    const float ch = std::min(static_cast<float>(entry->h), h - yy);
    scene.quads.push_back({ui::MenuTexture::SpriteAtlas, x + xx, y + yy, cw, ch,
                           u0, v0, u0 + (u1 - u0) * cw / entry->w,
                           v0 + (v1 - v0) * ch / entry->h});
  }
}

} // namespace facile::app
