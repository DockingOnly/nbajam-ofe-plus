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
//
// A mod can go on top of another (`base = "<id>"` in its mod.toml): choosing it plays its base
// with its own files laid over. Its saves are its base's unless it says otherwise. A mod is
// credited on the game's Credits page, unless its credits already name its author.

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <rex/rex_app.h>

namespace nbajam {

struct ModInfo {
  std::string id;       // folder name
  std::string name;     // from mod.toml, else the id
  std::string version;  // from mod.toml, may be empty
  std::string author;   // from mod.toml, may be empty
  std::filesystem::path root;
  std::string base;     // from mod.toml: the mod this one goes on top of, may be empty
  // From mod.toml: the folder under Documents\nbajam\mods its saves go in, may be empty (then
  // its base's, or its id). mod_import.py gives each version of a PS3 mod its own, since a
  // version's saves don't carry over to the next.
  std::string saves;
};

// From OnConfigurePaths, before logging starts: picks the mod (and the mods it goes on), mounts
// the lowest as UPDATE: and moves saves to Documents\nbajam\mods\<saves>. The shader cache
// stays shared. A mod that can't be found leaves the base game's paths as they are. Messages
// are kept for LogModStatus.
void ConfigureModPaths(rex::PathConfig& paths);

// From OnPostSetup, once the runtime has mounted the game: lays the mods over the game drive
// too, for the folders the game never looks for on UPDATE: (database, loc, boot), then
// `generated` (replacements for game files made at startup, laid out like the game; empty for
// none) and the Credits page with the mods' credit. UPDATE: gets the mods, then the same.
void OverlayGameDrive(rex::Runtime* runtime, const std::filesystem::path& generated);

// From OnPostInitLogging: logs which mod is running, or why none is.
void LogModStatus();

// The mods in the mods folder (each subfolder), sorted by name; name and version from mod.toml.
std::vector<ModInfo> InstalledMods();

// The running mod (the one chosen, on top of any it goes on), or nullptr for the base game.
const ModInfo* ActiveMod();

// Every running mod, lowest first: the bases the chosen one goes on, then it. Empty for the
// base game.
const std::vector<ModInfo>& ActiveMods();

// The window title: the game's name, or for a mod its name and version (no SDK build stamp
// either way; the author is credited on the Credits page).
std::string WindowTitle();

// A mod's name with its author, as credited in the game ("X by Y", or the name alone).
std::string ModCredit(const ModInfo& mod);

// Switching editions (the settings menu's Restart now) restarts the game. RestartGame starts a new
// copy with this one's command line, less any --mod (the choice is in nbajam.toml by then), and
// closes this one through the closer OnPostSetup sets. The new copy waits in WaitForPreviousRun
// (called first from OnConfigurePaths) until this one has ended, so the two never touch the
// saves or the shader cache at once. Windows only; elsewhere RestartGame returns false and the
// player restarts by hand. Under the launcher's --play the copy runs in the same job, and the
// launcher waits for it (launcher/LauncherCli.cs).
void WaitForPreviousRun();
void SetGameCloser(std::function<void()> close);
bool RestartGame();

}  // namespace nbajam
