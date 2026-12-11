// Achievements: the runtime does the work (it reads the 12 from the title's own data and saves
// unlocks to Documents\nbajam\achievements\584111EC.toml); Dock UI (thirdparty/dock-ui, through
// NbajamApp) shows the unlock toasts and the achievements panel (F7). This logs what the runtime
// loaded and every achievement the game writes, opens the panel from the game's own Achievements
// items (kernel_stubs.cpp), and makes it behave like the Xbox system screen it stands in for.
// Dock UI tells the game the system UI is up (XN_SYS_UI) while it is open and closes it on B or
// Back; this also hands the game an idle controller meanwhile, since the menus still read it.

#pragma once

#include <filesystem>
#include <functional>

namespace nbajam {

// Logs the achievements the runtime loaded and every unlock from then on, and writes the list
// and icons next to the saved unlocks in `user_data_root`/achievements (584111EC.list.json,
// icons/<image>.png) for the launcher's achievements page. Call once the game module is loaded
// (the runtime reads the title's achievements then).
void StartAchievements(const std::filesystem::path& user_data_root);

// The app's way to show (true) or hide (false) the panel; it runs later on the UI thread.
void SetAchievementsShower(std::function<void(bool show)> shower);
// Called when the game asks for the system achievements UI (XamShowAchievementsUI).
void OpenAchievements();

}  // namespace nbajam
