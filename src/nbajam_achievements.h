// Achievements: the runtime does the work (it reads the 12 from the title's own data, saves
// unlocks to Documents\nbajam\achievements\584111EC.toml, shows a toast, and F7 lists them).
// This logs what it loaded and every achievement the game writes, opens the F7 list from the
// game's own Achievements items (kernel_stubs.cpp), and makes that list behave like the Xbox
// system screen it stands in for: while it is open the game is told the system UI is up
// (XN_SYS_UI) and sees an idle controller, and B or Back on the controller closes it.

#pragma once

#include <functional>
#include <memory>

namespace rex {
class Runtime;
namespace system {
class AchievementManager;
}
namespace ui {
class ImGuiDialog;
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace ui
}  // namespace rex

namespace nbajam {

// Logs the achievements the runtime loaded and every unlock from then on. Call once the game
// module is loaded (the runtime reads the title's achievements then).
void StartAchievements();

// The app's way to show (true) or hide (false) the list; it runs later on the UI thread.
void SetAchievementsShower(std::function<void(bool show)> shower);
// Called when the game asks for the system achievements UI (XamShowAchievementsUI).
void OpenAchievements();
void CloseAchievements();
// Whether the list is on screen (it may have been opened with F7).
bool AchievementsListOpen();

// The runtime's achievements list (what F7 toggles), telling the code above when it opens and
// closes. For ReXApp::CreateAchievementsOverlay.
std::unique_ptr<rex::ui::ImGuiDialog> MakeAchievementsList(
    rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    rex::Runtime* runtime, rex::system::AchievementManager* achievements);

}  // namespace nbajam
