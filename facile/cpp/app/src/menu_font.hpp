#pragma once
#include "language.hpp"
#include "facile/ui/menu.hpp"

namespace facile::app {
// Keep all bitmap providers in the existing GUI font texture slot.
inline void add_font_pages(ui::BitmapFont& font, ui::Image& ascii,
                           const std::vector<std::filesystem::path>& roots) {
  if (ascii.width != 128 || ascii.height != 128) return;
  ui::Image atlas{256, 2048, std::vector<std::uint8_t>(256 * 2048 * 4)};
  int top = 0;
  const auto append = [&](const ui::Image& page) {
    for (int y = 0; y < page.height; ++y)
      std::copy_n(page.rgba.data() + y * page.width * 4, page.width * 4,
                  atlas.rgba.data() + (top + y) * atlas.width * 4);
    top += page.height;
  };
  append(ascii);
  for (const auto& root : roots) {
    if (root.empty()) continue;
    for (const auto& base : {root / "assets/minecraft", root / "minecraft"}) {
      const auto doc = read_json(base / "font/include/default.json");
      const auto* providers = doc["providers"].as_array();
      if (!providers) continue;
      for (const auto& provider : *providers) {
        const auto* file = provider["file"].as_string();
        const auto* rows = provider["chars"].as_array();
        if (!file || !rows || rows->empty() ||
            (*file != "minecraft:font/nonlatin_european.png" && *file != "minecraft:font/accented.png")) continue;
        ui::Image page;
        if (!ui::load_png(base / "textures" / file->substr(10), page) || page.width > atlas.width ||
            page.height > atlas.height - top || page.height % rows->size()) continue;
        const int h = page.height / static_cast<int>(rows->size());
        const auto ascent = provider["ascent"].as_i64().value_or(7);
        if (ascent < 0 || ascent > h) continue;
        int y = 0;
        for (const auto& row : *rows) {
          if (const auto* text = row.as_string()) {
            const auto chars = core::bidi::utf8_to_u32(*text);
            if (!chars.empty() && page.width % chars.size() == 0) {
              const int w = page.width / static_cast<int>(chars.size());
              int x = 0;
              for (auto c : chars) {
                const auto used = ui::bitmap_glyph_used_width(page, x, y, w, h);
                if (c > 126 && used)
                  font.extra.try_emplace(c, ui::BitmapFont::Glyph{x, top+y, w, h,
                                          7-static_cast<int>(ascent), static_cast<int>(used)+1});
                x += w;
              }
            }
          }
          y += h;
        }
        append(page);
      }
      if (!font.extra.empty()) {
        font.ascii_fraction = .5F;
        ascii = std::move(atlas);
        return;
      }
    }
  }
}
} // namespace facile::app
