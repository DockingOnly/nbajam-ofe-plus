// The settings menu: see nbajam_settings_menu.h.
//
// The SDK draws ImGui dialogs on the UI thread. The menu is one such dialog holding Dock UI's
// settings sheet; it lives while the sheet shows and fades, then deletes itself. The SDK doesn't
// hand ImGui the controllers, so the dialog reads them from the runtime each frame and passes
// them to the sheet (SetPad), the way Dock UI's achievements panel does.

#include "nbajam_settings_menu.h"

#include "nbajam_settings.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include <dock/dock_settings.h>
#include <dock/dock_toasts.h>
#include <dock/dock_ui.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/keybinds.h>

REXCVAR_DEFINE_BOOL(settings_menu_hint, true, "nbajam/Game",
                    "Show where the settings menu is when the game starts, until it has been "
                    "opened once");

namespace nbajam {
namespace {

// XN_SYS_UI: data 1 while a system screen is up, as Dock UI's achievements panel sends.
constexpr uint32_t kXnSysUi = 0x9;

void BroadcastSystemUi(bool up) {
  if (auto* kernel = rex::system::kernel_state()) {
    kernel->BroadcastNotification(kXnSysUi, up ? 1 : 0);
  }
}

// The SDK's backdrop blur for Dock UI's glass, when the SDK has it (patches/rexglue/0031 in
// thirdparty/dock-ui; as dock-ui's own src/rex/dock_backdrop.h does for its dialogs).
void UseBackdrop(rex::ui::ImmediateDrawer* immediate) {
#if defined(REX_UI_HAS_BACKDROP_BLUR)
  if (immediate) {
    dock::SetBackdrop(reinterpret_cast<ImTextureID>(immediate->backdrop_texture()),
                      immediate->backdrop_available());
    return;
  }
#else
  (void)immediate;
#endif
  dock::SetBackdrop(ImTextureID{}, false);
}

std::atomic<bool> g_open{false};
std::mutex g_mutex;  // g_ui_thread
std::function<void(std::function<void()>)> g_ui_thread;

// UI thread only.
rex::ui::ImGuiDrawer* g_drawer = nullptr;
rex::ui::ImmediateDrawer* g_immediate = nullptr;
rex::Runtime* g_runtime = nullptr;
bool g_shutting_down = false;

// Whether a keyboard key is down. Keyboard as controller 1 (mnk_mode) reaches the menu twice,
// through ImGui and as a controller, so while a key is down the controller is left out (or
// Space would press A twice).
bool KeyboardKeyDown() {
  for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_GamepadStart; ++key) {
    if (ImGui::IsKeyDown(static_cast<ImGuiKey>(key))) {
      return true;
    }
  }
  return false;
}

// Every connected controller at once: whoever opens the menu may not be player one.
dock::PadState ReadPads() {
  dock::PadState pad;
  auto* input =
      g_runtime ? static_cast<rex::input::InputSystem*>(g_runtime->input_system()) : nullptr;
  if (!input || KeyboardKeyDown()) {
    return pad;
  }
  for (uint32_t user = 0; user < 4; ++user) {
    rex::input::X_INPUT_STATE state{};
    if (input->GetState(user, &state) != 0) {
      continue;
    }
    pad.connected = true;
    pad.buttons |= uint16_t(state.gamepad.buttons);
    const auto x = int16_t(state.gamepad.thumb_lx), y = int16_t(state.gamepad.thumb_ly);
    if (std::abs(x) > std::abs(pad.left_x)) {
      pad.left_x = x;
    }
    if (std::abs(y) > std::abs(pad.left_y)) {
      pad.left_y = y;
    }
  }
  return pad;
}

void TurnOffHint() {
  if (!REXCVAR_GET(settings_menu_hint)) {
    return;
  }
  rex::cvar::SetFlagByName("settings_menu_hint", "false");
  SaveSetting("settings_menu_hint", "false");
}

class Menu final : public rex::ui::ImGuiDialog {
 public:
  explicit Menu(rex::ui::ImGuiDrawer* drawer)
      : ImGuiDialog(drawer),
        sheet_({.restore_defaults = [] { return RestoreDefaultSettings(); },
                .on_close =
                    [] {
                      g_open = false;
                      BroadcastSystemUi(false);
                      REXLOG_INFO("settings menu: closed");
                    }}) {}

  void Show() {
    // Read again each time: the Edition row's help names the running mod.
    sheet_.SetRows(SettingsRows([this](std::string text) { sheet_.SetStatus(std::move(text)); }));
    sheet_.Open();
    if (!g_open.exchange(true)) {
      BroadcastSystemUi(true);
      REXLOG_INFO("settings menu: open; the game sees an idle controller");
    }
    TurnOffHint();
  }
  void Hide() { sheet_.Close(); }
  bool closing() const { return sheet_.closing(); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    UseBackdrop(g_immediate);
    sheet_.SetPad(ReadPads());
    if (!sheet_.Draw(io)) {
      Close();  // faded out: the SDK deletes this dialog after this draw
    }
  }
  void OnClose() override;

 private:
  dock::SettingsSheet sheet_;
};

Menu* g_menu = nullptr;  // UI thread

void Menu::OnClose() {
  if (g_menu == this) {
    g_menu = nullptr;
  }
}

void ToggleOnUiThread() {
  if (!g_drawer || g_shutting_down) {
    return;
  }
  if (g_menu && !g_menu->closing()) {
    g_menu->Hide();
    return;
  }
  if (!g_menu) {
    g_menu = new Menu(g_drawer);  // the drawer draws it; it deletes itself once closed
  }
  g_menu->Show();  // also back from the closing fade
}

void RunOnUiThread(std::function<void()> work) {
  std::function<void(std::function<void()>)> ui;
  {
    std::lock_guard lock(g_mutex);
    ui = g_ui_thread;
  }
  if (ui) {
    ui(std::move(work));
  }
}

}  // namespace

void SetupSettingsMenu(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate,
                       rex::Runtime* runtime,
                       std::function<void(std::function<void()>)> ui_thread) {
  g_drawer = drawer;
  g_immediate = immediate;
  g_runtime = runtime;
  {
    std::lock_guard lock(g_mutex);
    g_ui_thread = std::move(ui_thread);
  }
  rex::ui::RegisterBind("bind_settings_menu", "F1", "Open or close the settings menu",
                        [] { ToggleOnUiThread(); });
}

void ToggleSettingsMenu() { RunOnUiThread([] { ToggleOnUiThread(); }); }

bool SettingsMenuOpen() { return g_open.load(); }

void ShowSettingsMenuHint() {
  if (!REXCVAR_GET(settings_menu_hint)) {
    return;
  }
  dock::ShowNotice({.caption = "Settings",
                    .text = "{F1}  or {pad:Back} + {pad:Start} on a controller",
                    .seconds = 8.0f});
}

void ShutdownSettingsMenu() {
  g_shutting_down = true;
  rex::ui::UnregisterBind("bind_settings_menu");
  if (g_menu) {
    Menu* menu = std::exchange(g_menu, nullptr);
    delete menu;  // leaves the drawer's list
  }
  if (g_open.exchange(false)) {
    BroadcastSystemUi(false);
  }
}

}  // namespace nbajam
