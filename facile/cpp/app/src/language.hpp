#pragma once

#include "facile/core/json.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace facile::app {
inline core::json::Value read_json(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  if (!stream) return {};
  try {
    return core::json::parse(std::string(std::istreambuf_iterator<char>(stream), {}));
  } catch (const std::runtime_error&) {
    return {};
  }
}

class Languages {
  using Dictionary = std::map<std::string, std::string, std::less<>>;
  std::map<std::string, std::vector<std::filesystem::path>> files;
  Dictionary english, selected;

  Dictionary read(const std::string& code) const {
    Dictionary result;
    const auto it = files.find(code);
    if (it == files.end()) return result;
    for (const auto& file : it->second) {
      const auto doc = read_json(file);
      if (const auto* entries = doc.as_object())
        for (const auto& [key, value] : *entries)
          if (const auto* text = value.as_string()) result[key] = *text;
    }
    return result;
  }

public:
  struct Row { std::string code, label; };
  std::vector<Row> rows;
  std::string current = "en_us";

  void load(const std::vector<std::filesystem::path>& roots, const std::string& code) {
    files.clear();
    rows.clear();
    Dictionary labels;
    for (const auto& root : roots) {
      if (root.empty()) continue;
      for (const auto& base : {root / "assets", root}) {
        const auto meta = read_json(base / "pack.mcmeta");
        if (const auto* defs = meta["language"].as_object())
          for (const auto& [id, info] : *defs) {
            const auto* name = info["name"].as_string();
            const auto* region = info["region"].as_string();
            if (name) labels.try_emplace(id, *name + (region ? " (" + *region + ")" : ""));
          }
        std::error_code ec;
        for (std::filesystem::directory_iterator it(base / "minecraft/lang", ec), end;
             !ec && it != end; it.increment(ec)) {
          if (!it->is_regular_file(ec) || it->path().extension() != ".json") continue;
          const auto bytes = it->path().stem().u8string();
          const std::string id(bytes.begin(), bytes.end());
          if (!id.empty() && id != "deprecated" && id.size() <= 32 &&
              id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos)
            files[id].push_back(it->path());
        }
      }
    }
    english = read("en_us");
    if (!labels.contains("en_us")) {
      const auto name = english.find("language.name"), region = english.find("language.region");
      labels.emplace("en_us", name == english.end() ? "en_us" : name->second +
                     (region == english.end() ? "" : " (" + region->second + ")"));
    }
    for (const auto& [id, label] : labels)
      if (id == "en_us" || files.contains(id)) rows.push_back({id, label});
    if (!select(code)) select("en_us");
  }

  bool select(const std::string& code) {
    auto translations = code == "en_us" ? Dictionary{} : read(code);
    if (code != "en_us" && translations.empty()) return false;
    selected = std::move(translations);
    current = code;
    return true;
  }

  std::string get(std::string_view key, std::string_view fallback) const {
    if (auto it = selected.find(key); it != selected.end()) return it->second;
    if (auto it = english.find(key); it != english.end()) return it->second;
    return std::string(fallback);
  }
};
} // namespace facile::app
