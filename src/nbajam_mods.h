// Mods: a mod is a folder holding only the game files it changes, laid out
// like the game (data/common/..., data/xenon/...). It is mounted as the game's
// own UPDATE: drive, which the game checks for replacement files before its
// own (the title-update mechanism), so nothing is copied and no game code is
// changed. Each mod keeps its own saves. See docs/MODS.md.
//
// Choose one with `mod = "<id>"` in nbajam.toml or --mod=<id>; empty plays the
// base game. Mods live in a `mods` folder next to the exe, or in the first
// folder above it that has one (the repository layout).

#pragma once

#include <filesystem>
#include <string>

#include <rex/rex_app.h>

namespace nbajam {

struct ModInfo {
  std::string id;       // folder name, also what its saves are filed under
  std::string name;     // from mod.toml, else the id
  std::string version;  // from mod.toml, may be empty
  std::string author;   // from mod.toml, may be empty
  std::filesystem::path root;
};

// From OnConfigurePaths, before logging starts: picks the mod, mounts it as
// UPDATE: and moves saves to Documents\nbajam\mods\<id>. The shader cache
// stays shared. A mod that can't be found leaves the base game's paths as
// they are. Messages are kept for LogModStatus.
void ConfigureModPaths(rex::PathConfig& paths);

// From OnPostInitLogging: logs which mod is running, or why none is.
void LogModStatus();

// The running mod, or nullptr for the base game.
const ModInfo* ActiveMod();

// Text for the window title: the mod's name and version, or empty.
std::string ModTitle();

}  // namespace nbajam
