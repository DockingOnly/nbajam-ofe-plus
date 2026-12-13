// nbajam - ReXGlue Recompiled Project
//
// Customize your app by overriding virtual hooks from rex::ReXApp. The app derives from
// dock::App (thirdparty/dock-ui): Dock UI's fonts, toasts, unlock toasts and achievements panel
// (F7, with the controller). Hooks dock::App uses call its version first. The settings menu
// (F1, or Back + Start) is Dock UI's settings sheet (nbajam_settings_menu.h).

#pragma once

#include <cstdlib>
#include <filesystem>

#include <fmt/format.h>
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/runtime.h>
#include <rex/system/achievement_manager.h>
#include <rex/ui/overlay/achievement_notification.h>
#include <rex/ui/window.h>

#include <dock/dock_achievements.h>
#include <dock/dock_app.h>
#include <dock/dock_input.h>
#include <dock/dock_perf.h>
#include <dock/dock_toasts.h>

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
#include "nbajam_settings.h"
#include "nbajam_settings_menu.h"

class NbajamApp : public dock::App {
 public:
  static std::unique_ptr<rex::ui::WindowedApp> Create(
      rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<NbajamApp>(new NbajamApp(ctx));
  }

  // Dock UI with the launcher's fire orange. Toasts wait for the game's first frame. Unlock
  // toasts are the game's own (OnPreLaunchModule), so RecompLauncher's popup can stand in.
  explicit NbajamApp(rex::ui::WindowedAppContext& ctx)
      : dock::App(ctx, "nbajam", PPCImageConfig,
                  {.product = "NBA Jam OFE+", .accent = ImVec4(1.0f, 0.54f, 0.16f, 1.0f)},
                  {.ready = [] { return nbajam::GuestFrameStats().frame_count > 0; },
                   .achievement_toasts = false}) {}

  // Use the Xenos GPU plugin unless --gpu_plugin says otherwise. The frame rate settings
  // (nbajam_frame_clock.h) adjust SDK settings read when the presenter and guest are set up.
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (config.gpu_plugin.empty()) {
      config.gpu_plugin = "xenos";
    }
    nbajam::StartSettings();  // may put back the frame rate settings, so first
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
    nbajam::SetSettingsConfigPath(paths.config_path);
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
    dock::App::OnPostSetup();  // toasts, and the controller read while the panel is open
    SetGuestFrameStats(nbajam::GuestFrameStats);  // the F3 overlay's frame rate
    // The settings menu: F1, or Back + Start on a controller (nbajam_settings_menu.h). Its
    // fullscreen switch changes the window on the UI thread's next turn.
    nbajam::SetSettingsUiThreadCaller([this](std::function<void()> work) {
      app_context().CallInUIThreadDeferred(std::move(work));
    });
    nbajam::SetupSettingsMenu(imgui_drawer(), immediate_drawer(), runtime(),
                              [this](std::function<void()> work) {
                                app_context().CallInUIThreadDeferred(std::move(work));
                              });
    // Controllers stay readable while the menu or the achievements panel is open, wherever the
    // mouse rests (as dock::App does for the panel alone).
    if (auto* input = static_cast<rex::input::InputSystem*>(runtime()->input_system());
        input && imgui_drawer()) {
      // This replaces dock::App's callback, so it does what that one does: marks the input reads
      // for the performance overlay's latency, and finds the controller pressed last for Dock
      // UI's button prompts.
      input->SetActiveCallback([this] {
        dock::OnInputRead();
        return dock::AchievementsPanelOpen() || nbajam::SettingsMenuOpen() ||
               !imgui_drawer()->GetIO().WantCaptureMouse;
      });
    }
    if (const std::string notice = nbajam::TakeSettingsNotice(); !notice.empty()) {
      dock::ShowNotice({.caption = "Video settings", .text = notice, .seconds = 10.0f});
    }
    nbajam::ShowSettingsMenuHint();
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
    nbajam::SetDesyncShower([](uint32_t seconds) {
      dock::ShowNotice({.caption = "Out of sync with the other player",
                        .text = fmt::format("Since {}:{:02}, the two PCs are no longer playing\n"
                                            "the same match.",
                                            seconds / 60, seconds % 60),
                        .seconds = 12.0f});
    });
    // The game's Achievements items open the achievements panel (nbajam_achievements.h).
    nbajam::SetAchievementsShower([this](bool show) {
      RunOnUiThread([this, show] {
        if (dock::AchievementsPanelOpen() != show) {
          ToggleAchievements();
        }
      });
    });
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
    dock::App::OnPreLaunchModule();
    nbajam::StartAchievements(user_data_root());
    nbajam::StartRecompAchievements();  // RecompLauncher's achievements, when it started us
    // Dock UI's unlock toast, unless RecompLauncher shows its own popup instead.
    achievements().RegisterNotificationCallback([](const rex::system::AchievementEvent& event) {
      if (!nbajam::RecompLauncherShowsUnlocks()) {
        dock::ShowAchievement(event.achievement);
      }
    });
    if (!nbajam::ActiveMod() || !window()) {
      return;
    }
    auto* window = this->window();
    const std::string title = nbajam::WindowTitle();
    window->app_context().CallInUIThread([window, title] { window->SetTitle(title); });
  }

 protected:
  // No SDK toast dialog: unlocks go to Dock UI's toasts (OnPreLaunchModule).
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog()
      override {
    return nullptr;
  }

  // The settings menu goes before the SDK drops its drawers.
  void OnShutdown() override {
    nbajam::ShutdownSettingsMenu();
    dock::App::OnShutdown();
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
};
