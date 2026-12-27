#include "facile/ui/menu.hpp"
#include "../app/src/hotbar_frame.hpp"
#include "../app/src/inventory_layout.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>

namespace {

bool near(float a, float b) { return std::abs(a - b) < 1.0e-6F; }

} // namespace

int main() {
  {
    const facile::app::InventoryLayout player_panel(640, 360, false);
    const facile::app::InventoryLayout table_panel(640, 360, true);
    const auto [grid_x, grid_y] = table_panel.origin(41);
    const auto [result_x, result_y] = table_panel.origin(50);
    const int grid_hit = table_panel.hit(grid_x + 8, grid_y + 8);
    const int result_hit = table_panel.hit(result_x + 8, result_y + 8);
    const int player_hit = player_panel.hit(grid_x + 8, grid_y + 8);
    if (grid_hit != 41 || result_hit != 50 || player_hit == 41) {
      std::cerr << "workbench hit-testing mismatch: " << grid_hit << ", " << result_hit
                << ", " << player_hit << "\n";
      return 1;
    }
  }
  const facile::ui::MainLabels labels{"Singleplayer", "Multiplayer", "Minecraft Realms",
                                      "Options...", "Quit Game", {}, {}, "Friends", "Language",
                                      "Accessibility"};
  const facile::ui::MenuScene scene = facile::ui::build_main_menu(1280, 720, true, -1, {}, labels);
  if (scene.buttons.size() != 8) {
    std::cerr << "expected 8 menu buttons\n";
    return 1;
  }

  const char* expected_labels[8] = {"Singleplayer", "Multiplayer", "Minecraft Realms", "Friends",
                                    "Language", "Accessibility", "Options...", "Quit Game"};
  for (std::size_t i = 0; i < 8; ++i) {
    if (scene.buttons[i].label != expected_labels[i]) {
      std::cerr << "menu button " << i << " has the wrong label\n";
      return 1;
    }
  }
  if (!near(scene.buttons[3].x, 606.0F) || !near(scene.buttons[3].y, 300.0F) ||
      !near(scene.buttons[3].w, 20.0F) || !near(scene.buttons[5].x, 654.0F)) {
    std::cerr << "title icon row geometry mismatch\n";
    return 1;
  }

  // cx = floor(1280/2) = 640; y0 = floor(720/4) + 48 = 228.
  if (!near(scene.buttons[0].x, 540.0F) || !near(scene.buttons[0].y, 228.0F) ||
      !near(scene.buttons[0].w, 200.0F)) {
    std::cerr << "Singleplayer button geometry mismatch\n";
    return 1;
  }
  if (!near(scene.buttons[6].x, 540.0F) || !near(scene.buttons[6].y, 324.0F) ||
      !near(scene.buttons[6].w, 98.0F)) {
    std::cerr << "Options button geometry mismatch\n";
    return 1;
  }
  if (!near(scene.buttons[7].x, 642.0F) || !near(scene.buttons[7].y, 324.0F) ||
      !near(scene.buttons[7].w, 98.0F)) {
    std::cerr << "Quit Game button geometry mismatch\n";
    return 1;
  }

  const facile::ui::MenuScene restricted = facile::ui::build_main_menu(1280, 720, false, -1, {}, labels);
  const bool enabled[8] = {true, false, false, true, true, true, true, true};
  for (std::size_t i = 0; i < 8; ++i) {
    if (restricted.buttons[i].enabled != enabled[i]) {
      std::cerr << "menu button " << i << " has the wrong enabled state\n";
      return 1;
    }
  }

  // Vanilla font/ascii.png is a 16x16 grid indexed by the raw codepoint, so 'S'
  // (83) sits at col 83 % 16 = 3, row 83 / 16 = 5.
  const float s_u0 = 3.0F / 16.0F;
  const float s_v0 = 5.0F / 16.0F;
  bool glyph_found = false;
  for (const facile::ui::MenuQuad& quad : scene.quads) {
    if (quad.texture == facile::ui::MenuTexture::FontAscii && near(quad.u0, s_u0) &&
        near(quad.v0, s_v0)) {
      glyph_found = true;
    }
  }
  if (!glyph_found) {
    std::cerr << "no FontAscii glyph quad for 'S' with u0=3/16, v0=3/16\n";
    return 1;
  }

  if (facile::ui::hit_test(scene, 600.0F, 235.0F) != 1) {
    std::cerr << "hit_test(600, 235) did not select Singleplayer\n";
    return 1;
  }
  if (facile::ui::hit_test(scene, 10.0F, 10.0F) != -1) {
    std::cerr << "hit_test(10, 10) selected a button\n";
    return 1;
  }

  for (const char* key : {"hud/heart/container", "hud/heart/full", "hud/food_empty", "hud/food_full"})
    facile::app::g_sprites.entries.try_emplace(key);
  for (const int height : {241, 360}) {
    facile::ui::MenuScene bar;
    bar.width = 640;
    bar.height = height;
    hud::hotbar_frame(bar, 20, 0);
    int left = 0, right = 0;
    float selection_y = 0;
    for (const auto& quad : bar.quads) {
      if (quad.texture == facile::ui::MenuTexture::Selection) selection_y = quad.y;
      if (quad.texture != facile::ui::MenuTexture::SpriteAtlas) continue;
      if (!near(quad.y, height - 34.0F) || !near(quad.h, 9)) {
        std::cerr << "health or food row misplaced\n";
        return 1;
      }
      if (quad.x < 320) ++left;
      else ++right;
    }
    if (left != 20 || right != 20 || !near(selection_y, height - 23.0F)) {
      std::cerr << "missing status icons or misplaced hotbar selection\n";
      return 1;
    }
  }

  facile::ui::MenuScene creative_bar;
  creative_bar.width = 640;
  creative_bar.height = 360;
  hud::hotbar_frame(creative_bar, 20, 2, false);
  if (creative_bar.quads.size() != 2 ||
      creative_bar.quads[0].texture != facile::ui::MenuTexture::Hotbar ||
      creative_bar.quads[1].texture != facile::ui::MenuTexture::Selection) {
    std::cerr << "creative hotbar should hide health and food while keeping the bar\n";
    return 1;
  }

  std::cout << "ok\n";
  return 0;
}
