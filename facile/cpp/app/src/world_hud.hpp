#pragma once

#include "hotbar_frame.hpp"
#include "inventory_layout.hpp"

namespace hud {
using namespace facile;
using ui::MenuTexture;
using ui::detail::add_text;
using std::to_string;

inline std::string tr(std::string_view key) { return MenuController::tr(key); }

inline std::string name(world::BlockStateId block) {
  if (const auto item = server::item_path(block); !item.empty())
    return tr("item.minecraft." + std::string(item));
  const auto path = world::block_path(block);
  if (path.empty()) return "#" + to_string(block);
  return tr("block.minecraft." + std::string(path));
}

inline void rect(ui::MenuScene& scene, float x, float y, float w, float h, float grey, float alpha = 1) {
  scene.quads.push_back({MenuTexture::White, x, y, w, h, 0, 0, 1, 1, grey, grey, grey, alpha});
}

inline void item(ui::MenuScene& scene, const ui::BitmapFont& font, server::Stack stack, float x, float y) {
  if (!stack.count) return;
  if (server::is_item(stack.block)) {
    app::sprite_quad(scene, "item/" + std::string(server::item_path(stack.block)), x, y, 16, 16);
  } else {
    scene.quads.push_back({MenuTexture::BlockModel, x, y, 16, 16, 0, 0, 1, 1, 1, 1, 1, 1, stack.block});
  }
  if (stack.count > 1) {
    const auto n = to_string(stack.count);
    add_text(font, scene.quads, n, x + 17 - font.width(n), y + 9);
  }
}

inline void hotbar(ui::MenuScene& scene, const ui::BitmapFont& font, const server::WorldSnapshot& s) {
  const auto& inv = s.inventory;
  const float center = static_cast<float>(scene.width / 2), bottom = static_cast<float>(scene.height);
  hotbar_frame(scene, s.player.health, inv.selected, !s.creative);
  for (int i = 0; i < 9; ++i) item(scene, font, inv.slots[i], center - 88 + i * 20, bottom - 19);
  if (s.inventory_full) {
    const auto warning = tr("inventory.full");
    add_text(font, scene.quads, warning, center - font.width(warning) / 2, bottom - 46);
  }
}

struct Panel {
  app::InventoryLayout layout;
  float x, y;
  bool workbench;
  Panel(int w, int h, bool table = false)
      : layout(w, h, table), x(layout.x), y(layout.y),
        workbench(table) {}
  std::pair<float, float> origin(int slot) const {
    return layout.origin(slot);
  }
  static server::Stack stack_at(const server::Inventory& inv, int slot) {
    if (slot >= 0 && slot < 36) return inv.slots[slot];
    if (slot >= 41 && slot <= 49) return inv.table_craft[slot - 41];
    if (slot == 50) return inv.table_result();
    if (slot >= 36 && slot < 40) return inv.craft[slot - 36];
    if (slot == 40) return inv.result();
    return {};
  }
  int hit(float mx, float my) const {
    return layout.hit(mx, my);
  }
  void draw(ui::MenuScene& scene, const ui::BitmapFont& font, const server::Inventory& inv,
            float mx, float my) const {
    const int hover = hit(mx, my);
    const float width = workbench ? 284.F : 248.F;
    const float height = workbench ? 140.F : 122.F;
    rect(scene, x-1, y-1, width+2, height+2, 0);
    rect(scene, x, y, width, height, .16F);
    rect(scene, x, y, width-2, height-2, 1);
    rect(scene, x+2, y+2, width-4, height-4, .56F);
    auto label = [&](const char* key, int dx, int dy) {
      ui::detail::add_glyphs(font, scene.quads, tr(key), x+dx, y+dy, .055F);
    };
    label("inventory", 8, 8);
    label("inventory.close", 170-static_cast<int>(font.width(tr("inventory.close"))), 8);
    label("inventory.hotbar", 8, 83);
    ui::detail::add_glyphs(font, scene.quads,
        tr(workbench ? "container.crafting_table" : "container.crafting"), x+178, y+8, .055F);
    const float arrow_x = workbench ? x + 232 : x + 216;
    rect(scene, arrow_x, y+38, 6, 4, .25F);
    rect(scene, arrow_x+4, y+36, 2, 8, .25F);
    rect(scene, arrow_x+6, y+37, 1, 6, .25F);
    for (int i = 0; i < 36; ++i) {
      const auto [sx, sy] = origin(i);
      rect(scene, sx, sy, 18, 18, 1);
      rect(scene, sx, sy, 17, 17, i < 9 && i == inv.selected ? .025F : .095F);
      rect(scene, sx+1, sy+1, 16, 16, i < 9 && i == inv.selected ? .14F : .25F);
      item(scene, font, stack_at(inv, i), sx+1, sy+1);
      if (hover == i) rect(scene, sx+1, sy+1, 16, 16, 1, .35F);
    }
    const int first = workbench ? 41 : 36, last = workbench ? 50 : 40;
    for (int i = first; i <= last; ++i) {
      const auto [sx, sy] = origin(i);
      rect(scene, sx, sy, 18, 18, 1);
      rect(scene, sx, sy, 17, 17, .095F);
      rect(scene, sx+1, sy+1, 16, 16, .25F);
      item(scene, font, stack_at(inv, i), sx+1, sy+1);
      if (hover == i) rect(scene, sx+1, sy+1, 16, 16, 1, .35F);
    }
    const auto help = tr("inventory.help");
    add_text(font, scene.quads, help, x+124-font.width(help)/2, y+131);
    if (inv.cursor.count) item(scene, font, inv.cursor, std::floor(mx)-8, std::floor(my)-8);
    else if (hover >= 0 && stack_at(inv, hover).count) {
      const auto text = name(stack_at(inv, hover).block);
      const float w = font.width(text) + 8;
      const float left = std::min(std::floor(mx)+10, scene.width-w-2);
      const float top = std::max(2.F, std::floor(my)-19);
      rect(scene, left-1, top-1, w+2, 18, .12F);
      rect(scene, left, top, w, 16, .006F);
      add_text(font, scene.quads, text, left+4, top+4);
    }
  }
};

struct Diagnostics {
  using Clock = std::chrono::steady_clock;
  Clock::time_point start{}, last{};
  std::uint64_t frames = 0, ticks = 0;
  double fps = 0, tps = 0, peak = 0, longest = 0;
  std::array<float, 96> times{};
  std::size_t head = 0;
  VkPhysicalDeviceProperties gpu{};
  explicit Diagnostics(const renderer::Renderer& r) { vkGetPhysicalDeviceProperties(r.physical_device(), &gpu); }

