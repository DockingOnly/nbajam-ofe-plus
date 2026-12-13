// The settings menu: Dock UI's settings sheet (thirdparty/dock-ui, dock_settings.h) over the
// game, with the rows nbajam_settings.h gives it. F1 opens and closes it; on a controller, Back
// and Start pressed together do. Mouse, keyboard and every controller drive it.
//
// While it is open the game is told a system screen is up (XN_SYS_UI), as with the achievements
// panel, and sees an idle controller (nbajam_achievements.cpp's XInput hooks).

#pragma once

#include <functional>

namespace rex {
class Runtime;
namespace ui {
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace ui
}  // namespace rex

namespace nbajam {

// Registers F1 (bind_settings_menu). From OnPostSetup, once the runtime and drawers exist.
// `ui_thread` runs work on the UI thread's next turn.
void SetupSettingsMenu(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate,
                       rex::Runtime* runtime,
                       std::function<void(std::function<void()>)> ui_thread);

// Opens the menu, or closes it if open. Safe from any thread (it runs on the UI thread).
void ToggleSettingsMenu();

// True from the moment the menu opens until it is closed (false again as its fade starts). Safe
// from any thread.
bool SettingsMenuOpen();

// Shows "Settings: F1, or Back + Start" once the game draws, until the menu has been opened once
// (settings_menu_hint in nbajam.toml).
void ShowSettingsMenuHint();

// From OnShutdown, before the SDK drops its drawers: the menu goes at once.
void ShutdownSettingsMenu();

}  // namespace nbajam
