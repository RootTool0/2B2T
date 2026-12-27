#pragma once

#include "sprite_sheet.hpp"

namespace hud {

inline void hotbar_frame(facile::ui::MenuScene& scene, float health, int selected,
                         bool show_status = true) {
  using facile::app::sprite_quad;
  using facile::ui::MenuTexture;
  const float center = static_cast<float>(scene.width / 2);
  const float selection_y = static_cast<float>(scene.height - 23);
  // Without an XP bar, leave two GUI pixels above the selected slot.
  const float y = selection_y - 2 - 9;
  if (show_status) for (int i = 0; i < 10; ++i) {
    const float x = center - 91 + i * 8;
    sprite_quad(scene, "hud/heart/container", x, y, 9, 9);
    if (health >= static_cast<float>((i + 1) * 2))
      sprite_quad(scene, "hud/heart/full", x, y, 9, 9);
    else if (health >= static_cast<float>(i * 2 + 1))
      sprite_quad(scene, "hud/heart/half", x, y, 9, 9);
    const float fx = center + 91 - 9 - i * 8;
    sprite_quad(scene, "hud/food_empty", fx, y, 9, 9);
    sprite_quad(scene, "hud/food_full", fx, y, 9, 9);
  }
  scene.quads.push_back({MenuTexture::Hotbar, center - 91, selection_y + 1, 182, 22, 0, 0, 1, 1});
  scene.quads.push_back({MenuTexture::Selection, center - 92 + selected * 20, selection_y,
                         24, 23, 0, 0, 1, 1});
}

} // namespace hud
