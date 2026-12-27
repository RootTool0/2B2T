#pragma once

#include "facile/ui/image.hpp"
#include "facile/core/bidi.hpp"
#include <unordered_map>

#include <array>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <string>
#include <vector>

namespace facile::ui {

enum class MenuTexture : std::uint8_t {
  White,
  PanoramaOverlay,
  Logo,
  Edition,
  Button,
  ButtonHighlighted,
  FontAscii,
  Crosshair,
  Hotbar,
  Selection,
  BlockModel,
  SpriteAtlas
};

struct MenuQuad {
  MenuTexture texture;
  float x, y, w, h;
  float u0, v0, u1, v1;
  float r = 1, g = 1, b = 1, a = 1;
  std::uint32_t block = 0;
  float rotation_degrees = 0;
  float pivot_x = 0, pivot_y = 0;
};

struct MenuButton {
  std::string label;
  float x, y, w, h;
  int id;
  bool enabled;
};

struct MenuScene {
  int width = 0, height = 0;
  std::vector<MenuQuad> quads;
  std::vector<MenuButton> buttons;
  int list_top = 0, list_bottom = 0;
  int list_width = 0, list_gap = 0;
};

// Bitmap provider metrics, in logical GUI pixels. Keep only advances after upload.
struct BitmapFont {
  struct Glyph { int x, y, w, h, offset, advance; };
  std::unordered_map<char32_t, Glyph> extra;
  float ascii_fraction = 1.F;
  std::array<int, 128> advances{};

  BitmapFont() {
    advances.fill(6);
    advances[' '] = 4;
  }

  bool load_ascii(const Image& atlas) {
    if (atlas.width < 16 || atlas.height < 16 || atlas.width % 16 || atlas.height % 16 ||
        atlas.rgba.size() / 4 / atlas.width != static_cast<std::size_t>(atlas.height)) return false;
    const unsigned cell_w = static_cast<unsigned>(atlas.width / 16);
    const unsigned cell_h = static_cast<unsigned>(atlas.height / 16);
    const float scale = 8.0F / static_cast<float>(cell_h);
    for (unsigned c = 33; c <= 126; ++c) {
      const auto used = bitmap_glyph_used_width(atlas, c % 16 * cell_w, c / 16 * cell_h,
                                                cell_w, cell_h);
      advances[c] = static_cast<int>(static_cast<float>(used) * scale + 0.5F) + 1;
    }
    glyph_width = static_cast<float>(cell_w) * scale;
    return true;
  }

  [[nodiscard]] int advance(char32_t c) const {
    if (c < 32) return 0;
    if (c <= 126) return advances[c];
    const auto it = extra.find(c);
    return it == extra.end() ? advances['?'] : it->second.advance;
  }

  [[nodiscard]] float width(const std::string& text) const {
    int total = 0;
    for (auto c : core::bidi::utf8_to_u32(text)) total += advance(c);
    return static_cast<float>(total);
  }