  void sample(std::uint64_t frame, std::uint64_t tick) {
    const auto now = Clock::now();
    if (last == Clock::time_point{}) {
      start = last = now;
      frames = frame;
      ticks = tick;
      return;
    }
    const double ms = std::chrono::duration<double, std::milli>(now - last).count();
    longest = std::max(longest, ms);
    times[head++ % times.size()] = static_cast<float>(ms);
    last = now;
    const double elapsed = std::chrono::duration<double>(now - start).count();
    if (elapsed >= .5) {
      fps = (frame - frames) / elapsed;
      tps = (tick - ticks) / elapsed;
      peak = std::exchange(longest, 0);
      start = now;
      frames = frame;
      ticks = tick;
    }
  }

  void draw(ui::MenuScene& scene, const ui::BitmapFont& font, const server::WorldSnapshot& s,
            const renderer::Camera& eye, const FacileOptions& opts, int width, int height,
            std::uint64_t tick_us, bool paused, bool captured) const {
    const auto num = [](double v, int places = 1) {
      std::ostringstream out;
      out << std::fixed << std::setprecision(places) << v;
      return out.str();
    };
    const auto coords = [](int x, int y, int z) { return to_string(x)+" "+to_string(y)+" "+to_string(z); };
    float y = 3;
    bool right = false;
    const auto line = [&](std::string text) {
      const float max_width = right ? scene.width * .46F : scene.width - 8.F;
      while (!text.empty() && font.width(text) > max_width) text.pop_back();
      const float w = font.width(text), x = right ? scene.width - w - 4 : 4;
      rect(scene, x-2, y-1, w+4, 10, 0, .55F);
      add_text(font, scene.quads, text, x, y);
      y += 10;
    };
    line(std::string(core::kProjectName)+" / "+std::string(core::kGameVersion)+"   "+(fps ? num(fps, 0) : "--")+" FPS");
    line(tr("debug.frame")+" "+(fps ? num(1000 / fps) : "--")+" ms   "+tr("debug.peak")+" "+num(peak)+" ms");
    line(num(tps)+" TPS   "+num(tick_us / 1000.)+" ms   "+tr("debug.tick")+" "+to_string(s.tick));
    if (paused || !captured) line(tr(paused ? "debug.paused" : "debug.capture"));
    if (opts.preference("reducedDebugInfo")) return;
    const auto& p = s.player.position;
    const auto& v = s.player.velocity;
    const int bx = int(std::floor(p.x)), by = int(std::floor(p.y)), bz = int(std::floor(p.z));
    y += 4;
    line("XYZ: "+num(p.x, 3)+" / "+num(p.y, 3)+" / "+num(p.z, 3));
    line(tr("debug.block")+": "+coords(bx, by, bz));
    line(tr("debug.chunk")+": "+coords(bx >> 4, by >> 4, bz >> 4)+"   "+tr("debug.local")+": "+coords(bx&15,by&15,bz&15));
    const double yaw = std::remainder(eye.yaw * 180. / std::numbers::pi, 360.);
    constexpr const char* directions[]{"debug.south", "debug.west", "debug.north", "debug.east"};
    line(tr("debug.facing")+": "+tr(directions[int(std::floor(yaw / 90 + .5)) & 3])+
         "  ("+num(yaw)+" / "+num(eye.pitch * 180. / std::numbers::pi)+")");
    line(tr("debug.speed")+": "+num(std::hypot(v.x, v.z) * 20, 2)+" m/s   "+tr(s.player.on_ground ? "debug.ground" : "debug.air"));
    y += 4;
    const auto held = s.inventory.slots[s.inventory.selected];
    line(tr("debug.held")+": "+name(held.block)+(held.count ? " x"+to_string(held.count) : ""));
    if (s.target) {
      const auto b = s.target->pos;
      line(tr("debug.target")+": "+name(s.target->block)+"  "+coords(b.x, b.y, b.z));
    } else line(tr("debug.target")+": --");
    std::uint64_t triangles = 0;
    for (const auto& chunk : s.chunks) triangles += chunk.mesh_vertices / 3;
    right = scene.width >= 400;
    y = right ? 3 : y + 4;
    line(tr("debug.render")+": "+to_string(width)+"x"+to_string(height)+"  FOV "+num(eye.fov_y_degrees,0));
    line(tr("vsync")+" "+tr(opts.vsync ? "on" : "off")+"   "+tr("debug.cap")+" "+(opts.max_fps ? to_string(opts.max_fps) : tr("unlimited")));
    line(tr("debug.chunks")+": "+to_string(s.chunks.size())+"   "+tr("debug.distance")+" "+num(eye.view_distance/16,0));
    line(tr("debug.triangles")+": "+to_string(triangles));
    line("Vulkan "+to_string(VK_VERSION_MAJOR(gpu.apiVersion))+"."+to_string(VK_VERSION_MINOR(gpu.apiVersion)));
    line(gpu.deviceName);
    line(to_string(SDL_GetNumLogicalCPUCores())+" "+tr("debug.cores"));
    line(tr("debug.ram")+": "+num(SDL_GetSystemRAM()/1024.)+" GiB");
    if (scene.width >= 400) {
      const float x = scene.width - 100.F, base = scene.height - 32.F;
      rect(scene, x-2, base-36, 100, 38, 0, .55F);
      for (std::size_t i = 0; i < times.size(); ++i) {
        const float h = std::min(34.F, times[(head+i)%times.size()]);
        if (h > 0) scene.quads.push_back({MenuTexture::White, x+i, base-h, 1, h, 0,0,1,1,
                                         h > 17 ? 1.F : .2F, h > 33 ? .15F : .9F, .2F, 1});
      }
      rect(scene, x, base-17, 96, 1, 1, .55F);
      add_text(font, scene.quads, "16.7 ms", x+2, base-27);
    }
  }
};
} // namespace hud
