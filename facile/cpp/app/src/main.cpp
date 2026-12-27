#include "facile/core/nbt.hpp"
#include "facile/core/version.hpp"
#include "facile/renderer/draw_list.hpp"
#include "facile/renderer/fog.hpp"
#include "facile/renderer/player.hpp"
#include "facile/renderer/renderer.hpp"
#include "facile/server/server.hpp"
#include "facile/ui/gui_scale.hpp"
#include "facile/ui/image.hpp"
#include "facile/ui/menu.hpp"
#include "world_assets.hpp"
#include "facile/world/block_ids.hpp"
#include "language.hpp"
#include "menu_font.hpp"
#include "inventory_layout.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numbers>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
namespace {
struct Arguments {
  std::int64_t seed = 1;
  std::uint64_t ticks = 0;
  std::size_t workers = 0;
  std::int32_t view_distance = 2;
  int width = 1280;
  int height = 720;
  bool offscreen = false;
  std::filesystem::path screenshot;
  bool play = false;
  bool language_screen = false;
  std::filesystem::path assets = ".local/facile/26.3/menu";
  std::filesystem::path resources;
  std::filesystem::path panorama_root;
  std::filesystem::path worldgen_density;
  std::filesystem::path worldgen_data;
};
[[nodiscard]] std::int64_t parse_i64(std::string_view text, std::int64_t fallback) {
  try {
    return std::stoll(std::string(text));
  } catch (...) {
    return fallback;
  }
}
[[nodiscard]] Arguments parse_arguments(int argc, char** argv) {
  Arguments args;
  for (int i = 1; i < argc; ++i) {
    const std::string_view key(argv[i]);
    auto next = [&]() -> std::string_view {
      return i + 1 < argc ? std::string_view(argv[++i]) : std::string_view{};
    };
    if (key == "--seed")
      args.seed = parse_i64(next(), args.seed);
    else if (key == "--ticks")
      args.ticks = static_cast<std::uint64_t>(parse_i64(next(), 0));
    else if (key == "--workers")
      args.workers = static_cast<std::size_t>(parse_i64(next(), 0));
    else if (key == "--view-distance")
      args.view_distance = static_cast<std::int32_t>(parse_i64(next(), 2));
    else if (key == "--width")
      args.width = static_cast<int>(parse_i64(next(), 1280));
    else if (key == "--height")
      args.height = static_cast<int>(parse_i64(next(), 720));
    else if (key == "--assets")
      args.assets = std::string(next());
    else if (key == "--resources")
      args.resources = std::string(next());
    else if (key == "--panorama-root")
      args.panorama_root = std::string(next());
    else if (key == "--worldgen-density")
      args.worldgen_density = std::string(next());
    else if (key == "--worldgen-data")
      args.worldgen_data = std::string(next());
    else if (key == "--language-screen")
      args.language_screen = true;
    else if (key == "--play")
      args.play = true;
    else if (key == "--screenshot")
      args.screenshot = std::string(next());
    else if (key == "--offscreen")
      args.offscreen = true;
    else if (key == "--help") {
      std::cout << "usage: facile_app [--seed N] [--ticks N] [--workers N] [--view-distance N]"
                   " [--width N] [--height N] [--assets DIR] [--resources DIR] [--panorama-root DIR] [--play] "
                   "[--worldgen-density FILE] [--worldgen-data DIR] [--offscreen] "
                   "[--language-screen] [--screenshot FILE]\n";
    }
  }
  return args;
}
constexpr std::array kFrameLimits{30, 60, 120, 144, 240, 0};
struct FacileOptions {
  float fov_degrees = 70.0F;
  float mouse_sensitivity = 0.0025F;
  float panorama_speed = 1.0F;
  static constexpr std::array defaults{SDL_SCANCODE_W, SDL_SCANCODE_S,     SDL_SCANCODE_D,
                                       SDL_SCANCODE_A, SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL};
  std::array<SDL_Scancode, 6> keys = defaults;
  int gui = 0;
  bool invert_x = false, invert_y = false, fullscreen = false, toggle_sprint = false;
  bool skip_warning = false;
  std::string language = "en_us";
  std::map<std::string, int> preferences;
  int preference(const char* key, int fallback = 0) const {
    auto it = preferences.find(key);
    return it == preferences.end() ? fallback : it->second;
  }
  int menu_blur() const { return std::clamp(preference("menuBlur", 5), 0, 10); }
  std::string last_server;
  int max_fps = 144;
  bool vsync = true;
};
[[nodiscard]] std::filesystem::path options_path() { return "facile_options.txt"; }
FacileOptions load_options() {
  FacileOptions out;
  std::ifstream in(options_path());
  if (!in)
    return out;
  std::string line;
  while (std::getline(in, line)) {
    const auto eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    try {
      if (key.starts_with("option.") && key.size() < 80)
        out.preferences[key.substr(7)] = std::stoi(value);
      else if (key == "guiScale")
        out.gui = std::clamp(std::stoi(value), 0, 64);
      else if (key == "invertX")
        out.invert_x = value == "1";
      else if (key == "invertY")
        out.invert_y = value == "1";
      else if (key == "fullscreen")
        out.fullscreen = value == "1";
      else if (key == "toggleSprint")
        out.toggle_sprint = value == "1";
      else if (key == "skipMultiplayerWarning")
        out.skip_warning = value == "1";
      else if (key == "language")
        out.language = value;
      else if (key == "lastServer")
        out.last_server = value.substr(0, 255);
      else if (key.size() == 4 && key.starts_with("key") && key[3] >= '0' && key[3] <= '5') {
        int code = std::stoi(value);
        if (code >= 0 && code < SDL_SCANCODE_COUNT)
          out.keys[key[3] - '0'] = static_cast<SDL_Scancode>(code);
      } else if (key == "panoramaScrollSpeed") {
        std::size_t parsed = 0;
        const float speed = std::stof(value, &parsed);
        if (std::isfinite(speed) && value.find_first_not_of(" \t\r", parsed) == std::string::npos)
          out.panorama_speed = std::clamp(speed, 0.0F, 1.0F);
      } else if (key == "fov_degrees" || key == "mouse_sensitivity") {
        std::size_t end = 0;
        const float number = std::stof(value, &end);
        if (!std::isfinite(number) || value.find_first_not_of(" \t\r", end) != std::string::npos)
          continue;
        if (key == "fov_degrees")
          out.fov_degrees = std::clamp(number, 30.0F, 110.0F);
        else
          out.mouse_sensitivity = std::clamp(number, 0.0005F, 0.01F);
      } else if (key == "max_fps") {
        std::size_t end = 0;
        const int fps = std::stoi(value, &end);
        if (value.find_first_not_of(" \t\r", end) == std::string::npos &&
            std::find(kFrameLimits.begin(), kFrameLimits.end(), fps) != kFrameLimits.end())
          out.max_fps = fps;
      } else if (key == "vsync") {
        if (value == "1" || value == "true")
          out.vsync = true;
        if (value == "0" || value == "false")
          out.vsync = false;
      }
    } catch (...) {
    }
  }
  return out;
}
void save_options(const FacileOptions& options) {
  auto temporary = std::filesystem::path(options_path());
  temporary += ".tmp";
  std::ofstream out(temporary, std::ios::trunc);
  if (!out) {
    SDL_Log("Cannot create temporary options file");
    return;
  }
  for (const auto& [key, value] : options.preferences)
    out << "option." << key << "=" << value << "\n";
  out << "guiScale=" << options.gui << "\ninvertX=" << options.invert_x
      << "\ninvertY=" << options.invert_y << "\nfullscreen=" << options.fullscreen
      << "\ntoggleSprint=" << options.toggle_sprint
      << "\nskipMultiplayerWarning=" << options.skip_warning
      << "\nlanguage=" << options.language
      << "\nlastServer=" << options.last_server << "\n";
  for (std::size_t i = 0; i < options.keys.size(); ++i)
    out << "key" << i << "=" << static_cast<int>(options.keys[i]) << "\n";
  out << "fov_degrees=" << options.fov_degrees << "\n";
  out << "mouse_sensitivity=" << options.mouse_sensitivity << "\n";
  out << "panoramaScrollSpeed=" << options.panorama_speed << "\n";
  out << "max_fps=" << options.max_fps << "\n";
  out << "vsync=" << (options.vsync ? 1 : 0) << "\n";
  out.close();
  std::error_code ec;
  if (out)
    std::filesystem::rename(temporary, options_path(), ec);
  if (!out || ec)
    SDL_Log("Unable to replace options file");
}
[[nodiscard]] std::uint32_t texture_slot(facile::ui::MenuTexture texture) {
  using facile::ui::MenuTexture;
  switch (texture) {
  case MenuTexture::White:
    return 0;
  case MenuTexture::PanoramaOverlay:
    return 2;
  case MenuTexture::Logo:
    return 3;
  case MenuTexture::Edition:
    return 4;
  case MenuTexture::Button:
    return 5;
  case MenuTexture::ButtonHighlighted:
    return 6;
  case MenuTexture::Crosshair:
    return 8;
  case MenuTexture::Hotbar:
    return 9;
  case MenuTexture::Selection:
    return 10;
  case MenuTexture::BlockModel:
    return facile::renderer::block_item::kBlockSlot;
  case MenuTexture::SpriteAtlas:
    return facile::renderer::block_item::kSpriteSlot;
  case MenuTexture::FontAscii:
    return 7;
  }
  return 0;
}
bool load_menu_textures(facile::renderer::Renderer& renderer, facile::ui::BitmapFont& font,
                        const std::filesystem::path& assets,
                        const std::filesystem::path& resources,
                        const std::filesystem::path& panorama_root, bool title,
                        std::string& error) {
  const std::uint8_t white[4] = {255, 255, 255, 255};
  if (!renderer.upload_rgba_texture(0, white, 1, 1)) {
    error = "failed to upload the white UI texture";
    return false;
  }
  facile::app::load_title_sprites(assets, resources);
  if (!renderer.upload_rgba_texture(facile::renderer::block_item::kSpriteSlot,
                                    facile::app::g_sprites.atlas.rgba.data(),
                                    static_cast<std::uint32_t>(facile::app::g_sprites.atlas.width),
                                    static_cast<std::uint32_t>(facile::app::g_sprites.atlas.height))) {
    error = "failed to upload menu sprite atlas";
    return false;
  }
  struct Spec {
    std::uint32_t slot;
    const char* file;
    bool required;
  };
  if (title) {
    facile::ui::PanoramaFaces cube;
    if (!facile::ui::load_panorama_faces(assets, cube, &error, panorama_root)) {
      std::cerr << "title panorama unavailable: " << error << '\n';
      error.clear();
      cube.size = 1;
      for (int i = 0; i < 6; ++i)
        cube.rgba.insert(cube.rgba.end(), {96, 110, 111, 255});
    }
    if (!renderer.upload_panorama(cube.size, cube.rgba)) {
      error = "failed to upload title cubemap";
      return false;
    }
    std::clog << "panorama: 6 x " << cube.size << 'x' << cube.size << std::endl;
  }
  const std::array<Spec, 9> specs{{
      {texture_slot(facile::ui::MenuTexture::Crosshair), "crosshair.png", false},
      {texture_slot(facile::ui::MenuTexture::Hotbar), "hotbar.png", false},
      {texture_slot(facile::ui::MenuTexture::Selection), "hotbar_selection.png", false},
      {texture_slot(facile::ui::MenuTexture::PanoramaOverlay), "panorama_overlay.png", false},
      {texture_slot(facile::ui::MenuTexture::Logo), "logo.png", true},
      {texture_slot(facile::ui::MenuTexture::Edition), "edition.png", true},
      {texture_slot(facile::ui::MenuTexture::Button), "button.png", true},
      {texture_slot(facile::ui::MenuTexture::ButtonHighlighted), "button_highlighted.png", true},
      {texture_slot(facile::ui::MenuTexture::FontAscii), "font_ascii.png", true},
  }};
  for (const Spec& spec : specs) {
    if (!title && spec.slot >= 2 && spec.slot <= 4)
      continue;
    facile::ui::Image image;
    const auto path = assets / spec.file;
    if (!facile::ui::load_png(path, image, &error)) {
      if (spec.required)
        return false;
      error.clear();
      continue;
    }
    if (spec.slot == texture_slot(facile::ui::MenuTexture::FontAscii) && !font.load_ascii(image)) {
      error = "invalid ASCII font atlas dimensions";
      return false;
    }
    if (spec.slot == texture_slot(facile::ui::MenuTexture::FontAscii))
      facile::app::add_font_pages(font, image, {resources, assets});
    if (!renderer.upload_rgba_texture(spec.slot, image.rgba.data(),
                                      static_cast<std::uint32_t>(image.width),
                                      static_cast<std::uint32_t>(image.height))) {
      error = "failed to upload UI texture '" + std::string(spec.file) + "'";
      return false;
    }
  }
  return true;
}
using facile::renderer::block_item::Model;
Model block_model(facile::world::BlockStateId block) {
  switch (block) {
  case facile::world::kGrassState: return Model::Grass;
  case facile::world::kDirtState: return Model::Dirt;
  case facile::world::kStoneState: return Model::Stone;
  case facile::world::kOakLogXState:
  case facile::world::kOakLogZState:
  case facile::world::kOakLogState: return Model::Wood;
  case facile::world::kOakLeavesState: return Model::Leaves;
  case facile::world::kOakPlanksState: return Model::Planks;
  case facile::world::kCraftingTableState: return Model::CraftingTable;
  case facile::world::kCoalOreState: return Model::CoalOre;
  case facile::world::kIronOreState: return Model::IronOre;
  case facile::world::kCobblestoneState: return Model::Cobblestone;
  case facile::server::kWoodenPickaxeItem: return Model::WoodenPickaxe;
  case facile::server::kWoodenAxeItem: return Model::WoodenAxe;
  case facile::server::kWoodenShovelItem: return Model::WoodenShovel;
  case facile::server::kWoodenSwordItem: return Model::WoodenSword;
  case facile::server::kStonePickaxeItem: return Model::StonePickaxe;
  case facile::server::kStoneAxeItem: return Model::StoneAxe;
  case facile::server::kStoneShovelItem: return Model::StoneShovel;
  case facile::server::kStoneSwordItem: return Model::StoneSword;
  default: return Model::Empty;
  }
}

struct Hand {
  using Clock = std::chrono::steady_clock;
  Model held = Model::Empty;
  Clock::time_point swing_start{}, last_frame{};
  float lowered = 0;

