#include "facile/ui/image.hpp"

#include <array>

#define STB_IMAGE_IMPLEMENTATION
#include "../../third_party/stb_image.h"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <utility>

namespace facile::ui {
namespace {

bool fail(Image& out, std::string* error, std::string message) {
  out = Image{};
  if (error != nullptr) *error = std::move(message);
  return false;
}

std::string describe_error(const char* reason) {
  return reason != nullptr ? reason : "unknown stb_image error";
}

} // namespace

bool load_png(const std::filesystem::path& path, Image& out, std::string* error) {
  std::FILE* raw_file = nullptr;
#if defined(_WIN32)
  const errno_t open_errno = _wfopen_s(&raw_file, path.c_str(), L"rb");
#else
  raw_file = std::fopen(path.c_str(), "rb");
  const int open_errno = raw_file == nullptr ? errno : 0;
#endif
  if (raw_file == nullptr) {
#if defined(_WIN32)
    char message[128] = {};
    strerror_s(message, sizeof(message), open_errno);
    const std::string reason = message;
#else
    const std::string reason = std::strerror(open_errno);
#endif
    return fail(out, error, "failed to open PNG '" + path.string() + "': " + reason);
  }
  std::unique_ptr<std::FILE, decltype(&std::fclose)> file(raw_file, &std::fclose);

  int width = 0;
  int height = 0;
  int channels = 0;
  std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
      stbi_load_from_file(file.get(), &width, &height, &channels, 4), &stbi_image_free);
  if (!pixels) {
    return fail(out, error, "failed to decode PNG '" + path.string() + "': " + describe_error(stbi_failure_reason()));
  }

  constexpr std::size_t bytes_per_pixel = 4U;
  const auto w = static_cast<std::size_t>(width);
  const auto h = static_cast<std::size_t>(height);
  if (width <= 0 || height <= 0 || w > std::numeric_limits<std::size_t>::max() / bytes_per_pixel / h) {
    return fail(out, error, "failed to decode PNG '" + path.string() + "': invalid image dimensions");
  }
  const std::size_t image_bytes = w * h * bytes_per_pixel;

  out.width = width;
  out.height = height;
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(pixels.get());
  out.rgba.assign(bytes, bytes + image_bytes);
  return true;
}

} // namespace facile::ui

