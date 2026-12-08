// nbajam - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::ReXApp.

#pragma once

#include <cstdlib>
#include <filesystem>

#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/overlay/achievement_notification.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/cvar.h>
#include <rex/rex_app.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/window.h>

#include "nbajam_achievements.h"
#include "nbajam_discord.h"
#include "nbajam_frame_clock.h"
#include "nbajam_frame_rate.h"
#include "nbajam_input_script.h"
#include "nbajam_jerseys.h"
#include "nbajam_lockstep.h"
#include "nbajam_mods.h"
#include "nbajam_prompts.h"
#include "nbajam_recomp_achievements.h"
#include "nbajam_video_settings.h"

class NbajamApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<NbajamApp>(new NbajamApp(ctx, "nbajam",
        PPCImageConfig));
  }

  // Use the Xenos GPU plugin unless --gpu_plugin says otherwise. The frame rate settings
  // (nbajam_frame_clock.h) adjust SDK settings read when the presenter and guest are set up.
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (config.gpu_plugin.empty()) {
      config.gpu_plugin = "xenos";
    }
    nbajam::StartVideoSettings();  // may put back the frame rate settings, so first
    nbajam::ConfigureFrameClock();
  }

  // Find the game files when --game_data_root is not given: a "game" folder next to the
  // executable (release layout), else "game/extracted" in any parent folder (repo layout).
  // Saves and the shader cache go to the runtime's default, Documents\nbajam, or under
  // RecompLauncher to its data folder (UseRecompLauncherData). A mod (nbajam_mods.h) is mounted
  // as UPDATE: and keeps its saves in a mods\<saves> folder there; once the runtime is set up it
  // is also laid over the game drive (OnPostSetup).
  void OnConfigurePaths(rex::PathConfig& paths) override {
    nbajam::WaitForPreviousRun();  // a restart into another edition: the old run ends first
    FindGameData(paths);
    UseRecompLauncherData(paths);
    nbajam::SetOnlineDataFolder(paths.user_data_root);
    nbajam::ConfigureModPaths(paths);
    nbajam::SetVideoConfigPath(paths.config_path);
  }

  // RecompLauncher keeps a game's saves, settings and caches in one folder ({data}), which it
  // passes as RECOMPLAUNCHER_DATA and moves, backs up and syncs with the game. When it's set,
  // saves, achievements and the shader cache go there instead of Documents\nbajam, unless
  // --user_data_root or --cache_root say otherwise.
  void UseRecompLauncherData(rex::PathConfig& paths) {
#ifdef _WIN32
    const wchar_t* data = _wgetenv(L"RECOMPLAUNCHER_DATA");
#else
    const char* data = std::getenv("RECOMPLAUNCHER_DATA");
#endif
    if (!data || !*data) {
      return;
    }
    const std::filesystem::path root(data);
    const auto default_user = rex::filesystem::GetUserFolder() / GetName();
    if (paths.user_data_root != default_user) {
      return;  // --user_data_root
    }
    if (paths.cache_root == default_user / "cache") {
      paths.cache_root = root / "cache";
    }
    paths.user_data_root = root;
  }

  void OnPostInitLogging() override { nbajam::LogModStatus(); }

  void OnPostSetup() override {
    SetGuestFrameStats(nbajam::GuestFrameStats);  // the F3 overlay's frame rate
    // The video settings' fullscreen switch changes the window.
    nbajam::SetVideoUiThreadCaller([this](std::function<void()> work) {
      app_context().CallInUIThreadDeferred(std::move(work));
    });
    // Switching editions closes the game as its close button does, once the next copy is
    // started (nbajam_mods.h).
    nbajam::SetGameCloser([this] {
      app_context().CallInUIThreadDeferred([this] {
        if (window()) {
          window()->RequestClose();
        }
      });
    });
    nbajam::StartFrameClock();
    nbajam::StartOnline();  // with --online: the compat id for matchmaking
    nbajam::SetDesyncShower([this](uint32_t seconds) {
      app_context().CallInUIThreadDeferred([this, seconds] {
        if (imgui_drawer()) {
          nbajam::ShowDesyncNotice(imgui_drawer(), seconds);
        }
      });
    });
    // The game's Achievements items open the achievements list and the controller closes it,
    // through its hotkey (bind_achievements, F7 by default), which toggles it.
    nbajam::SetAchievementsShower([this](bool show) {
      app_context().CallInUIThreadDeferred([show] {
        if (nbajam::AchievementsListOpen() == show) {
          return;
        }
        rex::ui::KeyEvent press(
            nullptr, rex::ui::ParseVirtualKey(rex::cvar::GetFlagByName("bind_achievements")), 0,
            false, false, false, false, false);
        rex::ui::ProcessKeyEvent(press);
      });
    });
    // The runtime stops reading the controller while the mouse is over one of its windows.
    // Keep it read while the achievements list is open, so B closes the list wherever the
    // mouse is (the game sees an idle controller then anyway).
    if (auto* input = static_cast<rex::input::InputSystem*>(runtime()->input_system());
        input && imgui_drawer()) {
      input->SetActiveCallback([this] {
        return nbajam::AchievementsListOpen() || !imgui_drawer()->GetIO().WantCaptureMouse;
      });
    }
    nbajam::OverlayGameDrive(runtime(), nbajam::BuildFrontEndMovies(runtime()));
    nbajam::LoadJerseySets(runtime());  // after the mods are laid over the game drive
    nbajam::StartInputScript(runtime());
    nbajam::StartDiscordPresence();  // what you're playing on your Discord profile
  }

  // The game's name in the title bar, without the SDK's build stamp (SDK patch 0024); a running
  // mod's name and version instead (its author is credited on the game's Credits page).
  std::string GetWindowTitle() const override { return nbajam::WindowTitle(); }

  // Log the achievements (loaded with the module), and title the window again now the mod is
  // known (the window can open before the mod is chosen).
  void OnPreLaunchModule() override {
    nbajam::StartAchievements();
    nbajam::StartRecompAchievements();  // RecompLauncher's achievements, when it started us
    if (!nbajam::ActiveMod() || !window()) {
      return;
    }
    auto* window = this->window();
    const std::string title = nbajam::WindowTitle();
    window->app_context().CallInUIThread([window, title] { window->SetTitle(title); });
  }

 protected:
  // The achievements list (F7), with the controller handling in nbajam_achievements.cpp.
  std::unique_ptr<rex::ui::ImGuiDialog> CreateAchievementsOverlay() override {
    if (!runtime() || !runtime()->kernel_state() || !imgui_drawer() || !immediate_drawer()) {
      return nullptr;
    }
    return nbajam::MakeAchievementsList(imgui_drawer(), immediate_drawer(), runtime(),
                                        &achievements());
  }

  // The unlock toast, which RecompLauncher's own popup replaces when it started the game
  // (nbajam_recomp_achievements.h).
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog()
      override {
    if (!runtime() || !imgui_drawer() || !immediate_drawer()) {
      return nullptr;
    }
    return nbajam::MakeAchievementToast(imgui_drawer(), immediate_drawer(), runtime());
  }

 private:
  static void FindGameData(rex::PathConfig& paths) {
    if (!paths.game_data_root.empty()) {
      return;
    }
    const auto exe_dir = rex::filesystem::GetExecutableFolder();
    if (std::filesystem::exists(exe_dir / "game" / "default.xex")) {
      paths.game_data_root = exe_dir / "game";
      return;
    }
    for (auto dir = exe_dir; dir.has_parent_path() && dir != dir.parent_path();
         dir = dir.parent_path()) {
      if (std::filesystem::exists(dir / "game" / "extracted" / "default.xex")) {
        paths.game_data_root = dir / "game" / "extracted";
        return;
      }
    }
  }

  // Other hooks available for customization:
  // void OnLoadXexImage(std::string& xex_image) override {}
  // void OnPostLoadXexImage() override {}
  // void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {}
  void OnShutdown() override { nbajam::CloseDesyncNotice(); }
};
