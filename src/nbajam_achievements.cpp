// Achievements: see nbajam_achievements.h.
//
// The game writes achievements in sub_822C59D0(task): a task object holding a list of
// XUSER_ACHIEVEMENT (user index, achievement ID; 8 bytes each) from task+4 to task+8, which it
// passes to XUserWriteAchievements (sub_8254B810, XGI message 0xB0008) and waits for. The
// runtime then unlocks each ID it knows.
//
// The game reads the controller through two XDK wrappers: sub_82A9C9A0 is XInputGetState
// (user, flags, state) and sub_82A9CA70 is XInputGetKeystroke (user, flags, keystroke). While the
// list is open both hand the game an idle controller, and a fresh B or Back closes the list.
// Buttons held when the list opens or closes stay hidden from the game until released, so the
// B that closes the list does not also back out of the pause menu behind it.

#include "nbajam_achievements.h"
#include "nbajam_remap.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

#include <fmt/format.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/overlay/achievements_overlay.h>
#include <rex/ui/virtual_key.h>

extern "C" REX_FUNC(__imp__sub_822C59D0);  // writes a task's achievements
extern "C" REX_FUNC(__imp__sub_82A9C9A0);  // XInputGetState
extern "C" REX_FUNC(__imp__sub_82A9CA70);  // XInputGetKeystroke

namespace nbajam {
namespace {

using rex::input::X_INPUT_GAMEPAD_A;
using rex::input::X_INPUT_GAMEPAD_B;
using rex::input::X_INPUT_GAMEPAD_BACK;
using rex::input::X_INPUT_GAMEPAD_START;
using rex::input::X_INPUT_GAMEPAD_X;
using rex::input::X_INPUT_GAMEPAD_Y;

constexpr uint32_t kXnSysUi = 0x9;  // XN_SYS_UI: data 1 while a system screen is up
constexpr uint16_t kCloseButtons = X_INPUT_GAMEPAD_B | X_INPUT_GAMEPAD_BACK;
constexpr uint32_t kErrorEmpty = 0x10D2;  // X_ERROR_EMPTY: no keystroke waiting

std::function<void(bool)> g_show_achievements;
std::atomic<bool> g_list_open{false};

// Per controller, the buttons seen last poll and those hidden from the game until released.
struct Pad {
  uint16_t last = 0;
  uint16_t hidden = 0;
};
std::mutex g_pads_mutex;
Pad g_pads[4];

inline uint32_t Load32(uint8_t* base, uint32_t address) {
  return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + address));
}

inline uint16_t Load16(uint8_t* base, uint32_t address) {
  return __builtin_bswap16(*reinterpret_cast<volatile uint16_t*>(base + address));
}

inline void Store16(uint8_t* base, uint32_t address, uint16_t value) {
  *reinterpret_cast<volatile uint16_t*>(base + address) = __builtin_bswap16(value);
}

uint32_t PadIndex(uint32_t user) { return (user & 0xFF) == 0xFF ? 0 : user & 3; }

// The button behind a keystroke's virtual key, for the face buttons and Start/Back.
uint16_t KeyButton(uint16_t virtual_key) {
  switch (static_cast<rex::ui::VirtualKey>(virtual_key)) {
    case rex::ui::VirtualKey::kXInputPadA:
      return X_INPUT_GAMEPAD_A;
    case rex::ui::VirtualKey::kXInputPadB:
      return X_INPUT_GAMEPAD_B;
    case rex::ui::VirtualKey::kXInputPadX:
      return X_INPUT_GAMEPAD_X;
    case rex::ui::VirtualKey::kXInputPadY:
      return X_INPUT_GAMEPAD_Y;
    case rex::ui::VirtualKey::kXInputPadStart:
      return X_INPUT_GAMEPAD_START;
    case rex::ui::VirtualKey::kXInputPadBack:
      return X_INPUT_GAMEPAD_BACK;
    default:
      return 0;
  }
}

// Hide whatever is held now until it is released (the next poll trims it to what is held).
void HideHeldButtons() {
  std::lock_guard lock(g_pads_mutex);
  for (auto& pad : g_pads) {
    pad.hidden = 0xFFFF;
  }
}

void BroadcastSystemUi(bool up) {
  if (auto* kernel = rex::system::kernel_state()) {
    kernel->BroadcastNotification(kXnSysUi, up ? 1 : 0);
  }
}

class AchievementsList : public rex::ui::AchievementsOverlayDialog {
 public:
  using AchievementsOverlayDialog::AchievementsOverlayDialog;

  // Constructed and destroyed on the UI thread when the list opens and closes.
  void Opened() {
    HideHeldButtons();
    g_list_open = true;
    BroadcastSystemUi(true);
    REXLOG_INFO("[achievements] list open: the game sees the system UI up and an idle "
                "controller; B or Back closes it");
  }

  ~AchievementsList() override {
    HideHeldButtons();
    g_list_open = false;
    BroadcastSystemUi(false);
    REXLOG_INFO("[achievements] list closed");
  }
};

}  // namespace

void SetAchievementsShower(std::function<void(bool show)> shower) {
  g_show_achievements = std::move(shower);
}

void OpenAchievements() {
  if (g_show_achievements) {
    g_show_achievements(true);
  }
}

void CloseAchievements() {
  if (g_show_achievements) {
    g_show_achievements(false);
  }
}

