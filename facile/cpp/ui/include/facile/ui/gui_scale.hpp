#pragma once

#include <array>
#include <cmath>

namespace facile::ui {

// horizon-client-input/src/window.rs: framebuffer pixels, GUI units and window coordinates.
inline int calculate_scale(int width, int height, int max_scale = 0, bool enforce_unicode = false) {
  int scale = 1;
  while (scale != max_scale && scale < width && scale < height &&
         width / (scale + 1) >= 320 && height / (scale + 1) >= 240) {
    ++scale;
  }
  return scale + (enforce_unicode && scale % 2 != 0);
}

inline std::array<int, 2> gui_scaled_size(int width, int height, int scale) {
  const auto scaled = [scale](int n) { return static_cast<int>(std::ceil(double(n) / scale)); };
  return {scaled(width), scaled(height)};
}

inline double scaled_pos(double pos, int gui_size, int screen_size) {
  return pos * gui_size / screen_size;
}

} // namespace facile::ui
