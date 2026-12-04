// Recomp Achievements: see nbajam_recomp_achievements.h.
//
// Threads: rl_ach_init and rl_ach_frame run on the UI thread (the module is launched from it,
// and the toast is drawn on it); unlocks arrive on the game thread that wrote them. The library
// locks around each message it sends, and only rl_ach_frame reads what the launcher sends.
//
// Fair play: RecompLauncher counts an unlock on the leaderboards (Ranked) only when it happens
// live in the player's own game.
// - The game loads its one save by itself as it boots, a few seconds in, and writes at once the
//   achievements that save has earned (a Road Trip save at level 5 writes If You Wanna Be a
//   Baller). Those come from the save, not from play, so the launcher hears that a save is
//   loaded as the game starts. (The game opens its save through XAM messages the runtime answers,
//   XMsgInProcessCall from its save task sub_8254CBB0, not through XContentCreateEx, so there is
//   no game function to catch the moment itself; it has no other load.)
// - While a mod runs (a mod can change the rules, such as the length of a match) or a test script
//   plays (--input_script, --input_inbox), every unlock of the session is Casual.

#include "nbajam_recomp_achievements.h"
#include "nbajam_mods.h"

#include <cstdint>
#include <string>
#include <string_view>

#include <rl_achievements.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/overlay/achievement_toast.h>

namespace nbajam {
namespace {

// The runtime's toast, which RecompLauncher's popup replaces once the launcher asks
// ("quiet", always sent while its achievements are on).
class AchievementToast : public rex::ui::AchievementToastDialog {
 public:
  using AchievementToastDialog::AchievementToastDialog;

  void Push(const rex::system::AchievementEvent& event) override {
    if (rl_ach_quiet_toasts()) {
      return;
    }
    AchievementToastDialog::Push(event);
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    rl_ach_frame();  // does nothing until StartRecompAchievements connects
    AchievementToastDialog::OnDraw(io);
  }
};

bool FlagSet(std::string_view name) {
  const std::string value = rex::cvar::GetFlagByName(name);
  return !value.empty() && value != "false" && value != "0";
}

}  // namespace

void StartRecompAchievements() {
  auto* kernel = rex::system::kernel_state();
  if (!kernel) {
    return;
  }
  auto& manager = kernel->achievements();
  const auto list = manager.ListAchievements();
  // The names, descriptions and gamerscore come from the title's own data, which the launcher
  // can't read from an encrypted XEX.
  for (const auto& a : list) {
    rl_ach_native_define(a.id, a.label.c_str(), a.description.c_str(), a.gamerscore);
  }
  if (!rl_ach_init("x360", nullptr, nullptr)) {
    return;  // not started by RecompLauncher
  }

  // Unlocks saved before this session (the runtime's own file): kept as earlier ones.
  uint32_t earlier = 0;
  for (const auto& a : list) {
    if (manager.IsUnlocked(a.id)) {
      rl_ach_native_earlier(a.id);
      ++earlier;
    }
  }
  rl_ach_save_loaded();  // the game loads its save as it boots (see the top of this file)
  if (const ModInfo* mod = ActiveMod()) {
    rl_ach_casual("mod");
    REXLOG_INFO("[achievements] RecompLauncher: a mod is running ({}), so unlocks are Casual",
                mod->id);
  }
  if (FlagSet("input_script") || FlagSet("input_inbox")) {
    rl_ach_casual("input_script");
    REXLOG_INFO("[achievements] RecompLauncher: a test script plays, so unlocks are Casual");
  }
  manager.RegisterUnlockCallback([](const rex::system::AchievementEvent& event) {
    rl_ach_native(event.achievement.id);
    REXLOG_INFO("[achievements] RecompLauncher: sent unlock {}", event.achievement.id);
  });
  REXLOG_INFO("[achievements] RecompLauncher: connected; sent the {} achievements and the {} "
              "unlocked before",
              list.size(), earlier);
}

std::unique_ptr<rex::ui::AchievementNotificationDialog> MakeAchievementToast(
    rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    rex::Runtime* runtime) {
  return std::make_unique<AchievementToast>(imgui_drawer, immediate_drawer, runtime);
}

}  // namespace nbajam
