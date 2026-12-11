// Recomp Achievements: the game's achievements in RecompLauncher too (its unlock popup, Mastered,
// the player's profile and leaderboards), on top of the runtime's own list (F7, saved under the
// user data root; nbajam_achievements.h), which stays as it is.
//
// RecompLauncher starts the game with RL_SESSION naming a pipe. The rl-achievements library
// (thirdparty/rl-achievements, Recomp Achievements License 1.0) sends it the 12 achievements the
// runtime read from the title's own data, those already unlocked (which RecompLauncher keeps as
// earlier, Casual unlocks), and each unlock as the runtime saves it. Started any other way there
// is no pipe and none of this does anything.
//
// This is the library's ReXGlue bridge (sdk/bridges/rexglue.cpp), done from the game instead of
// a patch to the SDK: everything it needs is already public in ReXGlue (the achievement manager's
// list and unlock callback).

#pragma once

namespace nbajam {

// Once the runtime has loaded the achievements and the player's unlocks (with the module):
// connects to RecompLauncher if it started the game, and reports to it from then on.
void StartRecompAchievements();

// Whether RecompLauncher shows its own unlock popup, so the game's toast (Dock UI) stays out.
// Safe from any thread.
bool RecompLauncherShowsUnlocks();

}  // namespace nbajam
