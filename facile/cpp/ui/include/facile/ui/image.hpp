#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace facile::ui {

struct Image {
  int width = 0;
  int height = 0;
  std::vector<std::uint8_t> rgba;  // tightly packed RGBA8, top-to-bottom rows
};

// Six cubemap layers in Vulkan cube order, each vertically flipped as in
// CubeMapTexture's upload path. Accept an extracted menu directory or a resource root.
struct PanoramaFaces {
  std::uint32_t size = 0;
  std::vector<std::uint8_t> rgba;
};

// An optional resource pack overrides individual faces in the base set.
bool load_panorama_faces(const std::filesystem::path& defaults, PanoramaFaces& out,
                         std::string* error = nullptr,
                         const std::filesystem::path& pack = {});

bool load_png(const std::filesystem::path& path, Image& out, std::string* error = nullptr);
[[nodiscard]] inline unsigned bitmap_glyph_used_width(const Image& image, unsigned cell_x,
                                                       unsigned cell_y, unsigned cell_w,
                                                       unsigned cell_h) {
  for (unsigned x = cell_w; x > 0; --x) {
    for (unsigned y = 0; y < cell_h; ++y) {
      const auto px = cell_x + x - 1, py = cell_y + y;
      if (px < static_cast<unsigned>(image.width) && py < static_cast<unsigned>(image.height) &&
          image.rgba[(static_cast<std::size_t>(py) * image.width + px) * 4 + 3] != 0) return x;
    }
  }
  return 0;
}
// Save tightly packed RGBA8 as a PNG (no filtering, stored DEFLATE).
bool save_png(const std::filesystem::path& path, const Image& image, std::string* error = nullptr);

} // namespace facile::ui
