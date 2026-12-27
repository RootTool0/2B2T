#pragma once

#include <utility>

namespace facile::app {

struct InventoryLayout {
  float x, y;
  bool workbench;

  InventoryLayout(int width, int height, bool table)
      : x(static_cast<float>(width / 2 - (table ? 142 : 124))),
        y(static_cast<float>(height / 2 - (table ? 70 : 62))), workbench(table) {}

  [[nodiscard]] std::pair<float, float> origin(int slot) const {
    if (workbench && slot >= 41 && slot <= 49)
      return {x + 178 + 18 * ((slot - 41) % 3), y + 22 + 18 * ((slot - 41) / 3)};
    if (workbench && slot == 50) return {x + 250, y + 40};
    if (slot >= 36 && slot < 40)
      return {x + 178 + 18 * ((slot - 36) % 2), y + 22 + 18 * ((slot - 36) / 2)};
    if (slot == 40) return {x + 224, y + 31};
    return {x + 8 + 18 * (slot % 9), y + (slot < 9 ? 95 : 21 + 18 * (slot / 9 - 1))};
  }

  [[nodiscard]] int hit(float mx, float my) const {
    for (int slot = 0; slot < 36; ++slot) if (inside(slot, mx, my)) return slot;
    const int first = workbench ? 41 : 36, last = workbench ? 50 : 40;
    for (int slot = first; slot <= last; ++slot) if (inside(slot, mx, my)) return slot;
    return -1;
  }

private:
  [[nodiscard]] bool inside(int slot, float mx, float my) const {
    const auto [sx, sy] = origin(slot);
    return mx >= sx && mx < sx + 18 && my >= sy && my < sy + 18;
  }
};

} // namespace facile::app