  float glyph_width = 8.0F;
};

namespace detail {

inline void add_button(std::vector<MenuQuad>& quads, MenuTexture texture,
                       float x, float y, float w, float h) {
  constexpr float border = 3.0f;
  const float l = std::min(border, std::floor(w / 2.0f));
  const float r = l;
  const float t = std::min(border, std::floor(h / 2.0f));
  const float b = t;
  const float sw = 200.0f, sh = 20.0f;
  const auto part = [&](float sx, float sy, float ssw, float ssh, float dx, float dy, float dw,
                        float dh) {
    if (dw <= 0 || dh <= 0) return;
    quads.push_back(MenuQuad{texture, dx, dy, dw, dh, sx/sw, sy/sh,
                             (sx+ssw)/sw, (sy+ssh)/sh});
  };
  part(0,0,border,border,x,y,l,t);
  part(border,0,sw-2*border,border,x+l,y,w-l-r,t);
  part(sw-r,0,border,border,x+w-r,y,r,t);
  part(0,sh-b,border,border,x,y+h-b,l,b);
  part(border,sh-b,sw-2*border,border,x+l,y+h-b,w-l-r,b);
  part(sw-r,sh-b,border,border,x+w-r,y+h-b,r,b);
  part(0,t,border,sh-t-b,x,y+t,l,h-t-b);
  part(border,t,sw-2*border,sh-t-b,x+l,y+t,w-l-r,h-t-b);
  part(sw-r,t,border,sh-t-b,x+w-r,y+t,r,h-t-b);
}

inline void add_glyphs(const BitmapFont& font, std::vector<MenuQuad>& quads,
                       const std::string& text, float x, float y, float shade) {
  for (auto c : core::bidi::utf8_to_u32(text)) {
    if (c < 32) continue;
    if (c > 126) {
      if (const auto it = font.extra.find(c); it != font.extra.end()) {
        const auto& g = it->second;
        quads.push_back({MenuTexture::FontAscii, x, y + g.offset, float(g.w), float(g.h),
                         g.x / 256.F, g.y / 2048.F, (g.x+g.w) / 256.F, (g.y+g.h) / 2048.F,
                         shade, shade, shade, 1.F});
        x += g.advance;
        continue;
      }
      c = '?';
    }
    if (c != ' ') {
      const float du = font.ascii_fraction / 16.F;
      const float dv = font.extra.empty() ? 1.F / 16.F : 8.F / 2048.F;
      const float u = static_cast<float>(c % 16) * du;
      const float v = static_cast<float>(c / 16) * dv;
      quads.push_back(MenuQuad{MenuTexture::FontAscii, x, y, font.glyph_width, 8.0F,
                               u, v, u + du, v + dv,
                               shade, shade, shade, 1.0F});
    }
    x += static_cast<float>(font.advances[c]);
  }
}

inline void add_text(const BitmapFont& font, std::vector<MenuQuad>& quads,
                     const std::string& text, float x, float y, bool enabled = true) {
  x = std::floor(x + 0.5F);
  y = std::floor(y + 0.5F);
  // Convert the GUI greys to linear light for the sRGB swapchain.
  static const auto linear = [](int channel) {
    return std::pow((static_cast<float>(channel) / 255.0F + 0.055F) / 1.055F, 2.4F);
  };
  static const float disabled = linear(160);
  static const float white_shadow = linear(255 / 4);
  static const float disabled_shadow = linear(160 / 4);
  const float shade = enabled ? 1.0F : disabled;
  const float shadow = enabled ? white_shadow : disabled_shadow;
  add_glyphs(font, quads, text, x + 1.0F, y + 1.0F, shadow);
  add_glyphs(font, quads, text, x, y, shade);
}

inline void add_text(std::vector<MenuQuad>& quads, const std::string& text,
                     float x, float y, bool enabled = true) {
  add_text(BitmapFont{}, quads, text, x, y, enabled);
}

} // namespace detail

struct PauseLabels {
  std::string title;
  std::string back;
  std::string advancements;
  std::string stats;
  std::string options;
  std::string world_options;
  std::string quit;
};

inline MenuScene build_pause_menu(int width, int height, int hovered_id = -1,
                                  const BitmapFont& font = {},
                                  const PauseLabels& labels = {}) {
  MenuScene scene;
  scene.width = width;
  scene.height = height;

  const float w = static_cast<float>(width);
  const float h = static_cast<float>(height);
  const float cx = std::floor(w / 2.0f);

  detail::add_text(font, scene.quads, labels.title,
                   cx - font.width(labels.title) / 2.0F, 40.0F);

  // PauseScreen GridLayout: 212x166 at (w/2 - 106, (h - 166) / 4).
  const float x0 = cx - 106.0F;
  const float y0 = std::floor((h - 166.0F) / 4.0F);
  scene.buttons.push_back(MenuButton{labels.back, x0 + 4, y0 + 50, 204, 20, 1, true});
  scene.buttons.push_back(MenuButton{labels.advancements, x0 + 4, y0 + 74, 98, 20, 4, true});
  scene.buttons.push_back(MenuButton{labels.stats, x0 + 110, y0 + 74, 98, 20, 5, true});
  for (int i = 0; i < 4; ++i)
    scene.buttons.push_back(MenuButton{"", x0 + 60 + i * 24, y0 + 98, 20, 20, 6 + i, true});
  scene.buttons.push_back(MenuButton{labels.options, x0 + 4, y0 + 122, 98, 20, 2, true});
  scene.buttons.push_back(MenuButton{labels.world_options, x0 + 110, y0 + 122, 98, 20, 10, true});
  scene.buttons.push_back(MenuButton{labels.quit, x0 + 4, y0 + 146, 204, 20, 3, true});

  for (const MenuButton& button : scene.buttons) {
    const bool hovered = button.enabled && button.id == hovered_id;
    detail::add_button(scene.quads,
        hovered ? MenuTexture::ButtonHighlighted : MenuTexture::Button,
        button.x, button.y, button.w, button.h);
    if (button.label.empty()) continue;
    const float text_x = button.x + std::floor((button.w - font.width(button.label)) / 2.0F);
    detail::add_text(font, scene.quads, button.label, text_x, button.y + 6.0F, button.enabled);
  }

  return scene;
}

struct MainLabels {
  std::string singleplayer;
  std::string multiplayer;
  std::string realms;
  std::string options;
  std::string quit;
  std::string version;
  std::string attribution;
  std::string friends;
  std::string language;
  std::string accessibility;
  std::string splash;
  float splash_pulse = 0.0F;
  std::array<MenuQuad, 3> icon_sprites{};
};

inline MenuScene build_main_menu(int width, int height,
                                 bool multiplayer_allowed = true,
                                 int hovered_id = -1, const BitmapFont& font = {},
                                 const MainLabels& labels = {}) {
  MenuScene scene;
  scene.width = width;
  scene.height = height;

  const float w = static_cast<float>(width);
  const float h = static_cast<float>(height);
  const float cx = std::floor(w / 2.0f);

  scene.quads.push_back(MenuQuad{MenuTexture::Logo, cx - 128.0f, 30.0f, 256.0f, 44.0f,
                                 0.0f, 0.0f, 1.0f, 44.0f / 64.0f});
  scene.quads.push_back(MenuQuad{MenuTexture::Edition, cx - 64.0f, 67.0f, 128.0f, 14.0f,
                                 0.0f, 0.0f, 1.0f, 14.0f / 16.0f});

  const float y0 = std::floor(h / 4.0f) + 48.0f;
  scene.buttons.push_back(MenuButton{labels.singleplayer, cx - 100.0f, y0, 200.0f, 20.0f, 1, true});
  scene.buttons.push_back(MenuButton{labels.multiplayer, cx - 100.0f, y0 + 24.0f,
                                     200.0f, 20.0f, 4, multiplayer_allowed});
  scene.buttons.push_back(MenuButton{labels.realms, cx - 100.0f, y0 + 48.0f,
                                     200.0f, 20.0f, 8, multiplayer_allowed});
  scene.buttons.push_back(MenuButton{labels.options, cx - 100.0f, y0 + 96.0f,
                                     98.0f, 20.0f, 3, true});
  scene.buttons.push_back(MenuButton{labels.quit, cx + 2.0f, y0 + 96.0f,
                                     98.0f, 20.0f, 2, true});

  for (const MenuButton& button : scene.buttons) {
    const bool hovered = button.enabled && button.id == hovered_id;
    detail::add_button(scene.quads,
        hovered ? MenuTexture::ButtonHighlighted : MenuTexture::Button,
        button.x, button.y, button.w, button.h);
    const float text_x = button.x + std::floor((button.w - font.width(button.label)) / 2.0F);
    detail::add_text(font, scene.quads, button.label, text_x, button.y + 5.0f, button.enabled);
  }

  const float icon_y = y0 + 72.0F;
  const std::array<std::string, 3> icon_labels{
      labels.friends, labels.language, labels.accessibility};
  const std::array<int, 3> icon_ids{5, 6, 7};
  for (std::size_t i = 0; i < icon_labels.size(); ++i) {
    const float x = cx - 34.0F + static_cast<float>(i) * 24.0F;
    const bool hovered = icon_ids[i] == hovered_id;
    scene.buttons.insert(scene.buttons.begin() + 3 + static_cast<std::ptrdiff_t>(i),
                         {icon_labels[i], x, icon_y, 20.0F, 20.0F, icon_ids[i], true});
    detail::add_button(scene.quads, hovered ? MenuTexture::ButtonHighlighted : MenuTexture::Button,
                       x, icon_y, 20.0F, 20.0F);
    if (labels.icon_sprites[i].w > 0 && labels.icon_sprites[i].h > 0) {
      auto icon = labels.icon_sprites[i];
      icon.x = x + (20.0F - icon.w) * 0.5F;
      icon.y = icon_y + (20.0F - icon.h) * 0.5F;
      scene.quads.push_back(icon);
    }
  }

  if (!labels.splash.empty()) {
    const float text_width = font.width(labels.splash);
    const float scale = 1.75F * 100.0F / (text_width + 32.0F) *
                        (1.0F + 0.06F * labels.splash_pulse);
    const std::size_t first = scene.quads.size();
    detail::add_text(font, scene.quads, labels.splash, -text_width * 0.5F, -8.0F);
    const float pivot_x = cx + 123.0F, pivot_y = 69.0F;
    const auto chars = core::bidi::utf8_to_u32(labels.splash);
    const auto glyph_count = static_cast<std::size_t>(
        std::count_if(chars.begin(), chars.end(), [](char32_t c) { return c > 32; }));
    for (std::size_t i = first; i < scene.quads.size(); ++i) {
      auto& q = scene.quads[i];
      q.x = pivot_x + q.x * scale;
      q.y = pivot_y + q.y * scale;
      q.w *= scale;
      q.h *= scale;
      const bool shadow = i - first < glyph_count;
      q.r = shadow ? 0.0F : 1.0F;
      q.g = shadow ? 0.0F : 1.0F;
      q.b = 0.0F;
      q.rotation_degrees = -20.0F;
      q.pivot_x = pivot_x;
      q.pivot_y = pivot_y;
    }
  }

  detail::add_text(font, scene.quads, labels.version, 2.0f, h - 10.0f);
  detail::add_text(font, scene.quads, labels.attribution,
                   w - 2.0f - font.width(labels.attribution), h - 10.0f);

  return scene;
}

inline int hit_test(const MenuScene& scene, float x, float y) {
  for (auto it = scene.buttons.rbegin(); it != scene.buttons.rend(); ++it) {
    if (!it->enabled) continue;
    if (x >= it->x && x < it->x + it->w && y >= it->y && y < it->y + it->h) {
      return it->id;
    }
  }
  return -1;
}

} // namespace facile::ui