bool AchievementsListOpen() { return g_list_open.load(); }

std::unique_ptr<rex::ui::ImGuiDialog> MakeAchievementsList(
    rex::ui::ImGuiDrawer* imgui_drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    rex::Runtime* runtime, rex::system::AchievementManager* achievements) {
  auto list =
      std::make_unique<AchievementsList>(imgui_drawer, immediate_drawer, runtime, achievements);
  list->Opened();
  return list;
}

void StartAchievements() {
  auto* kernel = rex::system::kernel_state();
  if (!kernel) {
    REXLOG_WARN("[achievements] no kernel; achievements are off");
    return;
  }
  auto& manager = kernel->achievements();
  const auto list = manager.ListAchievements();
  uint32_t total = 0, earned = 0;
  for (const auto& a : list) {
    total += a.gamerscore;
    if (manager.IsUnlocked(a.id)) {
      earned += a.gamerscore;
    }
  }
  REXLOG_INFO("[achievements] {} loaded, {}G of {}G earned", list.size(), earned, total);
  for (const auto& a : list) {
    REXLOG_INFO("[achievements]   {:2} {:3}G {} '{}': {}", a.id, a.gamerscore,
                manager.IsUnlocked(a.id) ? "earned" : "      ", a.label, a.description);
  }
  manager.RegisterUnlockCallback([](const rex::system::AchievementEvent& event) {
    REXLOG_INFO("[achievements] unlocked {} '{}' ({}G), saved", event.achievement.id,
                event.achievement.label, event.achievement.gamerscore);
  });
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_822C59D0) {
  const uint32_t task = ctx.r3.u32;
  const uint32_t begin = nbajam::Load32(base, task + 4);
  const uint32_t end = nbajam::Load32(base, task + 8);
  if (end >= begin && end - begin <= 8 * 64) {
    std::string ids;
    for (uint32_t p = begin; p < end; p += 8) {
      ids += fmt::format("{}{} (user {})", ids.empty() ? "" : ", ", nbajam::Load32(base, p + 4),
                         nbajam::Load32(base, p));
    }
    REXLOG_INFO("[achievements] the game writes {}", ids);
  }
  __imp__sub_822C59D0(ctx, base);
}

// XInputGetState(user, flags, XINPUT_STATE*): packet number, then the gamepad (buttons
// first). The game asks for the gamepad (flags 1) and then another device type (flags 8).
extern "C" REX_FUNC(sub_82A9C9A0) {
  const uint32_t user = ctx.r3.u32;
  const uint32_t flags = ctx.r4.u32;
  const uint32_t state = ctx.r5.u32;
  __imp__sub_82A9C9A0(ctx, base);
  if (ctx.r3.u32 != 0 || !state || ((flags & 0xFF) && !(flags & 1))) {
    return;
  }
  nbajam::RemapGamepad(user, base + state + 4);
  const uint16_t buttons = nbajam::Load16(base, state + 4);
  bool close = false;
  {
    std::lock_guard lock(nbajam::g_pads_mutex);
    auto& pad = nbajam::g_pads[nbajam::PadIndex(user)];
    pad.hidden &= buttons;
    const uint16_t pressed = buttons & ~pad.last & ~pad.hidden;
    pad.last = buttons;
    if (nbajam::g_list_open) {
      close = (pressed & nbajam::kCloseButtons) != 0;
      std::memset(base + state + 4, 0, 12);  // an idle controller
    } else if (pad.hidden) {
      nbajam::Store16(base, state + 4, buttons & ~pad.hidden);
    }
  }
  if (close) {
    nbajam::CloseAchievements();
  }
}

// XInputGetKeystroke(user, flags, XINPUT_KEYSTROKE*): virtual key, unicode, flags, user.
extern "C" REX_FUNC(sub_82A9CA70) {
  const uint32_t keystroke = ctx.r5.u32;
  __imp__sub_82A9CA70(ctx, base);
  if (ctx.r3.u32 != 0 || !keystroke) {
    return;
  }
  if (const uint16_t key = nbajam::Load16(base, keystroke + 0); key) {
    const uint16_t remapped = nbajam::RemapKeystroke(base[keystroke + 6], key);
    if (!remapped) {
      ctx.r3.u64 = nbajam::kErrorEmpty;  // a button remapped to none
      return;
    }
    nbajam::Store16(base, keystroke + 0, remapped);
  }
  const uint16_t button = nbajam::KeyButton(nbajam::Load16(base, keystroke + 0));
  const uint16_t flags = nbajam::Load16(base, keystroke + 4);
  const uint32_t user = base[keystroke + 6];
  if (nbajam::g_list_open) {
    if ((button & nbajam::kCloseButtons) && (flags & rex::input::X_INPUT_KEYSTROKE_KEYDOWN)) {
      nbajam::CloseAchievements();
    }
    ctx.r3.u64 = nbajam::kErrorEmpty;
    return;
  }
  if (button) {
    std::lock_guard lock(nbajam::g_pads_mutex);
    auto& pad = nbajam::g_pads[nbajam::PadIndex(user)];
    if (pad.hidden & button) {
      ctx.r3.u64 = nbajam::kErrorEmpty;
      if (flags & rex::input::X_INPUT_KEYSTROKE_KEYUP) {
        pad.hidden &= ~button;  // released
      }
    }
  }
}