  float swing(Clock::time_point now) const {
    const float progress = std::chrono::duration<float>(now - swing_start).count() / .3F;
    return progress < 1 ? progress : 0;
  }

  void update(Model selected, Clock::time_point now) {
    if (last_frame == Clock::time_point{}) held = selected;
    const float dt = std::chrono::duration<float>(now - last_frame).count();
    last_frame = now;
    if (held != selected) {
      lowered = std::min(1.F, lowered + dt * 8);
      if (lowered >= 1) held = selected;
    } else {
      lowered = std::max(0.F, lowered - dt * 8);
    }
  }
};

[[nodiscard]] facile::renderer::UiDrawList build_ui_draw_list(const facile::ui::MenuScene& scene,
                                                             facile::renderer::UiDrawList list = {}) {
  const float w = static_cast<float>(std::max(1, scene.width));
  const float h = static_cast<float>(std::max(1, scene.height));
  list.gui_height = scene.height;
  list.gui_width = scene.width;
  list.list_width = scene.list_width;
  list.list_gap = scene.list_gap;
  list.list_top = scene.list_top;
  list.list_bottom = scene.list_bottom;
  list.background_vertices = list.vertices.size();
  list.vertices.reserve(list.vertices.size() + scene.quads.size() * 6);
  for (const auto& q : scene.quads) {
    if (q.texture == facile::ui::MenuTexture::BlockModel) {
      const auto item_name = facile::server::item_path(q.block);
      const auto* item = item_name.empty() ? nullptr : facile::app::g_sprites.find(
          "item/" + std::string(item_name));
      if (item) {
        const auto& uv = item->uv;
        const auto vertex = [&](float x, float y, float u, float v) {
          return facile::renderer::UiVertex{{x / w * 2 - 1, y / h * 2 - 1}, {u, v}, {1, 1, 1, 1}};
        };
        list.quad(facile::renderer::block_item::kSpriteSlot,
                  vertex(q.x - 8, q.y - 8, uv[0], uv[1]),
                  vertex(q.x - 8, q.y + 8, uv[0], uv[3]),
                  vertex(q.x + 8, q.y - 8, uv[2], uv[1]),
                  vertex(q.x + 8, q.y + 8, uv[2], uv[3]));
      } else {
        facile::renderer::block_item::inventory(list, block_model(q.block), q.x, q.y, w, h);
      }
      continue;
    }
    const float x0 = q.x / w * 2.0F - 1.0F;
    const float y0 = q.y / h * 2.0F - 1.0F;
    const float x1 = (q.x + q.w) / w * 2.0F - 1.0F;
    const float y1 = (q.y + q.h) / h * 2.0F - 1.0F;
    const auto vertex = [&](float x, float y, float u, float v) {
      if (q.rotation_degrees != 0.0F) {
        const float angle = q.rotation_degrees * std::numbers::pi_v<float> / 180.0F;
        const float cs = std::cos(angle), sn = std::sin(angle);
        const float px = (x + 1.0F) * w * 0.5F - q.pivot_x;
        const float py = (y + 1.0F) * h * 0.5F - q.pivot_y;
        const float rx = q.pivot_x + px * cs - py * sn;
        const float ry = q.pivot_y + px * sn + py * cs;
        x = rx / w * 2.0F - 1.0F;
        y = ry / h * 2.0F - 1.0F;
      }
      return facile::renderer::UiVertex{{x, y}, {u, v}, {q.r, q.g, q.b, q.a}};
    };
    const auto tl = vertex(x0, y0, q.u0, q.v0);
    const auto bl = vertex(x0, y1, q.u0, q.v1);
    const auto tr = vertex(x1, y0, q.u1, q.v0);
    const auto br = vertex(x1, y1, q.u1, q.v1);
    list.quad(texture_slot(q.texture), tl, bl, tr, br);
  }
  return list;
}
// Pace against a fixed timeline so a late wake does not accumulate drift.
// Work and presentation count towards the period. Discard missed deadlines.
class FramePacer {
  using Clock = std::chrono::steady_clock;
  Clock::time_point deadline_{};
  int previous_fps_ = 0;

public:
  void begin(SDL_Window* window, int max_fps) {
    const auto flags = SDL_GetWindowFlags(window);
    const int fps = (flags & SDL_WINDOW_MINIMIZED) ? 5
                    : (flags & SDL_WINDOW_INPUT_FOCUS)
                        ? max_fps
                        : (max_fps == 0 ? 15 : std::min(max_fps, 15));
    const auto now = Clock::now();
    if (fps <= 0 || fps != previous_fps_) {
      previous_fps_ = fps;
      deadline_ = now;
      return;
    }
    const auto period =
        std::chrono::duration_cast<Clock::duration>(std::chrono::nanoseconds(1'000'000'000 / fps));
    deadline_ += period;
    if (now < deadline_) {
      const auto wait = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline_ - now);
      if (flags & SDL_WINDOW_INPUT_FOCUS)
        SDL_DelayPrecise(static_cast<Uint64>(wait.count()));
      else
        SDL_DelayNS(static_cast<Uint64>(wait.count()));
    } else if (now - deadline_ >= period) {
      deadline_ = now;
    }
  }
};
#include "menu_controller.hpp"
#include "world_hud.hpp"

facile::ui::PauseLabels pause_labels() {
  return {MenuController::tr("menu.paused"), MenuController::tr("menu.returnToGame"),
          MenuController::tr("gui.advancements"), MenuController::tr("gui.stats"),
          MenuController::tr("menu.options"), MenuController::tr("options.worldOptions.button"),
          MenuController::tr("menu.returnToMenu")};
}

std::string title_splash(const Arguments& args) {
  const auto local = args.assets / "texts" / "splashes.txt";
  const auto resource = args.resources / "assets/minecraft/texts/splashes.txt";
  std::ifstream in(std::filesystem::exists(local) ? local : resource, std::ios::binary);
  std::vector<std::string> choices;
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty() && line.front() != '#') choices.push_back(line);
  }
  if (choices.empty()) return {};
  std::mt19937 random(std::random_device{}());
  return choices[std::uniform_int_distribution<std::size_t>(0, choices.size() - 1)(random)];
}

