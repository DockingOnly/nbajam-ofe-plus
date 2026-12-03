// Video settings in the game's own menu: a VIDEO tab in Help and Options > Settings, next to
// Audio, Gameplay and Privileges. Each change is saved to nbajam.toml at once; rows marked
// (RESTART) apply the next time the game starts.
//
// A start that doesn't reach the main menu after a restart setting changed puts the old values
// back on the next start, and Shift (or LB + RB on a controller) held while the game starts puts
// every video setting back to its default.

#pragma once

#include <filesystem>
#include <functional>
#include <string_view>

namespace nbajam {

// The settings file changes are written to (from OnConfigurePaths).
void SetVideoConfigPath(const std::filesystem::path& path);

// Once the settings file is loaded and before the window and renderer exist (OnPreSetup):
// applies the boot key or a rollback.
void StartVideoSettings();

// Runs work on the UI thread (the fullscreen switch); set once the app exists.
void SetVideoUiThreadCaller(std::function<void(std::function<void()>)> caller);

// Each front-end screen as it shows (nbajam_screens.cpp): the main menu showing means the
// changed restart settings work.
void NoteScreenForVideoSettings(std::string_view screen);

}  // namespace nbajam
