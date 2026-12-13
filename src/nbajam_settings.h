// The PC settings: what the settings menu (nbajam_settings_menu.h) shows, and how each change is
// applied and saved. Each change is saved to nbajam.toml at once. Rows marked "Next start" apply
// the next time the game starts; the menu's Restart now does that at once.
//
// A start that doesn't reach the main menu after a video setting that applies on restart changed
// puts the old values back on the next start, and Shift (or LB + RB on a controller) held while
// the game starts puts every video setting back to its default.

#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <dock/dock_settings.h>

namespace nbajam {

// The settings file changes are written to (from OnConfigurePaths).
void SetSettingsConfigPath(const std::filesystem::path& path);

// Once the settings file is loaded and before the window and renderer exist (OnPreSetup):
// applies the boot key or a rollback.
void StartSettings();

// Runs work on the UI thread (the fullscreen switch); set once the app exists.
void SetSettingsUiThreadCaller(std::function<void(std::function<void()>)> caller);

// Each front-end screen as it shows (nbajam_screens.cpp): the main menu showing means the
// changed restart settings work.
void NoteScreenForSettings(std::string_view screen);

// What happened to the settings at startup (put back after a start that failed, or reset with
// the boot key), once, for a notice; empty if nothing did.
std::string TakeSettingsNotice();

// The menu's rows, in order (a section per tab). `show_status` puts a line in the menu's footer
// (Restart now when the game can't start itself again).
std::vector<dock::SettingRow> SettingsRows(std::function<void(std::string)> show_status);

// Writes `key = toml_value` into nbajam.toml, leaving the rest of the file as it is.
void SaveSetting(std::string_view key, std::string_view toml_value);

// The menu's Restore defaults: every setting but the edition back to its default. Returns an
// empty string, or what went wrong.
std::string RestoreDefaultSettings();

}  // namespace nbajam