facile::ui::MainLabels main_labels(const std::string& splash, float splash_pulse) {
  facile::ui::MainLabels labels{
      MenuController::tr("menu.singleplayer"), MenuController::tr("menu.multiplayer"),
      MenuController::tr("menu.online"), MenuController::tr("menu.options"),
      MenuController::tr("menu.quit"),
      MenuController::tr("title.versionLine") + " " +
          std::string(facile::core::kGameVersion),
      MenuController::tr("title.attribution")};
  labels.friends = MenuController::tr("gui.friends.open");
  labels.language = MenuController::tr("options.language");
  labels.accessibility = MenuController::tr("options.accessibility");
  labels.splash = splash;
  labels.splash_pulse = splash_pulse;
  const char* names[] = {"friends/friends", "icon/language", "icon/accessibility"};
  for (int i = 0; i < 3; ++i) {
    if (const auto* sprite = facile::app::g_sprites.find(names[i])) {
      const auto& uv = sprite->uv;
      labels.icon_sprites[i] = {facile::ui::MenuTexture::SpriteAtlas, 0, 0,
                                static_cast<float>(sprite->w), static_cast<float>(sprite->h),
                                uv[0], uv[1], uv[2], uv[3]};
    }
  }
  return labels;
}

facile::ui::MenuScene pause_scene(int w, int h, int hovered, const facile::ui::BitmapFont& font) {
  auto scene = facile::ui::build_pause_menu(w, h, hovered, font, pause_labels());
  const char* icons[4] = {"pause_menu/bug", "pause_menu/social_interactions", "friends/friends",
                          "pause_menu/player_reporting"};
  for (int i = 0; i < 4; ++i) {
    const auto* e = facile::app::g_sprites.find(icons[i]);
    if (!e) continue;
    for (const auto& b : scene.buttons) {
      if (b.id != 6 + i) continue;
      const float scale = std::min(15.0F / e->w, 15.0F / e->h);
      const float iw = e->w * scale, ih = e->h * scale;
      scene.quads.push_back({facile::ui::MenuTexture::SpriteAtlas,
                             std::floor(b.x + (b.w - iw) / 2), std::floor(b.y + (b.h - ih) / 2), iw, ih,
                             e->uv[0], e->uv[1], e->uv[2], e->uv[3]});
    }
  }
  return scene;
}

std::optional<std::array<float, 4>> held_sprite_uv(facile::world::BlockStateId block) {
  if (!facile::server::is_item(block)) return std::nullopt;
  const auto* e = facile::app::g_sprites.find(
      "item/" + std::string(facile::server::item_path(block)));
  return e ? std::optional(e->uv) : std::nullopt;
}

