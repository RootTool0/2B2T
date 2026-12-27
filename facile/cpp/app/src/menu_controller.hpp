#pragma once

#include <chrono>
#include <type_traits>

// One stack for startup and in-world options. SDL events use logical GUI coordinates.
struct MenuController {
  enum Page {
    Title,
    Options,
    Online,
    Skin,
    Sound,
    Video,
    Controls,
    Mouse,
    Keys,
    Language,
    Chat,
    Packs,
    Accessibility,
    Horizon,
    Mods,
    Credits,
    FontSettings,
    Warning,
    Servers,
    Edit,
    Direct,
    Delete,
    Realms,
    Plans,
    Connect,
    Singleplayer,
    CreateWorld,
    Preparing,
    DeleteWorld,
    WorldOptions
  };
  using Scene = facile::ui::MenuScene;
  using Font = facile::ui::BitmapFont;
  using Texture = facile::ui::MenuTexture;
  FacileOptions& opt;
  SDL_Window* window;
  const Font& font;
  std::vector<Page> stack{Title};
  int field = -1, scroll = 0, last_scroll = 0, binding = -1, drag = -1;
  bool checked = false;
  double wheel_remainder = 0;
  std::size_t caret = 0;
  std::string name, address, notice;
  int selected = -1, editing = -1, packs = 0;
  using Tag = facile::core::nbt::Tag;
  using List = facile::core::nbt::List;
  List entries;
  bool readable = true;
  inline static facile::app::Languages languages;
  static constexpr int search_id = 82, seed_id = 83, row_id = 2000;
  static constexpr int world_port_id = 84;
  std::string query, choice;
  std::string seed_text, launch_name, launch_folder;
  std::int64_t launch_seed = 0;
  int create_tab = 0, game_mode = 0, launch_mode = 0, difficulty = 2, world_type = 0;
  bool allow_cheats = false, map_features = true, bonus_items = false;
  bool world_creative = false;
  int world_default_mode = 0, world_personal_mode = 0, world_difficulty = 2;
  bool world_cheats = false, world_lan = false, world_guest_commands = false, world_force = false;
  int world_initial_default_mode = 0, world_initial_personal_mode = 0,
      world_initial_difficulty = 2;
  bool world_initial_cheats = false, world_initial_lan = false,
      world_initial_guest_commands = false, world_initial_force = false;
  std::string world_port = "25565", world_initial_port = "25565";
  bool world_difficulty_locked = false, world_locked = false, world_initial_locked = false;
  bool world_hardcore = false;
  std::chrono::steady_clock::time_point preparing_start{};
  int language_height = 0, thumb_height = 0, thumb_y = 0, grab_y = -1, language_width = 0;
  bool center_choice = false;
  MenuController(FacileOptions& options, SDL_Window* w, const Font& f)
      : opt(options), window(w), font(f) {}
  Page page() const { return stack.back(); }
  std::string& text() {
    return field == search_id ? query : field == 80 ? name : field == seed_id ? seed_text
           : field == world_port_id ? world_port : address;
  }
  void focus(int id) {
    field = id;
    if (field < 0)
      SDL_StopTextInput(window);
    else {
      caret = text().size();
      SDL_StartTextInput(window);
    }
  }
  void reset() {
    focus(-1);
    scroll = last_scroll = 0;
    wheel_remainder = 0;
    binding = drag = -1;
    grab_y = -1;
    notice.clear();
  }
  void push(Page p) {
    reset();
    stack.push_back(p);
    if (p == Language) {
      query.clear();
      choice = languages.current;
      center_choice = true;
      focus(search_id);
    }
    if (p == Singleplayer)
      load_worlds();
    if (p == CreateWorld) {
      create_tab = 0;
      game_mode = 0;
      difficulty = 2;
      world_type = 0;
      allow_cheats = false;
      map_features = true;
      bonus_items = false;
      name = tr("selectWorld.newWorld");
      seed_text.clear();
      focus(80);
    }
    if (p == Packs || p == Mods)
      refresh_files();
  }
  void back() {
    if (binding >= 0) {
      binding = -1;
      return;
    }
    if (page() == Language && choice != languages.current) {
      if (!languages.select(choice)) {
        notice = tr("options.language.load_translations_failed");
        choice = languages.current;
        return;
      }
      opt.language = languages.current;
      save_options(opt);
    }
    reset();
    if (stack.size() > 1)
      stack.pop_back();
    if (page() == Language) center_choice = true;
    if (page() == Direct || page() == Edit)
      focus(81);
    if (page() == Servers)
      scroll = std::max(0, selected - 2);
  }
  static std::string tr(std::string_view key) {
    static const std::map<std::string_view, std::string_view> labels{
#include "menu_en.inc"
    };
    static const std::map<std::string_view, std::string_view> translation_keys{
        {"options", "options.title"}, {"language", "options.language.title"},
        {"done", "gui.done"}, {"back", "gui.back"}, {"inventory", "container.inventory"},
        {"online", "options.online.title"}, {"skin", "options.skinCustomisation.title"},
        {"sound", "options.sounds.title"}, {"video", "options.videoTitle"},
        {"access", "options.accessibility.title"}, {"chat", "options.chat.title"},
        {"controls", "controls.title"}, {"packs", "resourcePack.title"},
        {"pref.menuBlur", "options.accessibility.menu_background_blurriness"},
        {"pref.forceUnicode", "options.forceUnicodeFont"},
        {"pref.japaneseGlyphs", "options.japaneseGlyphVariants"},
        {"on", "options.on"}, {"off", "options.off"}, {"fontSettings", "options.font.title"},
        {"vsync", "options.vsync"}, {"fullscreen", "options.fullscreen"},
        {"fov", "options.fov"}, {"gui", "options.guiScale"},
        {"cancel", "gui.cancel"}, {"singleplayerTitle", "title.singleplayer"},
        {"pref.allowServerListing", "options.allowServerListing"},
        {"pref.realmsNotifications", "options.realmsNotifications"},
        {"pref.inGameNotification", "options.inGameNotification"},
        {"pref.sharePresence", "options.sharePresence"},
        {"pref.cape", "options.modelPart.cape"}, {"pref.jacket", "options.modelPart.jacket"},
        {"pref.leftSleeve", "options.modelPart.left_sleeve"},
        {"pref.rightSleeve", "options.modelPart.right_sleeve"},
        {"pref.leftLeg", "options.modelPart.left_pants_leg"},
        {"pref.rightLeg", "options.modelPart.right_pants_leg"},
        {"pref.hat", "options.modelPart.hat"}, {"pref.leftHand", "options.mainHand"},
        {"pref.master", "soundCategory.master"}, {"pref.music", "soundCategory.music"},
        {"pref.record", "soundCategory.record"}, {"pref.weather", "soundCategory.weather"},
        {"pref.block", "soundCategory.block"}, {"pref.hostile", "soundCategory.hostile"},
        {"pref.neutral", "soundCategory.neutral"}, {"pref.player", "soundCategory.player"},
        {"pref.ambient", "soundCategory.ambient"}, {"pref.voice", "soundCategory.voice"},
        {"pref.directionalAudio", "options.directionalAudio"},
        {"pref.musicToast", "options.musicToast"}, {"pref.renderDistance", "options.renderDistance"},
        {"pref.gamma", "options.gamma"}, {"pref.simulationDistance", "options.simulationDistance"},
        {"pref.smoothLighting", "options.ao"}, {"pref.particles", "options.particles"},
        {"pref.mipmaps", "options.mipmapLevels"}, {"pref.entityShadows", "options.entityShadows"},
        {"pref.entityDistance", "options.entityDistanceScaling"},
        {"pref.vignette", "options.vignette"}, {"pref.autosave", "options.autosaveIndicator"},
        {"pref.toggleCrouch", "key.sneak"}, {"pref.toggleAttack", "key.attack"},
        {"pref.toggleUse", "key.use"}, {"pref.autoJump", "options.autoJump"},
        {"pref.discrete", "options.discrete_mouse_scroll"},
        {"pref.invertMouse", "options.invertMouse"}, {"pref.invertX", "options.invertMouseX"},
        {"pref.invertY", "options.invertMouseY"},
        {"pref.chatColors", "options.chat.color"}, {"pref.chatLinks", "options.chat.links"},
        {"pref.chatLinksPrompt", "options.chat.links.prompt"},
        {"pref.chatOpacity", "options.chat.opacity"},
        {"pref.textBackgroundOpacity", "options.accessibility.text_background.chat"},
        {"pref.chatScale", "options.chat.scale"},
        {"pref.chatLineSpacing", "options.chat.line_spacing"},
        {"pref.chatWidth", "options.chat.width"},
        {"pref.chatHeightFocused", "options.chat.height.focused"},
        {"pref.chatHeightUnfocused", "options.chat.height.unfocused"},
        {"pref.autoSuggestions", "options.autoSuggestCommands"},
        {"pref.hideMatchedNames", "options.hideMatchedNames"},
        {"pref.reducedDebugInfo", "options.reducedDebugInfo"},
        {"pref.onlySecureChat", "options.onlyShowSecureChat"},
        {"pref.highContrast", "options.accessibility.high_contrast"},
        {"pref.backgroundForChatOnly", "options.accessibility.text_background.chat"},
        {"pref.chatDelay", "options.chat.delay"},
        {"pref.notificationTime", "options.notifications.display_time"},
        {"pref.viewBobbing", "options.viewBobbing"},
        {"pref.screenEffectScale", "options.screenEffectScale"},
        {"pref.fovEffectScale", "options.fovEffectScale"},
        {"pref.darknessEffectScale", "options.darknessEffectScale"},
        {"pref.damageTiltStrength", "options.damageTiltStrength"},
        {"pref.glintSpeed", "options.glintSpeed"},
        {"pref.glintStrength", "options.glintStrength"},
        {"pref.hideLightningFlashes", "options.hideLightningFlashes"},
        {"pref.hideSplashTexts", "options.hideSplashTexts"},
        {"pref.blockOutlines", "options.accessibility.high_contrast_block_outline"},
        {"mouse", "options.mouse_settings"}, {"keys", "controls.keybinds"},
        {"credits", "options.credits_and_attribution"}, {"servers", "multiplayer.title"}};
    const auto mapped = translation_keys.find(key);
    const auto fallback = labels.find(key);
    return languages.get(mapped == translation_keys.end() ? key : mapped->second,
                         fallback == labels.end() ? key : fallback->second);
  }
  static constexpr std::array<const char*, 30> titles{
      "title",   "options",  "online", "skin",   "sound",       "video",   "controls", "mouse",
      "keys",    "language", "chat",   "packs",  "access",      "horizon", "mods",     "credits",
      "fontSettings", "warning", "servers", "edit", "direct", "deleteTitle", "realms", "plans", "connect",
      "title.singleplayer", "createWorld.tab.game.title", "createWorld.preparing",
      "selectWorld.deleteButton", "options.worldOptions.title"};
  static constexpr std::array<const char*, 6> actions{"forward", "backward", "right",
                                                      "left",    "jump",     "sprint"};
  static constexpr std::array<const char*, 3> pack_names{"prompt", "enabled", "disabled"};
  static std::string get(const Tag& t, const char* key) {
    auto c = t.as_compound();
    if (!c || !c->contains(key))
      return {};
    auto v = std::get_if<std::string>(&c->at(key).value);
    return v ? *v : std::string{};
  }
  static constexpr auto file = "facile_servers.dat";
  void load() {
    entries.clear();
    selected = -1;
    scroll = 0;
    notice.clear();
    readable = true;
    std::ifstream in(file, std::ios::binary);
    if (!in && !std::filesystem::exists(file))
      return;
    auto root = facile::core::nbt::read_named(in);
    if (root && root->tag.as_compound()) {
      auto& data = *root->tag.as_compound();
      if (data.contains("servers") && data.at("servers").as_list()) {
        auto& list = *data.at("servers").as_list();
        if (std::all_of(list.begin(), list.end(),
                        [](const Tag& t) { return t.as_compound() != nullptr; })) {
          entries = list;
          return;
        }
      }
    }
    readable = false;
    notice = tr("readError");
  }
  bool commit(List next) {
    if (!readable)
      return false;
    auto bytes =
        facile::core::nbt::write_named({"", Tag::compound({{"servers", Tag::list(next)}})});
    if (bytes) {
      std::filesystem::path tmp = std::string(file) + ".tmp";
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(bytes->data()),
                static_cast<std::streamsize>(bytes->size()));
      out.close();
      std::error_code ec;
      if (out) {
        std::filesystem::rename(tmp, file, ec);
        if (!ec) {
          entries = std::move(next);
          return true;
        }
      }
    }
    notice = tr("writeError");
    return false;
  }
  bool valid() const {
    if (address.starts_with(".") || address.find("..") != std::string::npos || address.empty() ||
        address.size() > 255 || address.front() == '-' ||
        address.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_[]:") !=
            std::string::npos)
      return false;
    auto sep = address.find(':');
    if (address.front() == '[') {
      auto end = address.find(']');
      if (end == std::string::npos || end < 3 || sep > end)
        return false;
      if (end + 1 == address.size())
        return true;
      sep = end + 1;
      if (address[sep] != ':')
        return false;
    } else if (address.find_first_of("[]") != std::string::npos || sep == 0)
      return false;
    if (sep == std::string::npos)
      return true;
    auto port = address.substr(sep + 1);
    if (port.empty() || port.size() > 5 ||
        port.find_first_not_of("0123456789") != std::string::npos)
      return false;
    return std::stoi(port) > 0 && std::stoi(port) <= 65535;
  }
  bool has_selection() const {
    return selected >= 0 && selected < static_cast<int>(entries.size());
  }
  static std::int64_t num_field(const Tag& t, const char* key, std::int64_t fallback = 0) {
    const auto* c = t.as_compound();
    if (!c || !c->contains(key))
      return fallback;
    return std::visit(
        [](const auto& v) -> std::int64_t {
          using V = std::decay_t<decltype(v)>;
          if constexpr (std::is_integral_v<V>)
            return static_cast<std::int64_t>(v);
          else
            return 0;
        },
        c->at(key).value);
  }
  static std::string folder_for_name(const std::string& raw) {
    std::string out;
    for (unsigned char c : raw) {
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += static_cast<char>(c);
      else if (c >= 'A' && c <= 'Z') out += static_cast<char>(c - 'A' + 'a');
      else if (out.empty() || out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_')
      out.pop_back();
    return out.empty() ? "new_world" : out.substr(0, 48);
  }
  static std::int64_t parse_seed(std::string text) {
    const auto first = text.find_first_not_of(' ');
    if (first == std::string::npos)
      return std::chrono::steady_clock::now().time_since_epoch().count() ^
             (static_cast<std::int64_t>(SDL_GetPerformanceCounter()) * 0x9e3779b97f4a7c15LL);
    const auto last = text.find_last_not_of(' ');
    text = text.substr(first, last - first + 1);
    try {
      std::size_t used = 0;
      const auto value = std::stoll(text, &used);
      if (used == text.size())
        return value;
    } catch (...) {
    }
    std::int32_t hash = 0;
    for (unsigned char ch : text)
      hash = static_cast<std::int32_t>(static_cast<std::uint32_t>(hash) * 31U + ch);
    return hash;
  }
  static bool write_world_tag(const std::filesystem::path& dir, const Tag& meta) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
      return false;
    auto bytes = facile::core::nbt::write_named({"", meta});
    if (!bytes)
      return false;
    const auto tmp = dir / "facile_world.dat.tmp";
    const auto dst = dir / "facile_world.dat";
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(bytes->data()),
                static_cast<std::streamsize>(bytes->size()));
    }
    if (!std::filesystem::exists(tmp))
      return false;
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
      std::filesystem::remove(tmp, ec);
      return false;
    }
    return true;
  }
  void load_worlds() {
    entries.clear();
    selected = -1;
    scroll = last_scroll = 0;
    notice.clear();
    std::error_code ec;
    const std::filesystem::path root = "saves";
    std::filesystem::create_directories(root, ec);
    for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end;
         it.increment(ec)) {
      std::error_code dec;
      if (!it->is_directory(dec))
        continue;
      const auto meta_path = it->path() / "facile_world.dat";
      if (!std::filesystem::is_regular_file(meta_path, dec))
        continue;
      std::ifstream in(meta_path, std::ios::binary);
      auto root_tag = facile::core::nbt::read_named(in);
      if (!root_tag || !root_tag->tag.as_compound())
        continue;
      Tag meta = root_tag->tag;
      meta.as_compound()->operator[]("folder") = Tag::string(it->path().filename().string());
      if (!get(meta, "name").empty())
        entries.push_back(std::move(meta));
    }
    std::sort(entries.begin(), entries.end(), [](const Tag& a, const Tag& b) {
      return std::pair{get(a, "name"), get(a, "folder")} <
             std::pair{get(b, "name"), get(b, "folder")};
    });
  }
  void begin_launch(const Tag& meta) {
    launch_name = get(meta, "name");
    launch_folder = get(meta, "folder");
    launch_seed = num_field(meta, "seed", 0);
    launch_mode = static_cast<int>(num_field(meta, "mode", 0));
    preparing_start = std::chrono::steady_clock::now();
    push(Preparing);
  }
  void launch_selected() {
    if (has_selection())
      begin_launch(entries[selected]);
  }
  void create_world() {
    if (name.empty())
      name = tr("selectWorld.newWorld");
    std::string folder = folder_for_name(name);
    for (int suffix = 1; std::filesystem::exists(std::filesystem::path("saves") / folder) &&
                         suffix < 1000;
         ++suffix)
      folder = folder_for_name(name).substr(0, 40) + "-" + std::to_string(suffix);
    const std::int64_t seed = parse_seed(seed_text);
    Tag meta = Tag::compound({
        {"name", Tag::string(name)}, {"folder", Tag::string(folder)},
        {"seed", Tag::long_(seed)}, {"mode", Tag::int_(game_mode)},
        {"difficulty", Tag::int_(difficulty)}, {"cheats", Tag::byte(allow_cheats ? 1 : 0)},
        {"features", Tag::byte(map_features ? 1 : 0)}, {"bonus", Tag::byte(bonus_items ? 1 : 0)}});
    if (!write_world_tag(std::filesystem::path("saves") / folder, meta)) {
      notice = tr("writeError");
      return;
    }
    begin_launch(meta);
  }
  void reorder(int delta) {
    int dst = selected + delta;
    if (!has_selection() || dst < 0 || dst >= static_cast<int>(entries.size()))
      return;
    auto next = entries;
    std::swap(next[selected], next[dst]);
    if (commit(std::move(next)))
      selected = dst;
  }
  void join() {
    const char* path = SDL_getenv("FACILE_HORIZON_CLIENT");
    if (!path || !*path || !valid()) {
      notice = tr("clientMissing");
      return;
    }
    const char* args[]{path, "--server", address.c_str(), nullptr};
    auto process = SDL_CreateProcess(args, false);
    if (!process) {
      notice = tr("launchError");
      return;
    }
    SDL_DestroyProcess(process);
    back();
    notice = tr("launched");
  }
  static std::string shorten(std::string s, float width, const Font& f) {
    if (f.width(s) <= width)
      return s;
    while (!s.empty() && f.width(s) + f.width("...") > width)
      s.resize(previous_char(s, s.size()));
    return s + "...";
  }
  int scale() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    return facile::ui::calculate_scale(w, h);
  }
  static constexpr int key_base = 300;
  struct Preference {
    Page owner;
    const char* key;
    int initial, low, high;
    bool active;
  };
  static constexpr Preference prefs[] = {
      {Online, "allowServerListing", 1, 0, 1, false},
      {Online, "realmsNotifications", 1, 0, 1, false},
      {Online, "inGameNotification", 1, 0, 1, false},
      {Online, "sharePresence", 1, 0, 1, false},
      {Skin, "cape", 1, 0, 1, false},
      {Skin, "jacket", 1, 0, 1, false},
      {Skin, "leftSleeve", 1, 0, 1, false},
      {Skin, "rightSleeve", 1, 0, 1, false},
      {Skin, "leftLeg", 1, 0, 1, false},
      {Skin, "rightLeg", 1, 0, 1, false},
      {Skin, "hat", 1, 0, 1, false},
      {Skin, "skin3d", 0, 0, 1, false},
      {Skin, "leftHand", 0, 0, 1, false},
      {Sound, "master", 100, 0, 100, false},
      {Sound, "music", 100, 0, 100, false},
      {Sound, "record", 100, 0, 100, false},
      {Sound, "weather", 100, 0, 100, false},
      {Sound, "block", 100, 0, 100, false},
      {Sound, "hostile", 100, 0, 100, false},
      {Sound, "neutral", 100, 0, 100, false},
      {Sound, "player", 100, 0, 100, false},
      {Sound, "ambient", 100, 0, 100, false},
      {Sound, "voice", 100, 0, 100, false},
      {Sound, "subtitles", 0, 0, 1, false},
      {Sound, "directionalAudio", 0, 0, 1, false},
      {Sound, "musicToast", 1, 0, 1, false},
      {Video, "renderDistance", 2, 2, 8, true},
      {Video, "gamma", 50, 0, 100, false},
      {Video, "simulationDistance", 2, 2, 8, false},
      {Video, "smoothLighting", 1, 0, 1, false},
      {Video, "clouds", 1, 0, 1, false},
      {Video, "particles", 1, 0, 1, false},
      {Video, "mipmaps", 4, 0, 4, false},
      {Video, "entityShadows", 1, 0, 1, false},
      {Video, "entityDistance", 100, 0, 100, false},
      {Video, "menuBlur", 5, 0, 10, true},
      {Video, "vignette", 1, 0, 1, false},
      {Video, "autosave", 1, 0, 1, false},
      {Controls, "toggleCrouch", 0, 0, 1, false},
      {Controls, "toggleAttack", 0, 0, 1, false},
      {Controls, "toggleUse", 0, 0, 1, false},
      {Controls, "autoJump", 0, 0, 1, false},
      {Controls, "quitShortcuts", 1, 0, 1, false},
      {Controls, "operatorItems", 0, 0, 1, false},
      {Mouse, "wheel", 1, 1, 10, true},
      {Mouse, "discrete", 0, 0, 1, true},
      {Mouse, "cursor", 1, 0, 1, false},
      {Chat, "chatColors", 1, 0, 1, false},
      {Chat, "chatLinks", 1, 0, 1, false},
      {Chat, "chatLinksPrompt", 1, 0, 1, false},
      {Chat, "chatOpacity", 100, 0, 100, false},
      {Chat, "textBackgroundOpacity", 50, 0, 100, false},
      {Chat, "chatScale", 100, 0, 100, false},
      {Chat, "chatLineSpacing", 0, 0, 100, false},
      {Chat, "chatWidth", 100, 0, 100, false},
      {Chat, "chatHeightFocused", 100, 0, 100, false},
      {Chat, "chatHeightUnfocused", 40, 0, 100, false},
      {Chat, "autoSuggestions", 1, 0, 1, false},
      {Chat, "hideMatchedNames", 0, 0, 1, false},
      {Chat, "reducedDebugInfo", 0, 0, 1, true},
      {Chat, "onlySecureChat", 0, 0, 1, false},
      {Chat, "saveChatDrafts", 1, 0, 1, false},
      {Accessibility, "subtitles", 0, 0, 1, false},
      {Accessibility, "highContrast", 0, 0, 1, false},
      {Accessibility, "menuBlur", 5, 0, 10, true},
      {Accessibility, "textBackgroundOpacity", 50, 0, 100, false},
      {Accessibility, "backgroundForChatOnly", 1, 0, 1, false},
      {Accessibility, "chatOpacity", 100, 0, 100, false},
      {Accessibility, "chatLineSpacing", 0, 0, 100, false},
      {Accessibility, "chatDelay", 0, 0, 10, false},
      {Accessibility, "notificationTime", 5, 0, 10, false},
      {Accessibility, "viewBobbing", 1, 0, 1, false},
      {Accessibility, "screenEffectScale", 100, 0, 100, false},
      {Accessibility, "fovEffectScale", 100, 0, 100, false},
      {Accessibility, "darknessEffectScale", 100, 0, 100, false},
      {Accessibility, "damageTiltStrength", 100, 0, 100, false},
      {Accessibility, "glintSpeed", 50, 0, 100, false},
      {Accessibility, "glintStrength", 75, 0, 100, false},
      {Accessibility, "hideLightningFlashes", 0, 0, 1, false},
      {Accessibility, "monoLogo", 0, 0, 1, false},
      {Accessibility, "hideSplashTexts", 0, 0, 1, false},
      {Accessibility, "narratorHotkey", 1, 0, 1, false},
      {Accessibility, "rotateWithMinecarts", 0, 0, 1, false},
      {Accessibility, "blockOutlines", 0, 0, 1, false},
      {Horizon, "showDebug", 0, 0, 1, true},
      {Horizon, "hideCrosshair", 0, 0, 1, true},
      {FontSettings, "forceUnicode", 0, 0, 1, false},
      {FontSettings, "japaneseGlyphs", 0, 0, 1, false},
  };
  int value(const Preference& row) const {
    return std::clamp(opt.preference(row.key, row.initial), row.low, row.high);
  }
  std::vector<std::string> files;
  void refresh_files() {
    files.clear();
    std::error_code ec;
    const auto folder = page() == Mods ? "mods" : "resourcepacks";
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
      auto ext = it->path().extension();
      if (it->is_directory(ec) || ext == ".zip" ||
          (page() == Mods && (ext == ".hmod" || ext == ".dll"))) {
        auto bytes = it->path().filename().u8string();
        files.emplace_back(bytes.begin(), bytes.end());
      }
    }
    std::sort(files.begin(), files.end());
  }
  void change_setting(int id) {
    if (id == 800 || id == 801) {
      scroll = std::clamp(scroll + (id == 800 ? -1 : 1), 0, last_scroll);
      return;
    }
    if (id == 802) {
      refresh_files();
      return;
    }
    if (id == 803 || id == 804) {
      if (!SDL_OpenURL(id == 803 ? "https://github.com/horizon-rust/horizon/blob/main/LICENSE"
                                 : "https://github.com/horizon-rust/horizon/graphs/contributors"))
        notice = tr("websiteError");
      return;
    }
    const int index = id - 400;
    if (index < 0 || index >= static_cast<int>(std::size(prefs)) || prefs[index].owner != page())
      return;
    const auto& row = prefs[index];
    const int next = value(row) + (row.high == 100 ? 5 : 1);
    opt.preferences[row.key] = next > row.high ? row.low : next;
    save_options(opt);
  }
  template <class Button, class Center>
  void draw_settings(int height, float cx, const Button& button, const Center& center) {
    const auto p = page();
    const float bottom = static_cast<float>(height);
    if (p == Servers && entries.empty() && notice.empty())
      center(tr("emptyServers"), bottom / 2 - 15, false);
    if (p == Credits) {
      center(tr("project"), 45);
      center(tr("about"), 63, false);
      button(804, tr("contributors"), cx - 105, 90, 210);
      button(803, tr("license"), cx - 105, 118, 210);
      return;
    }
    if (p == Mods || p == Packs) {
      center(tr("filesOnly"), p == Packs ? 27.F : 42.F, false);
      button(802, tr("refresh"), cx - 75, 56, 150);
      if (files.empty())
        center(tr(p == Mods ? "emptyMods" : "emptyPacks"), 94, false);
      const int cap = std::max(1, (height - 147) / 14);
      last_scroll = std::max(0, static_cast<int>(files.size()) - cap);
      scroll = std::min(scroll, last_scroll);
      for (int i = 0; i < cap && scroll + i < static_cast<int>(files.size()); ++i)
        center(shorten(files[scroll + i], 296, font), 88.F + 14.F * static_cast<float>(i));
    } else {
      const float y = p == Video || p == Controls           ? 92.F
                      : p == Mouse                          ? 116.F
                      : p == Accessibility                  ? 68.F
                                                            : 38.F;
      std::vector<int> shown;
      for (int i = 0; i < static_cast<int>(std::size(prefs)); ++i)
        if (prefs[i].owner == p)
          shown.push_back(i);
      if (shown.empty())
        return;
      int cap = std::max(1, static_cast<int>((bottom - y - 69) / 24)) * 2;
      last_scroll = (static_cast<int>(shown.size()) - 1) / cap;
      scroll = std::min(scroll, last_scroll);
      bool stored = false;
      for (int j = 0; j < cap && scroll * cap + j < static_cast<int>(shown.size()); ++j) {
        int i = shown[scroll * cap + j];
        auto& row = prefs[i];
        int v = value(row);
        auto suffix =
            std::string(": ") + (row.high == 1 ? tr(v ? "on" : "off")
                                               : std::to_string(v) + (row.high == 100 ? "%" : ""));
        auto key = tr(std::string("pref.") + row.key);
        if (!row.active) {
          key = "* " + key;
          stored = true;
        }
        button(400 + i, shorten(key, 142 - font.width(suffix), font) + suffix,
               cx - 154 + static_cast<float>(j % 2) * 158, y + static_cast<float>(j / 2) * 24, 150,
               true, preference_slider(400 + i) ? static_cast<float>(v) / row.high : -1.F);
      }
      if (stored)
        center(tr("stored"), bottom - 67, false);
    }
    if (last_scroll > 0) {
      button(800, "<", cx - 80, bottom - 54, 36, scroll > 0);
      center(std::to_string(scroll + 1) + " / " + std::to_string(last_scroll + 1), bottom - 48);
      button(801, ">", cx + 44, bottom - 54, 36, scroll < last_scroll);
    }
  }
  static std::size_t previous_char(const std::string& s, std::size_t pos) {
    const char* p = s.data() + pos;
    SDL_StepBackUTF8(s.data(), &p);
    return static_cast<std::size_t>(p - s.data());
  }
  static std::size_t next_char(const std::string& s, std::size_t pos) {
    const char* p = s.data() + pos;
    SDL_StepUTF8(&p, nullptr);
    return static_cast<std::size_t>(p - s.data());
  }
  std::vector<int> filtered_languages() const {
    std::vector<int> matches;
    for (int i = 0; i < static_cast<int>(languages.rows.size()); ++i) {
      const auto& row = languages.rows[i];
      if (query.empty() || SDL_strcasestr(row.label.c_str(), query.c_str()) ||
          SDL_strcasestr(row.code.c_str(), query.c_str()))
        matches.push_back(i);
    }
    return matches;
  }
  template<class Fill, class Button, class Center>
  void draw_languages(Scene& scene, int hover, float cx, const Fill& fill, const Button& button,
                      const Center& center) {
    using namespace facile::ui;
    constexpr int top = 36;
    language_width = scene.width;
    language_height = std::max(1, scene.height - 53 - top);
    const float bottom = float(top + language_height), w = float(scene.width);
    scene.list_top = top;
    scene.list_bottom = top + language_height;
    center(tr("language"), 4);
    scene.buttons.push_back({query, cx - 100, 17, 200, 15, search_id, true});
    fill(cx - 100, 17, 200, 15, field == search_id || hover == search_id ? 1.F : .22F);
    fill(cx - 99, 18, 198, 13, 0);
    if (query.empty() && field != search_id) {
      detail::add_text(font, scene.quads, tr("gui.language.search"), cx - 96, 21, false);
    } else if (!query.empty()) {
      std::string shown = query;
      if (field == search_id) shown.insert(caret, "|");
      std::size_t start = 0;
      while (start < caret && font.width(shown.substr(start, caret - start + 1)) > 191)
        start = next_char(shown, start);
      detail::add_text(font, scene.quads, shorten(shown.substr(start), 192, font), cx - 96, 21);
    }
    const auto matches = filtered_languages();
    const int count = static_cast<int>(matches.size());
    const int content = count * 18 + 8;
    last_scroll = std::max(0, content - language_height);
    if (center_choice) {
      center_choice = false;
      for (int i = 0; i < count; ++i)
        if (languages.rows[matches[i]].code == choice) scroll = i * 18 + 9 - language_height / 2;
    }
    scroll = std::clamp(scroll, 0, last_scroll);
    for (int i = 0; i < count; ++i) {
      const float y = float(top + 4 + i * 18 - scroll);
      if (y >= bottom || y + 18 <= top) continue;
      const auto& row = languages.rows[matches[i]];
      const int id = row_id + matches[i];
      const float first = std::max(float(top), y), last = std::min(bottom, y + 18);
      scene.buttons.push_back({row.label, cx - 135, first, 270, last - first, id, true});
      if (row.code == choice) {
        fill(cx - 135, first, 270, last - first, field == search_id ? .216F : 1.F);
        const float inner = std::max(float(top), y + 1);
        const float end = std::min(bottom, y + 17);
        if (end > inner) fill(cx - 134, inner, 268, end - inner, 0);
      } else if (hover == id) {
        fill(cx - 135, first, 270, last - first, 1, .08F);
      }
      const auto begin = scene.quads.size();
      center(shorten(facile::core::bidi::visual_str(row.label, false), 268, font), y + 5);
      // Crop the first and last visible glyphs together with their texture coordinates.
      for (auto j = begin; j < scene.quads.size(); ++j) {
        auto& quad = scene.quads[j];
        const float dy = (quad.v1 - quad.v0) / quad.h;
        const float lo = std::max(float(top), quad.y), hi = std::min(bottom, quad.y + quad.h);
        quad.v0 += (lo - quad.y) * dy;
        quad.v1 = quad.v0 + std::max(0.F, hi - lo) * dy;
        quad.y = lo;
        quad.h = std::max(0.F, hi - lo);
      }
    }
    if (last_scroll > 0) {
      thumb_height = std::min(language_height - 1, std::max(32, language_height * language_height / content));
      thumb_y = top + (language_height - thumb_height) * scroll / last_scroll;
      fill(cx + 143, top, 6, float(language_height), 0);
      fill(cx + 143, float(thumb_y), 6, float(thumb_height), .216F);
      fill(cx + 143, float(thumb_y), 5, float(thumb_height - 1), .527F);
    }
    const auto warning = shorten(notice.empty() ? tr("options.languageAccuracyWarning") : notice, w - 8, font);
    const float x = cx - std::ceil(font.width(warning) / 2);
    detail::add_glyphs(font, scene.quads, warning, x + 1, bottom + 9, .0273F);
    detail::add_glyphs(font, scene.quads, warning, x, bottom + 8, .491F);
    button(100 + FontSettings, tr("options.font"), cx - 154, bottom + 25, 150);
    button(20, tr("done"), cx + 4, bottom + 25, 150);
  }
  bool language_input(const SDL_Event& e, int& keyboard) {
    if (e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) grab_y = -1;
    if (last_scroll > 0 && ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) ||
                            (e.type == SDL_EVENT_MOUSE_MOTION && grab_y >= 0))) {
      int ww = 0, wh = 0;
      if (!SDL_GetWindowSize(window, &ww, &wh) || ww <= 0 || wh <= 0) return false;
      const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
      const int y = int((down ? e.button.y : e.motion.y) * (language_height + 89) / wh);
      if (down) {
        const int x = int(e.button.x * language_width / ww) - language_width / 2;
        if (x < 143 || x >= 149 || y < 36 || y >= 36 + language_height) return false;
        grab_y = y >= thumb_y && y < thumb_y + thumb_height ? y - thumb_y : thumb_height / 2;
        focus(-1);
      }
      const int range = language_height - thumb_height;
      scroll = std::clamp(y - grab_y - 36, 0, range) * last_scroll / range;
      keyboard = -1;
      return true;
    }
    if (e.type != SDL_EVENT_KEY_DOWN) return false;
    const auto k = e.key.key;
    if (k == SDLK_PAGEUP || k == SDLK_PAGEDOWN) {
      scroll = std::clamp(scroll + (k == SDLK_PAGEUP ? -1 : 1) * language_height, 0, last_scroll);
      keyboard = -1;
      return true;
    }
    if (k == SDLK_UP || k == SDLK_DOWN) {
      const auto matches = filtered_languages();
      if (matches.empty()) return true;
      int index = 0;
      for (int i = 0; i < static_cast<int>(matches.size()); ++i) {
        if (languages.rows[matches[i]].code != choice) continue;
        index = std::clamp(i + (k == SDLK_UP ? -1 : 1), 0, static_cast<int>(matches.size()) - 1);
        break;
      }
      keyboard = row_id + matches[index];
      activate(keyboard);
      scroll = std::clamp(scroll, std::max(0, index * 18 + 22 - language_height), index * 18 + 4);
      return true;
    }
    if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && (field == search_id || keyboard >= row_id)) {
      const auto matches = filtered_languages();
      if (!matches.empty() && !e.key.repeat) {
        if (field == search_id && !query.empty()) activate(row_id + matches.front());
        else if (keyboard >= row_id) activate(keyboard);
        back();
        keyboard = -1;
      }
      return true;
    }
    return false;
  }
  Scene draw(int width, int height, int hover) {
    using namespace facile::ui;
    Scene scene;
    scene.width = width;
    scene.height = height;
    const float w = static_cast<float>(width), h = static_cast<float>(height),
                cx = std::floor(w / 2), q = std::floor(h / 4);
    const auto fill = [&](float x, float y, float bw, float bh, float gray, float alpha = 1.0f) {
      scene.quads.push_back({Texture::White, x, y, bw, bh, 0, 0, 1, 1, gray, gray, gray, alpha});
    };
    const auto label = [&](const std::string& s, float x, float y, bool bright = true) {
      detail::add_text(font, scene.quads, s, x, y, bright);
    };
    const auto center = [&](const std::string& s, float y, bool bright = true) {
      label(s, cx - std::floor(font.width(s) / 2), y, bright);
    };
    const auto wrap = [&](const std::string& s, float width_limit) {
      std::istringstream words(s);
      std::string word;
      std::vector<std::string> lines(1);
      while (words >> word) {
        if (!lines.back().empty() && font.width(lines.back() + " " + word) > width_limit)
          lines.emplace_back();
        if (!lines.back().empty())
          lines.back() += ' ';
        lines.back() += word;
      }
      return lines;
    };
    const auto button = [&](int id, std::string s, float x, float y, float bw, bool enabled = true,
                            float value = -1.0F) {
      const bool hot = enabled && hover == id;
      scene.buttons.push_back({s, x, y, bw, 20, id, enabled});
      if (value >= 0) {
        fill(x, y, bw, 20, hot ? 1.0F : 0.16F);
        fill(x + 1, y + 1, bw - 2, 18, 0.015F);
        detail::add_button(scene.quads, hot ? Texture::ButtonHighlighted : Texture::Button,
                           x + std::floor(value * (bw - 8)), y, 8, 20);
      } else {
        detail::add_button(scene.quads, hot ? Texture::ButtonHighlighted : Texture::Button, x, y,
                           bw, 20);
        if (!enabled)
          fill(x, y, bw, 20, 0, 0.75F);
      }
      s = shorten(s, bw - 5, font);
      label(s, x + std::floor(bw / 2) - std::floor(font.width(s) / 2), y + 6, enabled);
    };
    const auto box = [&](int id, const std::string& s, float y) {
      scene.buttons.push_back({s, cx - 100, y, 200, 20, id, true});
      fill(cx - 100, y, 200, 20, field == id || hover == id ? 1.0F : 0.25F);
      fill(cx - 99, y + 1, 198, 18, 0);
      auto shown = s;
      if (field == id) {
        shown.insert(caret, "|");
        std::size_t start = 0;
        while (start < caret && font.width(shown.substr(start, caret - start + 1)) > 189)
          ++start;
        shown.erase(0, start);
      }
      while (!shown.empty() && font.width(shown) > 192)
        shown.pop_back();
      label(shown, cx - 96, y + 6);
    };
    const auto input_box = [&](int id, const std::string& s, float bx, float by, float bw,
                               const std::string& placeholder, bool enabled = true) {
      const bool focused = field == id && enabled;
      scene.buttons.push_back({s, bx, by, bw, 20, id, enabled});
      fill(bx, by, bw, 20, focused || hover == id ? 1.0F : 0.25F);
      fill(bx + 1, by + 1, bw - 2, 18, 0);
      std::string shown = s;
      const bool hint = shown.empty() && !focused && !placeholder.empty();
      if (hint)
        shown = placeholder;
      if (focused) {
        shown.insert(std::min(caret, shown.size()), "|");
        std::size_t start = 0;
        while (start < caret && font.width(shown.substr(start, caret - start + 1)) > bw - 11)
          ++start;
        shown.erase(0, start);
      }
      while (!shown.empty() && font.width(shown) > bw - 8)
        shown.pop_back();
      label(shown, bx + 4, by + 6, enabled && !hint);
    };
    const auto state = [&](const char* k, bool on) { return tr(k) + ": " + tr(on ? "on" : "off"); };
    const Page p = page();
    if (p == Language) {
      draw_languages(scene, hover, cx, fill, button, center);
      return scene;
    }
    if (p == WorldOptions) {
      center(tr(titles[WorldOptions]), 12);
      const float left = cx - 154.0F, right = left + 158.0F, top = 33.0F;
      const auto heading = [&](const char* key, float y) {
        const auto title = tr(key);
        const float tx = cx - std::floor(font.width(title) / 2.0F);
        label(title, tx, top + y, true);
        label(title, tx + 1.0F, top + y, true);
        fill(tx, top + y + 9.0F, font.width(title), 1.0F, 1.0F);
      };
      heading("options.worldOptions.general.title", 8.0F);
      const auto mode_key = [](int mode) {
        constexpr const char* modes[]{"selectWorld.gameMode.survival", "selectWorld.gameMode.creative",
                                      "selectWorld.gameMode.adventure", "selectWorld.gameMode.spectator"};
        return modes[mode & 3];
      };
      const auto value = [&](const char* key, const std::string& shown) {
        return tr(key) + ": " + shown;
      };
      button(30, value("options.worldOptions.game_mode", tr(mode_key(world_default_mode))),
             left, top + 29.0F, 308.0F, world_cheats && !world_hardcore);
      button(31, value("options.worldOptions.personal_game_mode", tr(mode_key(world_personal_mode))),
             left, top + 53.0F, 308.0F, world_cheats && !world_hardcore);
      button(32, state("selectWorld.allowCommands", world_cheats), left, top + 77.0F, 150.0F);
      constexpr const char* difficulties[]{"options.difficulty.peaceful", "options.difficulty.easy",
                                            "options.difficulty.normal", "options.difficulty.hard"};
      button(33, value("options.difficulty", tr(difficulties[world_difficulty & 3])),
             right, top + 77.0F, 130.0F, !world_hardcore && !world_difficulty_locked);
      button(34, "", right + 130.0F, top + 77.0F, 20.0F,
             !world_hardcore && !world_difficulty_locked);
      const std::string lock_sprite = std::string("gui/sprites/widget/") +
          (world_locked ? "locked" : "unlocked") + "_button" +
          (hover == 34 ? "_highlighted" : "");
      auto* icon = facile::app::g_sprites.find(lock_sprite);
      if (!icon) icon = facile::app::g_sprites.find(
          std::string("gui/sprites/widget/") + (world_locked ? "locked" : "unlocked") + "_button");
      if (icon) {
        scene.quads.push_back({Texture::SpriteAtlas, right + 132.0F, top + 79.0F, 16.0F, 16.0F,
                               icon->uv[0], icon->uv[1], icon->uv[2], icon->uv[3]});
      }
      button(35, tr("editGamerule.inGame.button"), left, top + 101.0F, 150.0F,
             world_cheats && !world_hardcore);
      button(36, tr("restrictions_screen.button"), right, top + 101.0F, 150.0F);
      heading("options.worldOptions.multiplayer.title", 145.0F);
      button(37, state("menu.multiplayerOptions.lan", world_lan), left, top + 166.0F, 150.0F);
      input_box(world_port_id, world_port, left + 158.0F, top + 166.0F, 150.0F,
                world_lan ? "25565" : tr("lanServer.port"), world_lan);
      button(38, state("options.worldOptions.guest.command_access",
                       world_guest_commands && world_lan && world_cheats),
             left, top + 190.0F, 150.0F, world_lan && world_cheats);
      button(39, state("options.worldOptions.guest.force_game_mode", world_force || !world_lan),
              right, top + 190.0F, 150.0F,
              world_lan && !(world_guest_commands && world_cheats) && !world_hardcore);
      const float footer_y = h - 27.0F;
      const bool changed = world_default_mode != world_initial_default_mode ||
           world_personal_mode != world_initial_personal_mode || world_difficulty != world_initial_difficulty ||
           world_locked != world_initial_locked ||
          world_cheats != world_initial_cheats || world_lan != world_initial_lan ||
          world_guest_commands != world_initial_guest_commands || world_force != world_initial_force ||
          world_port != world_initial_port;
      const auto parsed_port = world_port.empty() ? 25565L : std::strtol(world_port.c_str(), nullptr, 10);
      const bool valid_port = !world_lan ||
          (parsed_port >= 1024 && parsed_port <= 65535);
      button(40, tr("menu.multiplayerOptions.applyChanges"), left, footer_y, 150.0F,
             changed && valid_port);
      button(41, tr("cancel"), left + 158.0F, footer_y, 150.0F);
      return scene;
    }
    if (p == Servers) {
      scene.list_top = 33;
      scene.list_bottom = height - 60;
    } else if (p == Singleplayer) {
      scene.list_top = 33;
      scene.list_bottom = height - 64;
    } else if (p == CreateWorld) {
      scene.list_top = 24;
      scene.list_bottom = height - 33;
    } else if (p == Packs) {
      scene.list_top = 49;
      scene.list_bottom = height - 33;
      scene.list_width = 200;
      scene.list_gap = 30;
    } else if (p >= Online && p <= FontSettings && p != Credits) {
      scene.list_top = p == Video || p == Controls || p == Keys || p == Mods ? 38 : 33;
      scene.list_bottom = height - 33;
    }
    if (p != Warning && p != Delete && p != DeleteWorld && p != CreateWorld && p != Preparing)
      center(tr(p == Edit && editing < 0 ? "add" : titles[p]), p == Edit     ? 17.F
                                                               : p == Direct ? 20.F
                                                                             : 12.F);
    if (p >= Options && p <= FontSettings)
      button(20, tr("done"), cx - 100, h - 27, 200);
    if (p == Options) {
      button(10, tr("fov") + ": " + std::to_string(static_cast<int>(opt.fov_degrees)), cx - 154, 29,
             150, true, (opt.fov_degrees - 30) / 80);
      button(100 + Online, tr("online") + "...", cx + 4, 29, 150);
      constexpr Page pages[]{Skin,  Sound,         Video,   Controls, Language, Chat,
                             Packs, Accessibility, Horizon, Mods,     Credits};
      const float y = std::max(53.F, std::min(91.F, h - 33 - 6 * 24));
      int i = 0;
      for (Page item : pages) {
        const std::string caption = tr(titles[item]);
        button(100 + item, caption.ends_with('.') ? caption : caption + "...",
               cx - 154 + (i % 2) * 158.F, y + (i / 2) * 24.F, 150);
        ++i;
      }
    } else if (p == Video) {
      button(12, tr("fps") + ": " + (opt.max_fps ? std::to_string(opt.max_fps) : tr("unlimited")),
             cx - 154, 42, 150);
      button(13, state("vsync", opt.vsync), cx + 4, 42, 150);
      button(14, tr("gui") + ": " + (opt.gui ? std::to_string(opt.gui) : tr("auto")), cx - 154, 66,
             150);
      button(15, state("fullscreen", opt.fullscreen), cx + 4, 66, 150);
    } else if (p == Controls) {
      button(100 + Mouse, tr("mouse") + "...", cx - 154, 42, 150);
      button(100 + Keys, tr("keys") + "...", cx + 4, 42, 150);
      button(21, state("toggleSprint", opt.toggle_sprint), cx + 4, 66, 150);
    } else if (p == Mouse) {
      button(11,
             tr("sensitivity") + ": " + std::to_string(std::lround(opt.mouse_sensitivity * 20000)) +
                 "%",
             cx - 154, 42, 150, true, (opt.mouse_sensitivity - 0.0005F) / 0.0095F);
      button(16, state("invertX", opt.invert_x), cx + 4, 66, 150);
      button(17, state("invertY", opt.invert_y), cx - 154, 90, 150);
    } else if (p == Keys) {
      for (int i = 0; i < 6; ++i) {
        float y = 40 + i * 24.F;
        label(tr(actions[i]), cx - 151, y + 6);
        auto key = opt.keys[i];
        std::string cap = key == SDL_SCANCODE_UNKNOWN ? tr("unbound") : SDL_GetScancodeName(key);
        if (binding == i)
          cap = "> " + cap + " <";
        else if (key != SDL_SCANCODE_UNKNOWN &&
                 std::count(opt.keys.begin(), opt.keys.end(), key) > 1)
          cap = "! " + cap;
        button(key_base + i, cap, cx - 15, y, 105);
        button(310 + i, tr("reset"), cx + 94, y, 60, key != FacileOptions::defaults[i]);
      }
      button(320, tr("resetAll"), cx - 100, 182, 200, opt.keys != FacileOptions::defaults);
    } else if (p == Warning) {
      const auto lines = wrap(tr("safety"), w - 108);
      const float len = 9.F * static_cast<float>(lines.size());
      const float y = std::floor((h - 102 - len) / 2);
      center(tr("warning"), y);
      fill(50, y + 29, w - 100, len + 8, 0.25F);
      fill(51, y + 30, w - 102, len + 6, 0);
      float row = y + 33;
      for (auto& line : lines) {
        label(line, 54, row);
        row += 9;
      }
      const float bw = font.width(tr("skip")) + 24;
      const float x = cx - std::floor(bw / 2);
      scene.buttons.push_back({tr("skip"), x, y + 57 + len, bw, 17, 72, true});
      fill(x, y + 57 + len, 17, 17, hover == 72 ? 1.F : 0.35F);
      fill(x + 1, y + 58 + len, 15, 15, 0);
      if (checked)
        label("X", x + 5, y + 62 + len);
      label(tr("skip"), x + 21, y + 62 + len);
      button(70, tr("proceed"), cx - 154, y + 82 + len, 150);
      button(71, tr("back"), cx + 4, y + 82 + len, 150);
    } else if (p == Servers) {
      const float x = cx - 154;
      const int count = static_cast<int>(entries.size());
      const int visible = std::max(1, (height - 97) / 36);
      last_scroll = std::max(0, count - visible);
      scroll = std::clamp(scroll, 0, last_scroll);
      for (int i = scroll; i < std::min(count, scroll + visible); ++i) {
        float y = 35 + (i - scroll) * 36.F;
        auto title = get(entries[i], "name");
        scene.buttons.push_back({title, cx - 152, y, 305, 36, 1000 + i, true});
        if (i == selected || hover == 1000 + i) {
          fill(cx - 152, y, 305, 36, i == selected ? 1.F : 0.3F);
          fill(cx - 151, y + 1, 303, 34, 0);
        }
        label(shorten(title, 255, font), cx - 116, y + 5);
        label(shorten(get(entries[i], "ip"), 255, font), cx - 116, y + 19, false);
      }
      if (last_scroll > 0) {
        fill(cx + 161, 33, 4, h - 93, 0);
        float size = (h - 93) * static_cast<float>(visible) / static_cast<float>(count);
        fill(cx + 161,
             33 + (h - 93 - size) * static_cast<float>(scroll) / static_cast<float>(last_scroll), 4,
             size, 0.5F);
      }
      bool saved = has_selection();
      button(40, tr("join"), x, h - 52, 100, saved);
      button(41, tr("direct"), x + 104, h - 52, 100);
      button(42, tr("add"), x + 208, h - 52, 100, readable);
      button(43, tr("modify"), x, h - 28, 74, saved);
      button(44, tr("delete"), x + 78, h - 28, 74, saved);
      button(45, tr("refresh"), x + 156, h - 28, 74);
      button(46, tr("back"), x + 234, h - 28, 74);
    } else if (p == Edit || p == Direct) {
      if (p == Edit) {
        label(tr("name"), cx - 100, 53);
        box(80, name, 66);
        label(tr("address"), cx - 100, 94);
        box(81, address, 106);
        button(60, tr("resource") + ": " + tr(pack_names[packs]), cx - 100, q + 72, 200);
        button(50, tr("done"), cx - 100, q + 114, 200, valid() && !name.empty());
        button(51, tr("cancel"), cx - 100, q + 138, 200);
      } else {
        label(tr("address"), cx - 100, 100);
        box(81, address, 116);
        button(52, tr("join"), cx - 100, q + 108, 200, valid());
        button(53, tr("cancel"), cx - 100, q + 132, 200);
      }
    } else if (p == Delete) {
      center(tr("deleteTitle"), h / 2 - 35);
      center(shorten(name, 280, font), h / 2 - 14, false);
      button(58, tr("delete"), cx - 152, h / 2 + 10, 150);
      button(59, tr("cancel"), cx + 2, h / 2 + 10, 150);
    } else if (p == Realms || p == Plans) {
      button(14, tr("joinRealm"), cx - 154, 12, 78, false);
      button(15, "@", cx + 110, 12, 20, false);
      button(16, "!", cx + 134, 12, 20, false);
      float y = h / 2 - 10;
      for (auto& line : wrap(tr(p == Realms ? "signIn" : "planInfo"), 308)) {
        center(line, y, false);
        y += 10;
      }
      if (p == Realms) {
        button(13, tr("plans"), cx - 102, h - 31, 100);
        button(2, tr("back"), cx + 2, h - 31, 100);
      } else {
        button(90, tr("website"), cx - 154, h - 27, 150);
        button(2, tr("back"), cx + 4, h - 27, 150);
      }
    } else if (p == Connect) {
      center(shorten(address, 300, font), h / 2 - 30);
      float y = h / 2 - 10;
      for (auto& line :
           wrap(tr(SDL_getenv("FACILE_HORIZON_CLIENT") ? "handoff" : "clientMissing"), 300)) {
        center(line, y, false);
        y += 10;
      }
      button(91, tr("launch"), cx - 154, h - 40, 150,
             SDL_getenv("FACILE_HORIZON_CLIENT") && valid());
      button(92, tr("back"), cx + 4, h - 40, 150);
    } else if (p == Singleplayer) {
      const int count = static_cast<int>(entries.size());
      const int visible = std::max(1, (height - 101) / 36);
      last_scroll = std::max(0, count - visible);
      scroll = std::clamp(scroll, 0, last_scroll);
      for (int i = scroll; i < std::min(count, scroll + visible); ++i) {
        const float y = 35 + (i - scroll) * 36.F;
        const auto world_name = get(entries[i], "name");
        scene.buttons.push_back({world_name, cx - 152, y, 305, 36, 1100 + i, true});
        if (i == selected || hover == 1100 + i) {
          fill(cx - 152, y, 305, 36, i == selected ? 1.F : 0.3F);
          fill(cx - 151, y + 1, 303, 34, 0);
        }
        label(shorten(world_name, 255, font), cx - 116, y + 5);
        label(shorten("saves/" + get(entries[i], "folder"), 255, font), cx - 116, y + 19, false);
      }
      if (last_scroll > 0) {
        fill(cx + 161, 33, 4, h - 97, 0);
        const float size = (h - 97) * static_cast<float>(visible) / static_cast<float>(count);
        fill(cx + 161,
             33 + (h - 97 - size) * static_cast<float>(scroll) / static_cast<float>(last_scroll), 4,
             size, 0.5F);
      }
      const bool saved = has_selection();
      const float x = cx - 154;
      button(127, tr("selectWorld.select"), x, h - 52, 148, saved);
      button(122, tr("selectWorld.create"), cx + 6, h - 52, 148);
      button(123, tr("selectWorld.delete"), x, h - 28, 148, saved);
      button(124, tr("cancel"), cx + 6, h - 28, 148);
    } else if (p == CreateWorld) {
      const float tab_w = std::floor((std::min(400.0F, w) - 28.0F) / 6.0F + 0.5F) * 2.0F;
      const float total = tab_w * 3.0F, left = std::floor(cx - total / 2.0F);
      facile::app::sprite_tiled(scene, "gui/tab_header_background", 0, 0, w, 24);
      facile::app::sprite_tiled(scene, "gui/header_separator", 0, 22, left, 2);
      facile::app::sprite_tiled(scene, "gui/header_separator", left + total, 22,
                                w - left - total, 2);
      const char* tab_keys[3] = {"createWorld.tab.game.title", "createWorld.tab.world.title",
                                 "createWorld.tab.more.title"};
      for (int i = 0; i < 3; ++i) {
        const float tx = left + i * tab_w;
        const int tid = 130 + i;
        const std::string tab_title = tr(tab_keys[i]);
        scene.buttons.push_back({tab_title, tx, 0, tab_w, 24, tid, true});
        const char* sprite = create_tab == i
                                 ? (hover == tid ? "widget/tab_selected_highlighted"
                                                 : "widget/tab_selected")
                                 : (hover == tid ? "widget/tab_highlighted" : "widget/tab");
        facile::app::sprite_nine_slice(scene, sprite, tx, 0, tab_w, 24);
        if (create_tab == i) fill(tx + 2, 2, tab_w - 4, 22, 0, 0.22F);
        const std::string shown = shorten(tab_title, tab_w - 6, font);
        const float text_x = tx + std::floor(tab_w / 2) - font.width(shown) / 2;
        label(shown, text_x, 8);
        if (create_tab == i)
          fill(text_x, 22, std::max(1.0F, font.width(shown)), 1, 1.0F);
      }
      const float bx = cx - 105;
      const float wx = cx - 155;
      if (create_tab == 0) {
        label(tr("selectWorld.enterName"), bx, 55);
        input_box(80, name, bx + 1, 68, 208, "");
        button(135, tr("selectWorld.gameMode") + ": " +
                        tr(game_mode == 0 ? "selectWorld.gameMode.survival"
                                          : "selectWorld.gameMode.creative"),
               bx, 96, 210);
        static const char* diffs[4] = {"options.difficulty.peaceful", "options.difficulty.easy",
                                       "options.difficulty.normal", "options.difficulty.hard"};
        button(136, tr("options.difficulty") + ": " + tr(diffs[difficulty & 3]), bx, 124, 210);
        button(137, state("selectWorld.allowCommands.new", allow_cheats), bx, 152, 210);
      } else if (create_tab == 1) {
        button(138, tr("selectWorld.mapType") + ": " + tr("generator.minecraft.normal"),
               wx, 55, 150);
        button(141, tr("selectWorld.customizeType"), wx + 160, 55, 150, false);
        label(tr("selectWorld.enterSeed"), wx, 83);
        input_box(seed_id, seed_text, wx, 96, 308, tr("selectWorld.seedInfo"));
        label(tr("selectWorld.mapFeatures"), wx, 133);
        button(139, tr(map_features ? "on" : "off"), cx + 111, 128, 44);
        label(tr("selectWorld.bonusItems"), wx, 157);
        button(140, tr(bonus_items ? "on" : "off"), cx + 111, 152, 44);
      } else {
        button(142, tr("selectWorld.gameRules"), bx, 55, 210);
        button(143, tr("selectWorld.experiments"), bx, 83, 210);
        button(144, tr("selectWorld.dataPacks"), bx, 111, 210);
      }
      facile::app::sprite_tiled(scene, "gui/footer_separator", 0, h - 35, w, 2);
      button(120, tr("selectWorld.create"), cx - 154, h - 26, 150, !name.empty());
      button(121, tr("cancel"), cx + 5, h - 26, 150);
    } else if (p == Preparing) {
      center(tr("createWorld.preparing"), h / 2 - 16);
      const float progress = std::clamp(
          std::chrono::duration<float>(std::chrono::steady_clock::now() - preparing_start).count() /
              1.15F,
          0.0F, 1.0F);
      const float bw = 200, bx = cx - bw / 2, by = h / 2 + 4;
      fill(bx - 1, by - 1, bw + 2, 12, 0.0F);
      fill(bx, by, bw, 10, 0.25F);
      fill(bx + 1, by + 1, std::max(0.0F, (bw - 2) * progress), 8, 0.85F);
      center(std::to_string(static_cast<int>(progress * 100)) + "%", by + 18, false);
    } else if (p == DeleteWorld) {
      center(tr("selectWorld.deleteQuestion"), h / 2 - 35);
      center(shorten(name, 280, font), h / 2 - 14, false);
      button(125, tr("selectWorld.deleteButton"), cx - 152, h / 2 + 14, 150);
      button(126, tr("cancel"), cx + 2, h / 2 + 14, 150);
    } else if (p == Accessibility) {
      button(18,
             tr("panorama") + ": " + std::to_string(std::lround(opt.panorama_speed * 100)) + "%",
             cx - 154, 42, 150, true, opt.panorama_speed);
      button(100 + Controls, tr("controls") + "...", cx + 4, 42, 150);
    }
    draw_settings(height, cx, button, center);
    if (!notice.empty())
      center(shorten(notice, w - 10, font), p == Servers ? 23.F : h - 12);
    return scene;
  }
  bool preference_slider(int id) const {
    const int i = id - 400;
    return i >= 0 && i < static_cast<int>(std::size(prefs)) && prefs[i].owner == page() &&
           (prefs[i].high == 100 || std::string_view(prefs[i].key) == "menuBlur");
  }
  bool slide(int id, float value) {
    if (preference_slider(id)) {
      opt.preferences[prefs[id - 400].key] =
          static_cast<int>(std::lround(std::clamp(value, 0.F, 1.F) * prefs[id - 400].high));
      return true;
    }
    if (page() != Options && page() != Mouse && page() != Accessibility)
      return false;
    value = std::clamp(value, 0.F, 1.F);
    if (id == 10)
      opt.fov_degrees = 30 + std::round(80 * value);
    else if (id == 11)
      opt.mouse_sensitivity = 0.0005F + 0.0095F * value;
    else if (id == 18)
      opt.panorama_speed = value;
    else
      return false;
    return true;
  }
  void activate(int id) {
    if (id >= 400 && id < 900) {
      change_setting(id);
      return;
    }
    if (id < 0)
      return;
    if (page() == Language && id >= row_id) {
      const auto index = static_cast<std::size_t>(id - row_id);
      if (index >= languages.rows.size()) return;
      focus(-1);
      notice.clear();
      choice = languages.rows[index].code;
      return;
    }
    if (id == 80 || id == 81 || id == seed_id || (page() == Language && id == search_id)) {
      if (id == seed_id && page() != CreateWorld)
        return;
      focus(id);
      return;
    }
    if (id >= 1000 && page() == Servers) {
      selected = id - 1000;
      return;
    }
    if (id >= 1100 && id < 1100 + static_cast<int>(entries.size()) && page() == Singleplayer) {
      selected = id - 1100;
      return;
    }
    if (id >= 100 + Options && id <= 100 + FontSettings) {
      push(static_cast<Page>(id - 100));
      return;
    }
    if (id >= key_base && id < key_base + 6) {
      binding = id - key_base;
      return;
    }
    if (page() == Singleplayer) {
      if (id == 127)
        launch_selected();
      else if (id == 122)
        push(CreateWorld);
      else if (id == 123 && has_selection()) {
        name = get(entries[selected], "name");
        push(DeleteWorld);
      } else if (id == 124)
        back();
      return;
    }
    if (page() == CreateWorld) {
      if (id == 120 && !name.empty())
        create_world();
      else if (id == 121)
        back();
      else if (id >= 130 && id <= 132) {
        create_tab = id - 130;
        focus(-1);
      } else if (id == 135) {
        game_mode = (game_mode + 1) % 2;
      } else if (id == 136) {
        difficulty = (difficulty + 1) % 4;
      } else if (id == 137) {
        allow_cheats = !allow_cheats;
      } else if (id == 139) {
        map_features = !map_features;
      } else if (id == 140) {
        bonus_items = !bonus_items;
      }
      return;
    }
    if (page() == DeleteWorld) {
      if (id == 126) {
        back();
      } else if (id == 125 && has_selection()) {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path("saves") / get(entries[selected], "folder"), ec);
        load_worlds();
        back();
      }
      return;
    }
    if (page() == Title) {
      if (id == 1)
        push(Singleplayer);
      if (id == 5) {
        push(Servers);
        load();
      }
      if (id == 6)
        push(Language);
      if (id == 7) {
        push(Options);
        push(Accessibility);
      }
      if (id == 3)
        push(Options);
      if (id == 4) {
        checked = false;
        if (opt.skip_warning) {
          push(Servers);
          load();
        } else
          push(Warning);
      }
      if (id == 8)
        push(Realms);
      return;
    }
    if (page() == Realms || page() == Plans) {
      if (id == 2)
        back();
      else if (id == 13)
        push(Plans);
      else if (id == 90 && !SDL_OpenURL("https://www.minecraft.net/realms"))
        notice = tr("launchError");
      return;
    }
    if (page() == WorldOptions) {
      switch (id) {
      case world_port_id:
        if (world_lan) focus(world_port_id);
        return;
      case 30: world_default_mode = (world_default_mode + 1) & 3; return;
      case 31: world_personal_mode = (world_personal_mode + 1) & 3; return;
      case 32: world_cheats = !world_cheats; return;
      case 33: world_difficulty = (world_difficulty + 1) & 3; return;
      case 34: world_locked = !world_locked; return;
      case 35: notice = tr("editGamerule.inGame.button"); return;
      case 36: notice = tr("restrictions_screen.button"); return;
      case 37: world_lan = !world_lan; return;
      case 38: world_guest_commands = !world_guest_commands; return;
      case 39: world_force = !world_force; return;
      case 40:
        if (world_default_mode != world_initial_default_mode ||
            world_difficulty != world_initial_difficulty || world_locked != world_initial_locked ||
            world_cheats != world_initial_cheats ||
            world_guest_commands != world_initial_guest_commands ||
            world_force != world_initial_force) {
          notice = tr("facile.world_options.unsupported");
          return;
        }
        if (world_personal_mode > 1) {
          notice = tr("facile.world_options.mode_unsupported");
          return;
        }
        world_creative = world_personal_mode == 1;
        back();
        return;
      case 41:
        world_default_mode = world_initial_default_mode;
        world_personal_mode = world_initial_personal_mode;
        world_difficulty = world_initial_difficulty;
        world_locked = world_initial_locked;
        world_cheats = world_initial_cheats;
        world_lan = world_initial_lan;
        world_guest_commands = world_initial_guest_commands;
        world_force = world_initial_force;
        world_port = world_initial_port;
        back();
        return;
      default: break;
      }
    }
    switch (id) {
    case 30:
    case 20:
    case 46:
    case 51:
    case 53:
    case 59:
    case 71:
    case 92:
      back();
      return;
    case 72:
      checked = !checked;
      return;
    case 70:
      if (checked) {
        opt.skip_warning = true;
        save_options(opt);
      }
      back();
      push(Servers);
      load();
      return;
    case 45:
      load();
      return;
    case 40:
      if (has_selection()) {
        address = get(entries[selected], "ip");
        push(Connect);
      }
      return;
    case 41:
      push(Direct);
      address = opt.last_server;
      focus(81);
      return;
    case 42:
      push(Edit);
      editing = -1;
      name = tr("defaultName");
      address.clear();
      packs = 0;
      focus(81);
      return;
    case 43: {
      if (!has_selection())
        return;
      editing = selected;
      auto& entry = entries[selected];
      name = get(entry, "name");
      address = get(entry, "ip");
      auto& c = *entry.as_compound();
      packs = 0;
      if (c.contains("acceptTextures"))
        if (auto b = std::get_if<std::int8_t>(&c.at("acceptTextures").value))
          packs = *b ? 1 : 2;
      push(Edit);
      focus(80);
      return;
    }
    case 44:
      if (has_selection()) {
        name = get(entries[selected], "name");
        push(Delete);
      }
      return;
    case 58:
      if (has_selection()) {
        auto next = entries;
        next.erase(next.begin() + selected);
        if (commit(std::move(next))) {
          selected = -1;
          back();
        }
      }
      return;
    case 60:
      packs = (packs + 1) % 3;
      return;
    case 50: {
      if (!valid() || name.empty())
        return;
      auto next = entries;
      auto c = editing < 0 ? facile::core::nbt::Compound{} : *entries[editing].as_compound();
      c["name"] = Tag::string(name);
      c["ip"] = Tag::string(address);
      if (packs)
        c["acceptTextures"] = Tag::byte(packs == 1 ? 1 : 0);
      else
        c.erase("acceptTextures");
      if (editing < 0)
        next.push_back(Tag::compound(std::move(c)));
      else
        next[editing] = Tag::compound(std::move(c));
      if (commit(std::move(next))) {
        selected = editing < 0 ? static_cast<int>(entries.size()) - 1 : editing;
        back();
      }
      return;
    }
    case 52:
      if (valid()) {
        opt.last_server = address;
        save_options(opt);
        push(Connect);
      }
      return;
    case 91:
      join();
      return;
    case 10:
      opt.fov_degrees = opt.fov_degrees >= 110 ? 30 : std::min(110.F, opt.fov_degrees + 10);
      break;
    case 11:
      opt.mouse_sensitivity += 0.0005F;
      if (opt.mouse_sensitivity > 0.01F)
        opt.mouse_sensitivity = 0.0005F;
      break;
    case 12: {
      auto it = std::find(kFrameLimits.begin(), kFrameLimits.end(), opt.max_fps);
      opt.max_fps =
          it == kFrameLimits.end() || ++it == kFrameLimits.end() ? kFrameLimits.front() : *it;
      break;
    }
    case 13:
      opt.vsync = !opt.vsync;
      break;
    case 14:
      opt.gui = opt.gui >= scale() ? 0 : opt.gui + 1;
      break;
    case 15:
      if (!SDL_SetWindowFullscreen(window, !opt.fullscreen)) {
        notice = tr("windowError");
        return;
      }
      opt.fullscreen = !opt.fullscreen;
      break;
    case 16:
      opt.invert_x = !opt.invert_x;
      break;
    case 17:
      opt.invert_y = !opt.invert_y;
      break;
    case 18:
      opt.panorama_speed = opt.panorama_speed >= 1 ? 0 : std::min(1.F, opt.panorama_speed + 0.1F);
      break;
    case 21:
      opt.toggle_sprint = !opt.toggle_sprint;
      break;
    case 320:
      opt.keys = FacileOptions::defaults;
      break;
    default:
      if (id >= 310 && id < 316)
        opt.keys[id - 310] = FacileOptions::defaults[id - 310];
      else
        return;
    }
    save_options(opt);
  }
  static void advance_focus(const Scene& scene, int& keyboard_focus, bool backwards) {
    const auto& buttons = scene.buttons;
    std::vector<std::size_t> order(buttons.size());
    for (std::size_t i = 0; i < order.size(); ++i)
      order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
      const auto& left = buttons[a];
      const auto& right = buttons[b];
      const auto left_key = std::pair{std::lround(left.y), std::lround(left.x)};
      const auto right_key = std::pair{std::lround(right.y), std::lround(right.x)};
      return left_key < right_key;
    });
    if (order.empty()) {
      keyboard_focus = -1;
      return;
    }
    auto at = std::find_if(order.begin(), order.end(),
                           [&](std::size_t i) { return buttons[i].id == keyboard_focus; });
    std::size_t index = at == order.end() ? (backwards ? 0 : order.size() - 1)
                                          : static_cast<std::size_t>(at - order.begin());
    for (std::size_t i = 0; i < order.size(); ++i) {
      index = (index + (backwards ? order.size() - 1 : 1)) % order.size();
      if (buttons[order[index]].enabled) {
        keyboard_focus = buttons[order[index]].id;
        return;
      }
    }
    keyboard_focus = -1;
  }
  static void follow_focus(const Scene& scene, int& keyboard_focus, int previous) {
    if (previous < 0)
      return;
    for (const auto& button : scene.buttons) {
      if (button.enabled && button.id == previous) {
        keyboard_focus = previous;
        return;
      }
    }
    keyboard_focus = -1;
    advance_focus(scene, keyboard_focus, false);
  }
  static void move_focus(const Scene& scene, int& keyboard_focus, float dx, float dy) {
    const auto& buttons = scene.buttons;
    const auto focused = std::find_if(buttons.begin(), buttons.end(), [&](const auto& item) {
      return item.enabled && item.id == keyboard_focus;
    });
    const bool positive = dx > 0.0F || dy > 0.0F;
    const int axis = dx != 0.0F ? 0 : 1;
    const int other = 1 - axis;
    const auto lo = [](const facile::ui::MenuButton& r, int a) { return a == 0 ? r.x : r.y; };
    const auto hi = [&](const facile::ui::MenuButton& r, int a) {
      return lo(r, a) + (a == 0 ? r.w : r.h) - 1.0F;
    };
    const auto bound = [&](const facile::ui::MenuButton& r, int a, bool pos) {
      return pos ? hi(r, a) : lo(r, a);
    };
    const auto after = [&](float x, float edge) {
      return positive ? x > edge + 1e-3F : edge > x + 1e-3F;
    };
    // Rust first checks a one-pixel strip beyond the current button and
    // chooses the closest target whose rectangles overlap on the other axis.
    const auto step = [&](const facile::ui::MenuButton& from) {
      const float edge = bound(from, axis, positive) + (positive ? 1.0F : -1.0F);
      const float strip_lo = lo(from, other);
      const float strip_hi = hi(from, other);
      int strict = -1;
      float nearest = positive ? std::numeric_limits<float>::infinity()
                               : -std::numeric_limits<float>::infinity();
      float tie = std::numeric_limits<float>::infinity();
      for (const auto& candidate : buttons) {
        if (!candidate.enabled || candidate.id == from.id)
          continue;
        if (lo(candidate, other) > strip_hi || hi(candidate, other) < strip_lo)
          continue;
        const float facing = bound(candidate, axis, !positive);
        if (!after(facing, edge))
          continue;
        const float orthogonal = lo(candidate, other);
        if ((positive && facing < nearest) || (!positive && facing > nearest) ||
            (std::abs(facing - nearest) < 1e-3F && orthogonal < tie)) {
          strict = candidate.id;
          nearest = facing;
          tie = orthogonal;
        }
      }
      if (strict >= 0)
        return strict;
      // If no row/column overlaps, Rust picks the nearest facing edge by
      // squared distance from the current button's facing-edge centre.
      const float edge_mid = (lo(from, other) + hi(from, other)) * 0.5F;
      float best = std::numeric_limits<float>::infinity();
      int result = -1;
      for (const auto& candidate : buttons) {
        if (!candidate.enabled || candidate.id == from.id)
          continue;
        const float facing = bound(candidate, axis, !positive);
        if (!after(facing, bound(from, axis, positive)))
          continue;
        const float mid = (lo(candidate, other) + hi(candidate, other)) * 0.5F;
        const float d1 = facing - bound(from, axis, positive);
        const float d2 = mid - edge_mid;
        const float score = d1 * d1 + d2 * d2;
        if (score < best) {
          best = score;
          result = candidate.id;
        }
      }
      return result;
    };
    if (focused != buttons.end()) {
      const int next = step(*focused);
      if (next >= 0)
        keyboard_focus = next;
      return;
    }
    // Rust starts from a one-pixel strip along the opposite window edge.
    const float w = static_cast<float>(scene.width);
    const float h = static_cast<float>(scene.height);
    facile::ui::MenuButton edge{"", 0.0F, 0.0F, w, h, -1, false};
    if (axis == 0) {
      edge.x = positive ? -1.0F : w;
      edge.w = 1.0F;
    } else {
      edge.y = positive ? -1.0F : h;
      edge.h = 1.0F;
    }
    const int next = step(edge);
    if (next >= 0)
      keyboard_focus = next;
  }
  int pause_focus = -1;
  bool step_slider(int id, SDL_Keycode key) {
    if (key != SDLK_LEFT && key != SDLK_RIGHT)
      return false;
    const float step = key == SDLK_LEFT ? -1.F : 1.F;
    if (preference_slider(id))
      slide(id, (static_cast<float>(value(prefs[id - 400])) + step) / prefs[id - 400].high);
    else if (id == 10 && page() == Options)
      slide(id, (opt.fov_degrees - 30 + step) / 80);
    else if (id == 11 && page() == Mouse)
      slide(id, (opt.mouse_sensitivity - 0.0005F) / 0.0095F + step * 0.01F);
    else if (id == 18 && page() == Accessibility)
      slide(id, opt.panorama_speed + step * 0.01F);
    else
      return false;
    save_options(opt);
    return true;
  }
  bool edit(const SDL_Event& e, int& keyboard) {
    if (page() == Language && language_input(e, keyboard)) return true;
    if (binding >= 0 && e.type == SDL_EVENT_KEY_DOWN) {
      if (!e.key.repeat) {
        opt.keys[binding] = e.key.key == SDLK_ESCAPE ? SDL_SCANCODE_UNKNOWN : e.key.scancode;
        binding = -1;
        save_options(opt);
      }
      return true;
    }
    if (e.type == SDL_EVENT_KEY_DOWN && last_scroll > 0 && page() != Servers &&
        page() != Singleplayer &&
        (e.key.key == SDLK_PAGEUP || e.key.key == SDLK_PAGEDOWN)) {
      scroll = std::clamp(scroll + (e.key.key == SDLK_PAGEUP ? -1 : 1), 0, last_scroll);
      keyboard = -1;
      return true;
    }
    if (e.type == SDL_EVENT_MOUSE_WHEEL && last_scroll > 0) {
      const float delta = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
      if (delta == 0.F || !std::isfinite(delta))
        return false;
      const double amount = opt.preference("discrete") ? std::copysign(1.F, delta) : delta;
      if (wheel_remainder * amount < 0)
        wheel_remainder = 0;
      wheel_remainder +=
          std::clamp(amount, -100.0, 100.0) * std::clamp(opt.preference("wheel", 1), 1, 10);
      const int steps = static_cast<int>(wheel_remainder);
      wheel_remainder -= steps;
      scroll = std::clamp(scroll - steps * (page() == Language ? 18 : 1), 0, last_scroll);
      keyboard = -1;
      return true;
    }
    if (e.type == SDL_EVENT_KEY_DOWN && page() == Servers) {
      auto k = e.key.key;
      if (k == SDLK_F5) {
        load();
        keyboard = -1;
        return true;
      }
      if ((k == SDLK_UP || k == SDLK_DOWN) && (keyboard < 0 || keyboard >= 1000)) {
        if (!has_selection() && (e.key.mod & SDL_KMOD_SHIFT))
          return true;
        int d = k == SDLK_UP ? -1 : 1;
        if (entries.empty())
          return false;
        if ((e.key.mod & SDL_KMOD_SHIFT) && !has_selection())
          return true;
        if (e.key.mod & SDL_KMOD_SHIFT)
          reorder(d);
        else
          selected = std::clamp(selected + d, 0, static_cast<int>(entries.size()) - 1);
        scroll = std::clamp(scroll, selected - (static_cast<int>(entries.size()) - last_scroll) + 1,
                            selected);
        keyboard = 1000 + selected;
        return true;
      }
      if (k == SDLK_DELETE && has_selection()) {
        activate(44);
        keyboard = -1;
        return true;
      }
      if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && keyboard >= 1000 &&
          keyboard - 1000 < static_cast<int>(entries.size()))
        selected = keyboard - 1000;
      if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && has_selection() &&
          (keyboard < 0 || keyboard >= 1000)) {
        activate(40);
        keyboard = -1;
        return true;
      }
    }
    if (e.type == SDL_EVENT_KEY_DOWN && page() == Singleplayer) {
      const auto k = e.key.key;
      if ((k == SDLK_UP || k == SDLK_DOWN) && (keyboard < 1100)) {
        if (entries.empty())
          return false;
        const int d = k == SDLK_UP ? -1 : 1;
        selected = selected < 0 ? (d > 0 ? 0 : static_cast<int>(entries.size()) - 1)
                                : std::clamp(selected + d, 0, static_cast<int>(entries.size()) - 1);
        const int rows = std::max(1, static_cast<int>(entries.size()) - last_scroll);
        scroll = std::clamp(scroll, std::max(0, selected - rows + 1),
                            std::min(last_scroll, selected));
        keyboard = 1100 + selected;
        return true;
      }
      if (k == SDLK_DELETE && has_selection()) {
        activate(123);
        keyboard = -1;
        return true;
      }
      if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && has_selection() &&
          (keyboard < 1100 || keyboard >= 1100 + static_cast<int>(entries.size()))) {
        activate(127);
        keyboard = -1;
        return true;
      }
    }
    if (field < 0)
      return false;
    auto& s = text();
    const auto insert = [&](const char* data) {
      if (!data)
        return;
      if (field == search_id) {
        while (*data && s.size() < 255) {
          const char* first = data;
          const auto c = SDL_StepUTF8(&data, nullptr);
          const auto bytes = static_cast<std::size_t>(data - first);
          if (c < 32 || c == 127 || c == 0xfffd) continue;
          if (s.size() + bytes > 255) break;
          s.insert(caret, first, bytes);
          caret += bytes;
        }
        scroll = 0;
        center_choice = false;
        return;
      }
      for (; *data && s.size() < (field == 80 ? 128U : field == seed_id ? 64U :
                                   field == world_port_id ? 5U : 255U); ++data)
        if (*data >= 32 && *data <= 126 &&
            (field != world_port_id || (*data >= '0' && *data <= '9')))
          s.insert(caret++, 1, *data);
    };
    if (e.type == SDL_EVENT_TEXT_INPUT) {
      insert(e.text.text);
      return true;
    }
    if (e.type != SDL_EVENT_KEY_DOWN)
      return false;
    switch (e.key.key) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
      activate(page() == Edit ? 50 : page() == CreateWorld ? 120 : 52);
      keyboard = -1;
      break;
    case SDLK_LEFT:
      if (caret)
        caret = previous_char(s, caret);
      break;
    case SDLK_RIGHT:
      if (caret < s.size())
        caret = next_char(s, caret);
      break;
    case SDLK_HOME:
      caret = 0;
      break;
    case SDLK_END:
      caret = s.size();
      break;
    case SDLK_DELETE:
      if (caret < s.size())
        s.erase(caret, next_char(s, caret) - caret);
      if (field == search_id) scroll = 0;
      break;
    case SDLK_BACKSPACE:
      if (caret) {
        const auto start = previous_char(s, caret);
        s.erase(start, caret - start);
        caret = start;
        if (field == search_id) scroll = 0;
      }
      break;
    case SDLK_V:
      if (e.key.mod & SDL_KMOD_CTRL) {
        auto data = SDL_GetClipboardText();
        insert(data);
        SDL_free(data);
      }
      break;
    case SDLK_C:
      if (e.key.mod & SDL_KMOD_CTRL)
        SDL_SetClipboardText(s.c_str());
      break;
    case SDLK_TAB:
      keyboard = field;
      focus(-1);
      return false;
    case SDLK_ESCAPE:
      return false;
    default:
      break;
    }
    return true;
  }
};