namespace facile::ui {

namespace {

// gfx/panorama.rs::load_face retries read and decode failures. Check the size
// only after choosing a layer so a malformed cube is rejected as a whole.
bool load_face(const std::filesystem::path& pack, const std::filesystem::path& defaults,
               int face, Image& image, std::filesystem::path& path, std::string* error) {
  const auto suffix = std::to_string(face) + ".png";
  const auto background = std::filesystem::path("assets/minecraft/textures/gui/title/background");
  std::string failures;
  const auto try_file = [&](const std::filesystem::path& candidate) {
    path = candidate;
    std::string reason;
    if (load_png(path, image, &reason)) return true;
    if (!failures.empty()) failures += "; ";
    failures += reason;
    return false;
  };
  const auto name = "panorama_" + suffix;
  if (!pack.empty() && try_file(pack / background / name)) return true;
  if (try_file(defaults / ("panorama" + suffix))) return true;
  if (defaults != pack && try_file(defaults / background / name)) return true;
  if (error) *error = std::move(failures);
  return false;
}

} // namespace

bool load_panorama_faces(const std::filesystem::path& defaults, PanoramaFaces& out,
                         std::string* error, const std::filesystem::path& pack) {
  constexpr std::array<int, 6> order{1, 3, 5, 4, 0, 2};
  PanoramaFaces result;
  for (const int face : order) {
    Image image;
    std::filesystem::path path;
    if (!load_face(pack, defaults, face, image, path, error)) return false;
    if (image.width <= 0 || image.width != image.height ||
        (result.size && result.size != static_cast<std::uint32_t>(image.width))) {
      if (error) *error = "panorama faces must be equally sized squares: " + path.string();
      return false;
    }
    if (!result.size) {
      if (image.rgba.size() > result.rgba.max_size() / order.size()) {
        if (error) *error = "panorama exceeds the image size limit";
        return false;
      }
      result.rgba.reserve(image.rgba.size() * order.size());
      result.size = static_cast<std::uint32_t>(image.width);
    }
    const auto row = static_cast<std::size_t>(image.width) * 4;
    for (int y = image.height - 1; y >= 0; --y) {
      const auto begin = image.rgba.begin() + static_cast<std::ptrdiff_t>(y) * row;
      result.rgba.insert(result.rgba.end(), begin, begin + row);
    }
  }
  out = std::move(result);
  return true;
}
namespace {
constexpr auto kCrcTable = [] {
  std::array<std::uint32_t, 256> table{};
  for (std::uint32_t i = 0; i < table.size(); ++i) {
    auto crc = i;
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
    table[i] = crc;
  }
  return table;
}();
std::uint32_t crc32(const std::uint8_t* data, std::size_t len) {
  std::uint32_t crc = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < len; ++i) crc = kCrcTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}
std::uint32_t adler32(const std::uint8_t* data, std::size_t len) {
  std::uint32_t a = 1, b = 0;
  constexpr std::uint32_t MOD = 65521;
  for (std::size_t i = 0; i < len; ++i) { a = (a + data[i]) % MOD; b = (b + a) % MOD; }
  return (b << 16) | a;
}
void put_be32(std::vector<std::uint8_t>& out, std::uint32_t v) {
  out.push_back(static_cast<std::uint8_t>(v >> 24)); out.push_back(static_cast<std::uint8_t>(v >> 16));
  out.push_back(static_cast<std::uint8_t>(v >> 8)); out.push_back(static_cast<std::uint8_t>(v));
}
void chunk(std::vector<std::uint8_t>& out, const char type[4], const std::vector<std::uint8_t>& data) {
  put_be32(out, static_cast<std::uint32_t>(data.size()));
  const std::size_t type_pos = out.size(); out.insert(out.end(), type, type + 4); out.insert(out.end(), data.begin(), data.end());
  put_be32(out, crc32(out.data() + type_pos, out.size() - type_pos));
}
std::vector<std::uint8_t> zlib_stored(const std::vector<std::uint8_t>& raw) {
  std::vector<std::uint8_t> out; out.push_back(0x78); out.push_back(0x01);
  std::size_t pos = 0;
  do {
    const std::size_t block = std::min<std::size_t>(raw.size() - pos, 65535);
    const bool last = pos + block >= raw.size();
    out.push_back(last ? 1 : 0);
    const std::uint16_t len = static_cast<std::uint16_t>(block);
    out.push_back(static_cast<std::uint8_t>(len & 0xFF)); out.push_back(static_cast<std::uint8_t>(len >> 8));
    const std::uint16_t nlen = static_cast<std::uint16_t>(~len); out.push_back(static_cast<std::uint8_t>(nlen & 0xFF)); out.push_back(static_cast<std::uint8_t>(nlen >> 8));
    out.insert(out.end(), raw.begin() + pos, raw.begin() + pos + block); pos += block;
  } while (pos < raw.size());
  put_be32(out, adler32(raw.data(), raw.size())); return out;
}
} // namespace

bool save_png(const std::filesystem::path& path, const Image& image, std::string* error) {
  if (image.width < 0 || image.height < 0 ||
      image.rgba.size() != static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4) {
    if (error) *error = "RGBA buffer size does not match width*height*4";
    return false;
  }
  std::vector<std::uint8_t> raw; raw.reserve(static_cast<std::size_t>(image.height) * (1 + image.width * 4));
  const std::size_t stride = static_cast<std::size_t>(image.width) * 4;
  for (int y = 0; y < image.height; ++y) { raw.push_back(0); raw.insert(raw.end(), image.rgba.begin() + y * stride, image.rgba.begin() + (y + 1) * stride); }
  std::vector<std::uint8_t> png{0x89,'P','N','G',0x0D,0x0A,0x1A,0x0A};
  { std::vector<std::uint8_t> ihdr; put_be32(ihdr, static_cast<std::uint32_t>(image.width)); put_be32(ihdr, static_cast<std::uint32_t>(image.height));
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0); chunk(png, "IHDR", ihdr); }
  chunk(png, "IDAT", zlib_stored(raw)); chunk(png, "IEND", {});
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) { if (error) *error = "could not open " + path.string(); return false; }
  out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  if (!out) { if (error) *error = "write failed"; return false; }
  return true;
}

} // namespace facile::ui