struct WorldInput {
  std::vector<facile::server::Interaction> actions;
  bool toggle_inventory = false;
  bool resized = false;
  bool quit = false;
  bool escape_pressed = false;
  bool click_to_capture = false;
  bool pointer_moved = false;
  std::vector<SDL_KeyboardEvent> menu_keys;
  bool focus_lost = false;
  bool focus_gained = false;
  bool f3_pressed = false;
  int perspective_changes = 0;
  float mouse_dx = 0.0F;
  float mouse_dy = 0.0F;
};
WorldInput pump_world_events(bool captured, MenuController& menu, bool inventory, bool paused,
                             const hud::Panel& panel, float sx, float sy) {
  using facile::server::Action;
  WorldInput out;
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    if (paused && menu.page() != MenuController::Title && menu.edit(event, menu.pause_focus))
      continue;
    if (!captured && event.type == SDL_EVENT_MOUSE_MOTION &&
        (event.motion.xrel != 0.F || event.motion.yrel != 0.F))
      out.pointer_moved = true;
    if (event.type == SDL_EVENT_QUIT) {
      out.quit = true;
    } else if (event.type == SDL_EVENT_WINDOW_RESIZED ||
               event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
      out.resized = true;
    } else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
      out.focus_lost = true;
    } else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
      out.focus_gained = true;
    } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE &&
               !event.key.repeat) {
      if (inventory) out.toggle_inventory = true;
      else out.escape_pressed = true;
    } else if (event.type == SDL_EVENT_KEY_DOWN && (captured || inventory) && !event.key.repeat &&
               event.key.scancode == SDL_SCANCODE_E) {
      out.toggle_inventory = true;
    } else if (out.toggle_inventory && (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                                         event.type == SDL_EVENT_MOUSE_MOTION)) {
      continue;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && (captured || inventory) &&
               event.key.scancode >= SDL_SCANCODE_1 && event.key.scancode <= SDL_SCANCODE_9) {
      const int slot = event.key.scancode - SDL_SCANCODE_1;
      if (inventory) {
        float x, y;
        SDL_GetMouseState(&x, &y);
        out.actions.push_back({Action::Swap, panel.hit(x*sx, y*sy), slot});
      } else out.actions.push_back({Action::Select, slot});
    } else if (event.type == SDL_EVENT_MOUSE_WHEEL && captured && event.wheel.y != 0) {
      const int sign = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
      out.actions.push_back({Action::Scroll, sign * (event.wheel.y > 0 ? 1 : -1)});
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && (captured || inventory) &&
               (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT)) {
      const bool right = event.button.button == SDL_BUTTON_RIGHT;
      if (inventory) {
        const int slot = panel.hit(event.button.x*sx, event.button.y*sy);
        const bool quick = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        if (slot >= 0) out.actions.push_back({quick ? Action::QuickMove : right ? Action::Split : Action::Click, slot});
      } else out.actions.push_back({right ? Action::Place : Action::Break});
    } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F3 && !event.key.repeat) {
      out.f3_pressed = true;
    } else if (event.type == SDL_EVENT_KEY_DOWN && captured && event.key.key == SDLK_F5 && !event.key.repeat) {
      ++out.perspective_changes;
    } else if (event.type == SDL_EVENT_KEY_DOWN && !captured) {
      out.menu_keys.push_back(event.key);
    } else if (event.type == SDL_EVENT_MOUSE_MOTION && captured) {
      out.mouse_dx += static_cast<float>(event.motion.xrel);
      out.mouse_dy += static_cast<float>(event.motion.yrel);
    } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && !captured &&
               event.button.button == SDL_BUTTON_LEFT) {
      out.click_to_capture = true;
    }
  }
  return out;
}
} // namespace
int main(int argc, char** argv) try {
  Arguments args = parse_arguments(argc, argv);
  if (args.worldgen_data.empty()) {
    for (const auto& root : {args.resources, args.assets}) {
      const auto worldgen = root / "data/minecraft/worldgen";
      if (!root.empty() && (std::filesystem::is_regular_file(worldgen / "biome/plains.json") ||
                            std::filesystem::is_regular_file(worldgen / "placed_feature/oak.json"))) {
        args.worldgen_data = root / "data";
        break;
      }
    }
  }
  if (args.offscreen) {
    facile::server::IntegratedServer::Config config;
    config.seed = args.seed;
    config.density_resource = args.worldgen_density;
    config.worldgen_data = args.worldgen_data;
    config.max_ticks = args.ticks;
    config.worker_threads = args.workers;
    config.view_distance = args.view_distance;
    config.tick_interval = std::chrono::milliseconds(1);
    facile::server::IntegratedServer server(config);
    server.start();
    while (server.running())
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    server.stop();
    const auto stats = server.stats();
    std::cout << facile::core::version_string() << "\n"
              << "ticks=" << stats.ticks_executed << " jobs=" << stats.jobs_submitted
              << " snapshots=" << server.snapshots().generation() << "\n";
    return 0;
  }
  facile::renderer::Renderer::Config render_config;
  render_config.width = args.width;
  render_config.height = args.height;
  FacileOptions options = load_options();
  render_config.vsync = options.vsync;
  facile::renderer::Renderer renderer(render_config);
  if (!renderer.init()) {
    std::cerr << "renderer initialization failed\n";
    return 2;
  }
  facile::ui::BitmapFont menu_font;
  float& fov_degrees = options.fov_degrees;
  float& mouse_sensitivity = options.mouse_sensitivity;
  bool render_failed = false;
  if (options.fullscreen && !SDL_SetWindowFullscreen(renderer.window(), true))
    options.fullscreen = false;
  MenuController menu(options, renderer.window(), menu_font);
  MenuController::languages.load({args.resources, args.assets}, options.language);
  if (args.language_screen && !args.play && !args.ticks) {
    menu.push(MenuController::Options);
    menu.push(MenuController::Language);
  }
  const char* auto_menu_screen = SDL_getenv("FACILE_MENU_SCREEN");
  if (auto_menu_screen && !args.play && !args.ticks) {
    const std::string_view s(auto_menu_screen);
    if (s == "singleplayer") menu.push(MenuController::Singleplayer);
    else if (s == "create") menu.push(MenuController::CreateWorld);
    else if (s == "create-world") { menu.push(MenuController::CreateWorld); menu.create_tab = 1; }
    else if (s == "create-more") { menu.push(MenuController::CreateWorld); menu.create_tab = 2; }
    else if (s == "preparing") {
      menu.push(MenuController::Preparing);
      if (const char* off = SDL_getenv("FACILE_PREPARING_MS"))
        menu.preparing_start -= std::chrono::milliseconds(std::atoi(off));
    }
  }
  const auto apply_menu = [&](int id) {
    menu.activate(id);
    if (options.vsync != renderer.config().vsync && !renderer.set_vsync(options.vsync)) {
      options.vsync = !options.vsync;
      save_options(options);
      render_failed = true;
    }
  };
  const auto set_slider = [&](const facile::ui::MenuScene& layout, int id, float x) {
    for (const auto& b : layout.buttons) {
      if (id == b.id && b.enabled && menu.slide(id, (x - b.x - 4) / (b.w - 8))) {
        menu.drag = id;
        return true;
      }
    }
    return false;
  };
  const auto finish_drag = [&] {
    if (menu.drag >= 0)
      save_options(options);
    menu.drag = -1;
  };
  bool world_assets_loaded = false;
  std::int64_t session_seed = args.seed;
  bool session_creative = false;
  std::uint64_t session_ticks = args.ticks;
  int session_index = 0;
  while (true) {
  ++session_index;
  bool play = args.play || args.ticks > 0;
  {
    std::string error;
    if (!load_menu_textures(renderer, menu_font, args.assets, args.resources, args.panorama_root, !play, error)) {
      std::cerr << "main menu assets unavailable: " << error << "\n"
                << "run: python tools/extract_facile_menu_assets.py --verify\n";
      renderer.shutdown();
      return 3;
    }
  }
  if (!play) {
    const auto title_base_frames = renderer.rendered_frame_count();
    const auto title_started = std::chrono::steady_clock::now();
    const std::string splash = options.preference("hideSplashTexts") ? "" : title_splash(args);
    float splash_pulse = 0.0F;
    bool quit = false;
    int hovered = -1;
    const auto title_scene = [&] {
      const auto width = static_cast<int>(renderer.width());
      const auto height = static_cast<int>(renderer.height());
      const auto scale = facile::ui::calculate_scale(width, height, options.gui);
      const auto [w, h] = facile::ui::gui_scaled_size(width, height, scale);
      if (menu.page() != MenuController::Title)
        return menu.draw(w, h, hovered);
      return facile::ui::build_main_menu(w, h, true, hovered, menu_font,
                                         main_labels(splash, splash_pulse));
    };
    auto last_frame = std::chrono::steady_clock::now();
    float yaw = 0.0F;
    int keyboard_focus = -1;
    auto scene = title_scene();
    auto title_draws = build_ui_draw_list(scene);
    FramePacer title_pacer;
    while (!play && !quit) {
      title_pacer.begin(renderer.window(), options.max_fps);
      bool resized = false;
      const auto hit = [&](float x, float y) {
        int w, h;
        if (!SDL_GetWindowSize(renderer.window(), &w, &h) || w <= 0 || h <= 0)
          return -1;
        return facile::ui::hit_test(scene,
                                    static_cast<float>(facile::ui::scaled_pos(x, scene.width, w)),
                                    static_cast<float>(facile::ui::scaled_pos(y, scene.height, h)));
      };
      SDL_Event event;
      bool changed = false;
      const auto activate = [&](int id) {
        keyboard_focus = -1;
        if (menu.page() == MenuController::Title && id == 2)
          quit = true;
        else
          apply_menu(id);
        hovered = -1;
        scene = title_scene();
        changed = true;
      };
      const auto advance_focus = [&](bool backwards) {
        MenuController::advance_focus(scene, keyboard_focus, backwards);
      };
      // The title and Options have stable button IDs across layout changes.
      // As in key_focus::follow, a lost target falls back to the first Tab stop.
      const auto follow_focus = [&](int previous) {
        MenuController::follow_focus(scene, keyboard_focus, previous);
      };
      const auto move_focus = [&](float dx, float dy) {
        MenuController::move_focus(scene, keyboard_focus, dx, dy);
      };
      while (!quit && !play && SDL_PollEvent(&event)) {
        const auto previous_page = menu.page();
        const int previous_focus = keyboard_focus;
        if (menu.edit(event, keyboard_focus)) {
          if (menu.page() != previous_page)
            keyboard_focus = menu.field;
          hovered = keyboard_focus;
          scene = title_scene();
          changed = true;
          continue;
        }
        const auto gui_x = [&](float x) {
          int ww = 0, wh = 0;
          SDL_GetWindowSize(renderer.window(), &ww, &wh);
          return static_cast<float>(facile::ui::scaled_pos(x, scene.width, std::max(ww, 1)));
        };
        if (event.type == SDL_EVENT_QUIT) {
          quit = true;
        } else if (event.type == SDL_EVENT_WINDOW_RESIZED ||
                   event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
          resized = true;
        } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
          if (event.motion.xrel != 0.0F || event.motion.yrel != 0.0F)
            keyboard_focus = -1;
          if (menu.drag >= 0 && set_slider(scene, menu.drag, gui_x(event.motion.x))) {
            scene = title_scene();
            changed = true;
          }
        } else if ((event.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                    event.button.button == SDL_BUTTON_LEFT) ||
                   event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
          finish_drag();
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                   event.button.button == SDL_BUTTON_LEFT) {
          const int id = hit(event.button.x, event.button.y);
          if (id != 80 && id != 81 && id != MenuController::seed_id && id != MenuController::search_id)
            menu.focus(-1);
          if (set_slider(scene, id, gui_x(event.button.x))) {
            keyboard_focus = -1;
            scene = title_scene();
            changed = true;
          } else {
            activate(id);
            if (previous_page == MenuController::Language && id >= MenuController::row_id && event.button.clicks == 2)
              activate(20);
            if (id >= 1000 && id < 1100 && previous_page == MenuController::Servers && event.button.clicks == 2)
              activate(40);
            if (id >= 1100 && id < 1200 && previous_page == MenuController::Singleplayer && event.button.clicks == 2)
              activate(127);
          }
          if (render_failed)
            return 4;
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_TAB) {
          advance_focus((event.key.mod & SDL_KMOD_SHIFT) != 0);
          if (keyboard_focus == 80 || keyboard_focus == 81 || keyboard_focus == MenuController::seed_id ||
              keyboard_focus == MenuController::search_id)
            menu.focus(keyboard_focus);
          scene = title_scene();
          changed = true;
        } else if (event.type == SDL_EVENT_KEY_DOWN && menu.step_slider(keyboard_focus, event.key.key)) {
          scene = title_scene();
          changed = true;
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_UP) {
          move_focus(0.0F, -1.0F);
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_DOWN) {
          move_focus(0.0F, 1.0F);
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_LEFT) {
          move_focus(-1.0F, 0.0F);
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_RIGHT) {
          move_focus(1.0F, 0.0F);
        } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && keyboard_focus >= 0 &&
                   (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER ||
                    event.key.key == SDLK_SPACE)) {
          activate(keyboard_focus);
          if (render_failed)
            return 4;
        } else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE &&
                   !event.key.repeat) {
          if (menu.page() != MenuController::Title) {
            keyboard_focus = -1;
            finish_drag();
            menu.back();
            scene = title_scene();
            changed = true;
          } else {
            quit = true;
          }
        }
        if (event.type == SDL_EVENT_KEY_DOWN && previous_focus >= 0) {
          if (menu.page() != previous_page) {
            keyboard_focus = menu.field;
            if (keyboard_focus < 0)
              advance_focus(false);
          } else if (keyboard_focus < 0 && !quit && !play) {
            follow_focus(previous_focus);
          }
        }
      }
      if (quit || play)
        break;
      if (resized && !renderer.recreate_swapchain())
        break;
      if (resized) {
        scene = title_scene();
        follow_focus(keyboard_focus);
        changed = true;
      }
      // A screen change or resize can move a button under a stationary cursor.
      // StartupMenu retains keyboard focus until the pointer moves.
      int highlighted = keyboard_focus;
      if (keyboard_focus < 0 && SDL_GetMouseFocus() == renderer.window() &&
          !(args.language_screen && !args.screenshot.empty())) {
        float x, y;
        SDL_GetMouseState(&x, &y);
        highlighted = hit(x, y);
      }
      if (hovered != highlighted) {
        hovered = highlighted;
        scene = title_scene();
        changed = true;
      }
      if (session_index == 2 && SDL_getenv("FACILE_REPLAY_AFTER_TITLE") &&
          renderer.rendered_frame_count() >= title_base_frames + 5) {
        session_seed = args.seed;
        session_ticks = 0;
        play = true;
        break;
      }
      if (menu.page() == MenuController::Preparing) {
        changed = true;
        scene = title_scene();
        const auto elapsed_prep =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - menu.preparing_start).count();
        const bool freeze_for_shot = !args.screenshot.empty() && auto_menu_screen &&
                                     std::string_view(auto_menu_screen) == "preparing";
        if (elapsed_prep >= 1.15F && !freeze_for_shot) {
          session_seed = menu.launch_seed;
          session_creative = menu.launch_mode == 1;
          args.seed = session_seed;
          session_ticks = 0;
          play = true;
          break;
        }
      }
      if (changed)
        title_draws = build_ui_draw_list(scene);
      if ((SDL_GetWindowFlags(renderer.window()) & SDL_WINDOW_MINIMIZED) != 0)
        continue;
      const auto now = std::chrono::steady_clock::now();
      last_frame = now;
      const float title_time =
          std::chrono::duration<float>(now - title_started).count();
      if (menu.page() == MenuController::Title) {
        yaw = std::sin(title_time / 9.0F) * 5.0F * options.panorama_speed;
        splash_pulse = std::sin(title_time * 1.7F);
        scene = title_scene();
        title_draws = build_ui_draw_list(scene);
      }
      facile::ui::Image shot;
      title_draws.menu_radius = menu.page() == MenuController::Title ? -1 : options.menu_blur();
      if (!renderer.render_title(title_draws, yaw, 10.0F,
                                 args.screenshot.empty() ? nullptr : &shot.rgba)) {
        std::cerr << "title frame failed\n";
        return 4;
      }
      const int title_shot_frame = [] {
        const char* v = SDL_getenv("FACILE_TITLE_SHOT_FRAME");
        return v ? std::max(1, std::atoi(v)) : 1;
      }();
      if (!args.screenshot.empty() &&
          !(session_index == 2 && SDL_getenv("FACILE_REPLAY_AFTER_TITLE")) &&
          renderer.rendered_frame_count() >= title_shot_frame) {
        shot.width = static_cast<int>(renderer.width());
        shot.height = static_cast<int>(renderer.height());
        if (!shot.rgba.empty()) {
          std::string screenshot_error;
          if (!facile::ui::save_png(args.screenshot, shot, &screenshot_error))
            std::cerr << "screenshot save failed: " << screenshot_error << "\n";
          else
            std::cout << "screenshot=" << args.screenshot.string() << " saved=1" << std::endl;
        } else {
          std::cerr << "screenshot readback failed\n";
        }
        args.screenshot.clear();
        if (args.language_screen || auto_menu_screen) quit = true;
      }
    }
    finish_drag();
    menu.focus(-1);
    renderer.release_panorama();
  }
  if (!play || !renderer.initialized()) {
    save_options(options);
    renderer.shutdown();
    return 0;
  }
  facile::server::IntegratedServer::Config config;
  config.seed = session_seed;
  config.creative = session_creative;
  config.density_resource = args.worldgen_density;
  config.worldgen_data = args.worldgen_data;
  config.max_ticks = session_ticks;
  config.worker_threads = args.workers;
  if (options.preferences.contains("renderDistance") &&
      std::none_of(argv + 1, argv + argc,
                   [](const char* arg) { return std::string_view(arg) == "--view-distance"; }))
    args.view_distance = std::clamp(options.preference("renderDistance"), 2, 8);
  config.view_distance = args.view_distance;
  config.tick_interval = std::chrono::milliseconds(50);
  if (!world_assets_loaded) {
    std::string asset_error;
    if (!facile::app::load_world_assets(renderer, args.assets, args.resources, asset_error)) {
      std::cerr << asset_error << "\nRun python tools/extract_facile_menu_assets.py --verify\n";
      renderer.shutdown();
      return 3;
    }
    world_assets_loaded = true;
  }
  auto server_storage = std::make_unique<facile::server::IntegratedServer>(config);
  server_storage->start();
  auto& server = *server_storage;
  SDL_Window* window = renderer.window();
  bool captured = window != nullptr;
  bool wants_capture = captured; // Horizon regrabs on refocus after auto-release
  bool paused = false;
  bool options_open = false;
  bool show_debug = options.preference("showDebug") != 0;
  int pause_hovered = -1;
  int options_hovered = -1;
  if (window != nullptr)
    SDL_SetWindowRelativeMouseMode(window, captured);
  float yaw = 0.0F;
  float pitch = 0.0F;
  // Local input is accumulated before the first snapshot can arrive.
  bool camera_initialized = false;
  std::array<double, 3> previous_eye{}, current_eye{};
  auto received_at = std::chrono::steady_clock::now();
  bool reset_eye = true;
  std::uint64_t command_seq = 0;
  bool quit = false;
  hud::Diagnostics debug(renderer);
  Hand hand;
  auto perspective = facile::renderer::camera::CameraType::FirstPerson;
  facile::renderer::player::Animation animation;
  facile::renderer::fog::FogState fog_state;
  std::vector<facile::renderer::WorldVertex> player_mesh;
  bool inventory_open = false;
  bool workbench_close_pending = false;
  bool to_title = false;
  bool auto_screen_done = false;
  const int shot_target_frames = [] {
    const char* v = SDL_getenv("FACILE_SHOT_FRAMES");
    return v ? std::max(1, std::atoi(v)) : 45;
  }();
  std::vector<facile::server::Interaction> pending_actions;
  auto repeat_at = std::chrono::steady_clock::time_point::max();
  std::ofstream frame_samples;
  const auto sample_epoch = std::chrono::steady_clock::now();
  facile::renderer::Camera sampled_eye{};
  if (const char* enabled = SDL_getenv("FACILE_FRAME_TRACE");
      enabled && std::string_view(enabled) == "1") {
    std::error_code ec;
    if (!std::filesystem::exists("facile_camera.csv", ec) && !ec) {
      frame_samples.open("facile_camera.csv");
      frame_samples.precision(12);
      if (frame_samples)
        frame_samples << "frame,tick,elapsed_ms,turned,moved\n";
    }
  }
  // Mesh spans borrow this snapshot until the next update or the final capture.
  decltype(server.latest_snapshot()) rendered_snapshot{};
  std::vector<facile::renderer::ChunkView> views;
  facile::renderer::UiDrawList last_ui;
  facile::renderer::Camera last_eye;
  std::uint64_t last_tick = 0;
  bool sprint_down = false, sprint_active = false;
  FramePacer game_pacer;
  while (server.running() && !quit) {
    game_pacer.begin(window, options.max_fps);
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    const auto [gw, gh] = facile::ui::gui_scaled_size(renderer.width(), renderer.height(),
        facile::ui::calculate_scale(renderer.width(), renderer.height(), options.gui));
    const float sx = float(gw) / std::max(1, ww), sy = float(gh) / std::max(1, wh);
    const hud::Panel input_panel(gw, gh,
        rendered_snapshot && rendered_snapshot->inventory.crafting_table_open);
    const WorldInput input =
        pump_world_events(captured, menu, inventory_open, paused, input_panel, sx, sy);
    if (input.quit) {
      quit = true;
      break;
    }
    pending_actions.insert(pending_actions.end(), input.actions.begin(), input.actions.end());
    if (input.toggle_inventory && !paused) {
      inventory_open = !inventory_open;
      captured = wants_capture = !inventory_open;
      SDL_SetWindowRelativeMouseMode(window, captured);
      if (inventory_open) SDL_WarpMouseInWindow(window, ww / 2.F, wh / 2.F);
      else {
        if (rendered_snapshot && rendered_snapshot->inventory.crafting_table_open)
          workbench_close_pending = true;
        pending_actions.push_back({facile::server::Action::Close});
      }
    }
    if (input.focus_lost)
      finish_drag();
    if (input.focus_lost && captured) {
      reset_eye = true;
      captured = false;
      if (window != nullptr)
        SDL_SetWindowRelativeMouseMode(window, false);
    }
    if (input.focus_gained && wants_capture && !captured && !paused) {
      captured = true;
      if (window != nullptr)
        SDL_SetWindowRelativeMouseMode(window, true);
    }
    if (input.escape_pressed) {
      menu.pause_focus = -1;
      reset_eye = true;
      if (captured) {
        captured = false;
        wants_capture = false;
        paused = true;
        options_open = false;
        pause_hovered = -1;
        server.set_paused(true);
        if (window != nullptr)
          SDL_SetWindowRelativeMouseMode(window, false);
      } else if (paused && options_open) {
        finish_drag();
        menu.back();
        options_open = menu.page() != MenuController::Title;
        options_hovered = -1;
      } else if (paused) {
        paused = false;
        options_open = false;
        server.set_paused(false);
        pause_hovered = -1;
        captured = true;
        wants_capture = true;
        if (window != nullptr)
          SDL_SetWindowRelativeMouseMode(window, true);
      } else {
        quit = true;
        break;
      }
    }
    if (input.resized && !renderer.recreate_swapchain()) {
      render_failed = true;
      break;
    }
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
      continue;
    const int pixels_w = static_cast<int>(renderer.width());
    const int pixels_h = static_cast<int>(renderer.height());
    const auto [gui_w, gui_h] = facile::ui::gui_scaled_size(
        pixels_w, pixels_h, facile::ui::calculate_scale(pixels_w, pixels_h, options.gui));
    if (paused) {
      // Pause/options menu owns mouse input; keep look/command state stable.
      float mx = 0.0F, my = 0.0F;
      SDL_GetMouseState(&mx, &my);
      if (ww > 0 && wh > 0) {
        mx = static_cast<float>(facile::ui::scaled_pos(mx, gui_w, ww));
        my = static_cast<float>(facile::ui::scaled_pos(my, gui_h, wh));
      }
      auto& focus = menu.pause_focus;
      if (input.pointer_moved || input.click_to_capture || input.focus_lost)
        focus = -1;
      const auto layout = options_open ? menu.draw(gui_w, gui_h, -1)
                                       : pause_scene(gui_w, gui_h, -1, menu_font);
      MenuController::follow_focus(layout, focus, focus);
      int action = -1;
      for (const auto& key : input.menu_keys) {
        if (menu.step_slider(focus, key.key))
          continue;
        switch (key.key) {
        case SDLK_TAB:
          MenuController::advance_focus(layout, focus, (key.mod & SDL_KMOD_SHIFT) != 0);
          if (focus == MenuController::search_id) menu.focus(focus);
          break;
        case SDLK_LEFT:
          MenuController::move_focus(layout, focus, -1.F, 0.F);
          break;
        case SDLK_RIGHT:
          MenuController::move_focus(layout, focus, 1.F, 0.F);
          break;
        case SDLK_UP:
          MenuController::move_focus(layout, focus, 0.F, -1.F);
          break;
        case SDLK_DOWN:
          MenuController::move_focus(layout, focus, 0.F, 1.F);
          break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SPACE:
          if (!key.repeat)
            action = focus;
          break;
        default:
          break;
        }
        if (action >= 0)
          break;
      }
      const int target = focus >= 0 ? focus : facile::ui::hit_test(layout, mx, my);
      if (input.click_to_capture && !set_slider(layout, target, mx))
        action = target;
      if (options_open) {
        options_hovered = target;
        if (action >= 0) {
          const auto previous_page = menu.page();
          const int previous_scroll = menu.scroll;
          bool can_apply = true;
          if (previous_page == MenuController::WorldOptions && action == 40) {
            if (menu.world_lan) {
              const auto port = menu.world_port.empty() ? 25565 : std::stoi(menu.world_port);
              std::string error;
              if (!server.open_to_lan(static_cast<std::uint16_t>(port), error)) {
                menu.notice = MenuController::tr("facile.lan.bind_failed") + ": " + error;
                can_apply = false;
              } else {
                menu.world_port = std::to_string(server.lan_port());
              }
            } else {
              server.close_lan();
            }
          }
          if (can_apply)
            apply_menu(action);
          if (previous_page == MenuController::WorldOptions && action == 40)
            server.set_creative(menu.world_creative);
          if (render_failed)
            break;
          options_open = menu.page() != MenuController::Title;
          if (menu.page() != previous_page || menu.scroll != previous_scroll) {
            focus = options_open ? -1 : 2;
            options_hovered = -1;
          }
        }
        if (menu.drag >= 0) {
          if (!input.focus_lost && (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK))
            set_slider(layout, menu.drag, mx);
          else
            finish_drag();
        }
      } else {
        pause_hovered = target;
        if (action == 1) {
          paused = false;
          server.set_paused(false);
          pause_hovered = focus = -1;
          captured = wants_capture = true;
          SDL_SetWindowRelativeMouseMode(window, true);
        } else if (action == 2) {
          menu.push(MenuController::Options);
          options_open = true;
          options_hovered = focus = -1;
        } else if (action == 3) {
          to_title = true;
          quit = true;
          break;
        } else if (action == 10) {
          menu.world_creative = server.creative();
          menu.world_default_mode = menu.world_personal_mode = menu.world_creative ? 1 : 0;
          menu.world_initial_default_mode = menu.world_default_mode;
          menu.world_initial_personal_mode = menu.world_personal_mode;
          menu.world_difficulty = menu.world_initial_difficulty = 2;
          menu.world_locked = menu.world_initial_locked = false;
          menu.world_cheats = menu.world_initial_cheats = false;
          menu.world_lan = menu.world_initial_lan = server.lan_open();
          menu.world_guest_commands = menu.world_initial_guest_commands = false;
          menu.world_force = menu.world_initial_force = false;
          menu.world_port = menu.world_initial_port =
              server.lan_open() ? std::to_string(server.lan_port()) : "25565";
          menu.push(MenuController::WorldOptions);
          options_open = true;
          options_hovered = focus = -1;
        }
      }
    } else if (input.click_to_capture && !captured && !inventory_open) {
      captured = true;
      wants_capture = true;
      if (window != nullptr)
        SDL_SetWindowRelativeMouseMode(window, true);
    }
    for (int i = 0; i < input.perspective_changes; ++i)
      perspective = facile::renderer::camera::cycle(perspective);
    const bool first_person = facile::renderer::camera::is_first_person(perspective);
    if (input.f3_pressed) {
      show_debug = !show_debug;
      options.preferences["showDebug"] = show_debug;
    } else if (paused) {
      show_debug = options.preference("showDebug") != 0;
    }
    const auto snapshot = server.latest_snapshot();
    if (snapshot && !snapshot->inventory.crafting_table_open) workbench_close_pending = false;
    if (snapshot && snapshot->inventory.crafting_table_open && !inventory_open &&
        !workbench_close_pending) {
      inventory_open = true;
      captured = wants_capture = false;
      SDL_SetWindowRelativeMouseMode(window, false);
    }
    if (snapshot) debug.sample(renderer.rendered_frame_count(), snapshot->tick);
    if (snapshot && !auto_screen_done) {
      auto_screen_done = true;
      const char* auto_pause = SDL_getenv("FACILE_AUTO_PAUSE");
      const char* auto_inv = SDL_getenv("FACILE_AUTO_INVENTORY");
      if (auto_pause) {
        paused = true;
        captured = wants_capture = false;
        SDL_SetWindowRelativeMouseMode(window, false);
        server.set_paused(true);
        if (std::string_view(auto_pause) == "options") {
          menu.push(MenuController::Options);
          options_open = true;
        }
      } else if (auto_inv) {
        inventory_open = true;
        captured = wants_capture = false;
        SDL_SetWindowRelativeMouseMode(window, false);
      }
    }
    if (snapshot && !camera_initialized) {
      yaw += static_cast<float>(snapshot->player.yaw);
      pitch += static_cast<float>(snapshot->player.pitch);
      camera_initialized = true;
    }
    if (captured && !paused) {
      yaw += input.mouse_dx * mouse_sensitivity * (options.invert_x ? -1.F : 1.F);
      pitch += input.mouse_dy * mouse_sensitivity * (options.invert_y ? -1.F : 1.F);
      constexpr float kPitchLimit = 1.55334306F; // ~89 deg
      if (pitch > kPitchLimit)
        pitch = kPitchLimit;
      if (pitch < -kPitchLimit)
        pitch = -kPitchLimit;
    }
    int key_count = 0;
    const bool* keys = SDL_GetKeyboardState(&key_count);
    const auto buttons = SDL_GetMouseState(nullptr, nullptr);
    facile::server::SimCommand command;
    command.sequence = ++command_seq;
    command.input.yaw = yaw;
    command.input.pitch = pitch;
    command.input.attack = captured && !paused && (buttons & SDL_BUTTON_LMASK) != 0;
    if (captured && !paused && keys != nullptr) {
      const auto down = [&](int index) {
        int key = options.keys[index];
        return key > 0 && key < key_count && keys[key];
      };
      if (down(0))
        command.input.forward += 1.0;
      if (down(1))
        command.input.forward -= 1.0;
      if (down(2))
        command.input.strafe -= 1.0;
      if (down(3))
        command.input.strafe += 1.0;
      command.input.jump = down(4);
      if (down(5) && !sprint_down)
        sprint_active = !sprint_active;
      sprint_down = down(5);
      command.input.sprint = options.toggle_sprint ? sprint_active : sprint_down;
    } else {
      sprint_active = sprint_down = false;
    }
    using facile::server::Action;
    const auto now_input = std::chrono::steady_clock::now();
    if (!captured || (!(buttons & SDL_BUTTON_RMASK) &&
                      (!(snapshot && snapshot->creative) || !(buttons & SDL_BUTTON_LMASK)))) {
      repeat_at = std::chrono::steady_clock::time_point::max();
    } else if (std::any_of(input.actions.begin(), input.actions.end(), [](auto e) {
                 return e.action == Action::Break || e.action == Action::Place;
               })) {
      repeat_at = now_input + std::chrono::milliseconds(300);
    } else if (now_input >= repeat_at) {
      if (buttons & SDL_BUTTON_RMASK) pending_actions.push_back({Action::Place});
      else if (snapshot && snapshot->creative) pending_actions.push_back({Action::Break});
      repeat_at = now_input + std::chrono::milliseconds(200);
    }
    if (!paused) {
      if (std::any_of(pending_actions.begin(), pending_actions.end(), [](const auto& e) {
            return e.action == Action::Break || e.action == Action::Place;
          }) && now_input - hand.swing_start >= std::chrono::milliseconds(150))
        hand.swing_start = now_input;
      command.actions = pending_actions;
      if (server.commands().try_push(std::move(command))) pending_actions.clear();
    }
    if (snapshot) {
      const auto now = std::chrono::steady_clock::now();
      if (!rendered_snapshot || snapshot->tick != last_tick || reset_eye) {
        const auto& pos = snapshot->player.position;
        previous_eye = current_eye;
        current_eye = {static_cast<double>(pos.x), static_cast<double>(pos.y) + 1.62,
                       static_cast<double>(pos.z)};
        const auto distance =
            std::hypot(current_eye[0] - previous_eye[0], current_eye[1] - previous_eye[1],
                       current_eye[2] - previous_eye[2]);
        if (reset_eye || paused || snapshot->tick != last_tick + 1 || distance > 8.0 ||
            now - received_at > config.tick_interval * 2) {
          previous_eye = current_eye;
        }
        received_at = now;
      }
      reset_eye = paused;
      if (!rendered_snapshot || snapshot->tick != last_tick) {
        if (!rendered_snapshot) animation.body = yaw;
        animation.tick(yaw, float(current_eye[0]-previous_eye[0]), float(current_eye[2]-previous_eye[2]),
                       hand.swing(now) > 0);
        views.clear();
        rendered_snapshot = snapshot;
        views.reserve(snapshot->chunks.size());
        for (const auto& chunk : snapshot->chunks) {
          views.push_back(facile::renderer::ChunkView{
              chunk.x, chunk.z, chunk.hash, static_cast<float>(chunk.average_height),
              chunk.mesh ? std::span<const facile::core::TerrainVertex>(*chunk.mesh)
                         : std::span<const facile::core::TerrainVertex>{},
              chunk.mesh_hash, chunk.revision});
        }
      }
      // Draw one simulation interval behind, with no extrapolation after a delayed tick.
      const double alpha =
          std::clamp(std::chrono::duration<double>(now - received_at).count() /
                         std::chrono::duration<double>(config.tick_interval).count(),
                     0.0, 1.0);
      const auto eye = [&](std::size_t axis) {
        return static_cast<float>(std::lerp(previous_eye[axis], current_eye[axis], alpha));
      };
      facile::renderer::Camera camera;
      camera.x = eye(0);
      camera.y = eye(1);
      camera.z = eye(2);
      camera.yaw = yaw;
      camera.pitch = pitch;
      if (captured && snapshot->target) camera.target = snapshot->target->pos;
      camera.zoom = 64.0F;
      camera.view_distance = std::max(16.0F, static_cast<float>(args.view_distance) * 16.0F);
      camera.fov_y_degrees = fov_degrees;
      facile::ui::MenuScene ui;
      ui.width = gui_w;
      ui.height = gui_h;
      if (show_debug && !inventory_open)
        debug.draw(ui, menu_font, *snapshot, camera, options, pixels_w, pixels_h,
                   server.stats().last_tick_us, paused, captured);
      if (inventory_open) {
        float mx, my;
        SDL_GetMouseState(&mx, &my);
        hud::Panel(gui_w, gui_h, snapshot->inventory.crafting_table_open)
            .draw(ui, menu_font, snapshot->inventory, mx*sx, my*sy);
      } else if (!paused) {
        using facile::ui::MenuTexture;
        hud::hotbar(ui, menu_font, *snapshot);
        if (first_person && !options.preference("hideCrosshair"))
          ui.quads.push_back({MenuTexture::Crosshair, static_cast<float>((gui_w - 15) / 2),
                              static_cast<float>((gui_h - 15) / 2), 15, 15, 0, 0, 1, 1});
        if (!snapshot->creative && snapshot->breaking && snapshot->break_progress > 0.0F) {
          const int stage = facile::server::destroy_stage(snapshot->break_progress);
          facile::app::sprite_quad(ui, "block/destroy_stage_" + std::to_string(stage),
                                   (gui_w - 32) * .5F, (gui_h - 32) * .5F, 32, 32);
        }
      }
      if (paused) {
        const auto overlay = options_open ? menu.draw(gui_w, gui_h, options_hovered)
                                          : pause_scene(gui_w, gui_h, pause_hovered, menu_font);
        ui.list_width = overlay.list_width;
        ui.list_gap = overlay.list_gap;
        ui.list_top = overlay.list_top;
        ui.list_bottom = overlay.list_bottom;
        ui.quads.insert(ui.quads.end(), overlay.quads.begin(), overlay.quads.end());
      }
      if (frame_samples.is_open()) {
        const bool turned = camera.yaw != sampled_eye.yaw || camera.pitch != sampled_eye.pitch;
        const bool moved =
            camera.x != sampled_eye.x || camera.y != sampled_eye.y || camera.z != sampled_eye.z;
        frame_samples << renderer.rendered_frame_count() + 1 << ',' << snapshot->tick << ','
                      << std::chrono::duration<double, std::milli>(now - sample_epoch).count()
                      << ',' << turned << ',' << moved << '\n';
        sampled_eye = camera;
      }
      facile::renderer::UiDrawList models;
      const auto& inv = snapshot->inventory;
      const Model held = block_model(inv.slots[inv.selected].block);
      const auto flat_uv = held_sprite_uv(inv.slots[inv.selected].block);
      hand.update(flat_uv ? Model::Planks : held, now);
      player_mesh.clear();
      if (first_person) {
        if (flat_uv) {
          facile::renderer::block_item::flat_item(models, *flat_uv, float(pixels_w) / pixels_h,
                                                  hand.swing(now), hand.lowered);
        } else {
          facile::renderer::block_item::first_person(models, hand.held, float(pixels_w) / pixels_h,
                                                     hand.swing(now), hand.lowered);
        }
      } else {
        const auto player_eye = camera;
        camera = facile::renderer::player::perspective(player_eye, perspective, snapshot->camera_blocks);
        if (std::hypot(camera.x-player_eye.x, camera.y-player_eye.y, camera.z-player_eye.z) > .4F)
          facile::renderer::player::model(player_mesh, player_eye, animation, float(alpha),
              float(snapshot->tick) + float(alpha), hand.swing(now), held);
      }
      const bool submerged = snapshot->camera_blocks.submerged({camera.x, camera.y, camera.z});
      const auto elapsed = std::min<std::uint64_t>(snapshot->tick - last_tick, 600);
      for (std::uint64_t i = 0; i < elapsed; ++i) fog_state.tick(submerged, false);
      if (submerged) camera.water_vision_ticks = fog_state.water_vision_time;
      last_ui = build_ui_draw_list(ui, std::move(models));
      if (paused || inventory_open) last_ui.menu_radius = options.menu_blur();
      last_ui.inventory = inventory_open && !paused;
      last_eye = camera;
      last_tick = snapshot->tick;
      if (!renderer.render_world(views, camera, last_tick, last_ui, player_mesh)) {
        std::cerr << "Vulkan world frame failed\n";
        render_failed = true;
        break;
      }
    } else if (!renderer.render_clear(0.05F, 0.06F, 0.10F, 1.0F, false)) {
      break;
    }
    const int save_quit_frames = SDL_getenv("FACILE_SAVE_QUIT_FRAMES") ? std::atoi(SDL_getenv("FACILE_SAVE_QUIT_FRAMES")) : 0;
    if (save_quit_frames > 0 && session_index == 1 && !to_title &&
        static_cast<int>(renderer.rendered_frame_count()) >= save_quit_frames) {
      to_title = true;
      quit = true;
      break;
    }
    if (!args.screenshot.empty() && session_ticks == 0 && rendered_snapshot &&
        static_cast<int>(renderer.rendered_frame_count()) >= shot_target_frames) {
      quit = true;
      break;
    }
  }
  if (window != nullptr)
    SDL_SetWindowRelativeMouseMode(window, false);
  if (!args.screenshot.empty() && !to_title) {
    facile::ui::Image shot;
    shot.width = static_cast<int>(renderer.width());
    shot.height = static_cast<int>(renderer.height());
    if (!render_failed && rendered_snapshot &&
        renderer.render_world(views, last_eye, last_tick, last_ui, player_mesh, &shot.rgba) &&
        !shot.rgba.empty()) {
      std::string perr;
      bool ok = facile::ui::save_png(args.screenshot, shot, &perr);
      render_failed = !ok;
      std::uint64_t nonblack = 0;
      for (std::size_t i = 0; i + 3 < shot.rgba.size(); i += 4)
        if (shot.rgba[i] || shot.rgba[i + 1] || shot.rgba[i + 2])
          ++nonblack;
      std::cout << "screenshot=" << args.screenshot.string() << " saved=" << (ok ? "1" : "0")
                << " w=" << shot.width << " h=" << shot.height << " nonblack=" << nonblack
                << " px=" << (shot.width * shot.height) << (ok ? "" : (" err=" + perr)) << "\n";
    } else {
      render_failed = true;
      std::cout << "screenshot=" << args.screenshot.string() << " saved=0 readback_failed=1\n";
    }
  }
  save_options(options);
  server_storage->stop();
  const auto stats = server.stats();
  const auto snapshot = server.latest_snapshot();
  const auto generations = server.snapshots().generation();
  server_storage.reset();
  if (!to_title || render_failed) {
    renderer.shutdown();
    std::cout << facile::core::version_string() << "\n"
              << "ticks=" << stats.ticks_executed << " jobs=" << stats.jobs_submitted
              << " snapshots=" << generations << "\n";
    if (snapshot) {
      std::cout << "snapshot_tick=" << snapshot->tick << " chunks=" << snapshot->chunks.size()
                << " state_hash=" << snapshot->state_hash << "\n";
    }
    return render_failed ? 4 : 0;
  }
  std::cout << "return_to_title ticks=" << stats.ticks_executed << std::endl;
  menu.stack.assign({MenuController::Title});
  menu.reset();
  menu.pause_focus = -1;
  menu.selected = -1;
  args.play = false;
  args.ticks = 0;
  session_ticks = 0;
  continue;
  }
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
