// Mods: a mod is a folder holding only the game files it changes, laid out
// like the game (data/common/..., data/xenon/...). It is mounted as the game's
// own UPDATE: drive, which the game checks for replacement files in some
// folders (the title-update mechanism), and laid over the game drive for the
// rest, so nothing is copied and no game code is changed. Each mod keeps its
// own saves. See docs/MODS.md; tools/mod_import.py makes one from a PS3 mod.
//
// Choose one with `mod = "<id>"` in nbajam.toml or --mod=<id>; empty plays the
// base game. Mods live in a `mods` folder next to the exe, or in the first
// folder above it that has one (the repository layout).

#pragma once

#include <filesystem>
#include <string>
#include <vector>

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

// From OnPostSetup, once the runtime has mounted the game: lays the mod over the game drive
// too, for the folders the game never looks for on UPDATE: (database, loc, boot), then
// `generated` (replacements for game files made at startup, laid out like the game; empty for
// none) over the game drive, and over the mod's own copies of them on UPDATE:.
void OverlayGameDrive(rex::Runtime* runtime, const std::filesystem::path& generated);

// From OnPostInitLogging: logs which mod is running, or why none is.
void LogModStatus();

// The mods in the mods folder (each subfolder), sorted by name; name and version from mod.toml.
std::vector<ModInfo> InstalledMods();

// The running mod, or nullptr for the base game.
const ModInfo* ActiveMod();

// The window title: the game's name, or for a mod its name, version and author (no SDK build
// stamp either way).
std::string WindowTitle();

// A mod's name with its author, as credited in the game ("X by Y", or the name alone).
std::string ModCredit(const ModInfo& mod);

}  // namespace nbajam
