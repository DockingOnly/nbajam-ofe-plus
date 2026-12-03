// Achievements: the runtime does the work (it reads the 12 from the title's own data, saves
// unlocks to Documents\nbajam\achievements\584111EC.toml, shows a toast, and F7 lists them).
// This logs what it loaded and every achievement the game writes, and opens the F7 list from
// the game's own Achievements items (kernel_stubs.cpp).

#pragma once

#include <functional>

namespace nbajam {

// Logs the achievements the runtime loaded and every unlock from then on. Call once the game
// module is loaded (the runtime reads the title's achievements then).
void StartAchievements();

// Called when the game asks for the system achievements UI (XamShowAchievementsUI).
void SetAchievementsOpener(std::function<void()> opener);
void OpenAchievements();

}  // namespace nbajam
