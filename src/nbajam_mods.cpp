// Mods: see nbajam_mods.h and docs/MODS.md.

#include "nbajam_mods.h"

#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

#include <fmt/format.h>
#include <toml++/toml.hpp>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(mod, "", "NBAJam/Mods",
                      "Mod to play: a folder name under mods/ (empty = the base game)");

namespace nbajam {
namespace {

std::optional<ModInfo> g_active;
std::vector<std::string> g_errors;
std::vector<std::string> g_notes;

// A folder name only: nothing that could reach outside mods/.
bool IsValidId(std::string_view id) {
  if (id.empty() || id == "." || id == "..") {
    return false;
  }
  for (char c : id) {
    if (c == '/' || c == '\\' || c == ':' || static_cast<unsigned char>(c) < 0x20) {
      return false;
    }
  }
  return true;
}

// The `mods` folder next to the exe, or in the first folder above it that has one.
std::optional<std::filesystem::path> FindModsFolder() {
  std::error_code ec;
  for (auto dir = rex::filesystem::GetExecutableFolder(); !dir.empty();
       dir = dir.parent_path()) {
    if (std::filesystem::is_directory(dir / "mods", ec)) {
      return dir / "mods";
    }
    if (dir == dir.parent_path()) {
      break;
    }
  }
  return std::nullopt;
}

// The setting has to be known before the SDK reads nbajam.toml, which happens
// after the paths are fixed. The command line has already been read; if it
// didn't name a mod, look in the settings file.
std::string ChosenModId(const std::filesystem::path& config_path) {
  std::string id = REXCVAR_GET(mod);
  if (!id.empty() || config_path.empty()) {
    return id;
  }
  std::error_code ec;
  if (!std::filesystem::exists(config_path, ec)) {
    return id;
  }
  try {
    auto config = toml::parse_file(config_path.string());
    if (auto value = config["mod"].value<std::string>()) {
      id = *value;
    }
  } catch (const toml::parse_error& err) {
    // The SDK reports parse errors when it loads the file itself.
    (void)err;
  }
  return id;
}

void ReadModToml(ModInfo& mod) {
  const auto path = mod.root / "mod.toml";
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    g_notes.push_back(fmt::format("mods: '{}' has no mod.toml; using its folder name", mod.id));
    return;
  }
  try {
    auto table = toml::parse_file(path.string());
    mod.name = table["name"].value_or(mod.name);
    mod.version = table["version"].value_or(std::string());
    mod.author = table["author"].value_or(std::string());
  } catch (const toml::parse_error& err) {
    g_errors.push_back(fmt::format("mods: can't read {}: {}", path.string(), err.what()));
  }
}

}  // namespace

void ConfigureModPaths(rex::PathConfig& paths) {
  const std::string id = ChosenModId(paths.config_path);
  if (id.empty()) {
    return;
  }
  if (!IsValidId(id)) {
    g_errors.push_back(fmt::format("mods: '{}' is not a mod folder name; playing the base game", id));
    return;
  }
  const auto mods = FindModsFolder();
  if (!mods) {
    g_errors.push_back(fmt::format(
        "mods: no mods folder next to the game; can't play '{}', playing the base game", id));
    return;
  }
  ModInfo mod;
  mod.id = id;
  mod.name = id;
  mod.root = *mods / rex::to_path(id);
  std::error_code ec;
  if (!std::filesystem::is_directory(mod.root, ec)) {
    g_errors.push_back(fmt::format("mods: {} not found; playing the base game", mod.root.string()));
    return;
  }
  if (!std::filesystem::is_directory(mod.root / "data", ec)) {
    g_notes.push_back(fmt::format(
        "mods: '{}' has no data folder, so it changes nothing; its files belong under data/", id));
  }
  ReadModToml(mod);

  paths.update_data_root = mod.root;
  // Saves apart from the base game's; the shader cache (cache_root, already
  // resolved from the base folder) stays shared.
  paths.user_data_root = paths.user_data_root / "mods" / rex::to_path(id);
  g_active = std::move(mod);
}

void LogModStatus() {
  for (const auto& message : g_errors) {
    REXLOG_ERROR("{}", message);
  }
  for (const auto& message : g_notes) {
    REXLOG_WARN("{}", message);
  }
  if (g_active) {
    REXLOG_INFO("mods: playing '{}'{}{} from {}", g_active->name,
                g_active->version.empty() ? "" : " v" + g_active->version,
                g_active->author.empty() ? "" : " by " + g_active->author,
                g_active->root.string());
  }
}

const ModInfo* ActiveMod() {
  return g_active ? &*g_active : nullptr;
}

std::string ModTitle() {
  if (!g_active) {
    return {};
  }
  return g_active->version.empty() ? g_active->name : g_active->name + " v" + g_active->version;
}

}  // namespace nbajam
