// Achievements: see nbajam_achievements.h.
//
// The game writes achievements in sub_822C59D0(task): a task object holding a list of
// XUSER_ACHIEVEMENT (user index, achievement ID; 8 bytes each) from task+4 to task+8, which it
// passes to XUserWriteAchievements (sub_8254B810, XGI message 0xB0008) and waits for. The
// runtime then unlocks each ID it knows.
//
// The game reads the controller through two XDK wrappers: sub_82A9C9A0 is XInputGetState
// (user, flags, state) and sub_82A9CA70 is XInputGetKeystroke (user, flags, keystroke). While the
// panel is open both hand the game an idle controller (the panel reads the pads itself). Buttons
// held when the panel opens or closes stay hidden from the game until released, so the B that
// closes the panel does not also back out of the pause menu behind it. The settings menu
// (nbajam_settings_menu.h) gets the same, and Back + Start pressed together open it.

#include "nbajam_achievements.h"
#include "nbajam_remap.h"
#include "nbajam_settings_menu.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <dock/dock_achievements.h>
#include <fmt/format.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/system/util/xdbf_utils.h>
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

constexpr uint32_t kErrorEmpty = 0x10D2;  // X_ERROR_EMPTY: no keystroke waiting

std::function<void(bool)> g_show_achievements;

// Back + Start together open the settings menu.
constexpr uint16_t kMenuChord = X_INPUT_GAMEPAD_BACK | X_INPUT_GAMEPAD_START;

// Per controller, the buttons hidden from the game until released, and whether Back + Start
// were held at the last read.
struct Pad {
  uint16_t hidden = 0;
  bool chord = false;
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

// Whether the panel or the settings menu was open at the last controller read. Guarded by
// g_pads_mutex.
bool g_panel_seen_open = false;

// Whether the panel or the settings menu is open. When one has opened or closed since the last
// read, whatever is held now is hidden from the game until released (the read then trims it to
// what is held). Call with g_pads_mutex held.
bool PanelOpenLocked() {
  const bool open = dock::AchievementsPanelOpen() || SettingsMenuOpen();
  if (open != g_panel_seen_open) {
    g_panel_seen_open = open;
    for (auto& pad : g_pads) {
      pad.hidden = 0xFFFF;
    }
    REXLOG_INFO("[achievements] {}", open ? "a panel is open: the game sees an idle controller"
                                          : "no panel open");
  }
  return open;
}

std::string JsonString(const std::string& text) {
  std::string out = "\"";
  for (const unsigned char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          out += fmt::format("\\u{:04x}", c);
        } else {
          out += char(c);
        }
    }
  }
  return out + "\"";
}

// The launcher's achievements page (Dock UI's AchievementStore) reads this; the unlocks stay
// in the runtime's own <title>.toml beside it. Written at every start, so a new release's data replaces the old.
void ExportAchievements(rex::system::KernelState& kernel,
                        const std::vector<rex::system::AchievementInfo>& list,
                        const std::filesystem::path& user_data_root) {
  if (user_data_root.empty()) {
    return;
  }
  namespace fs = std::filesystem;
  const fs::path dir = user_data_root / "achievements";
  std::error_code ec;
  fs::create_directories(dir / "icons", ec);
  const auto db = kernel.title_xdbf();
  std::string json = fmt::format("{{\n  \"title_id\": \"{:08X}\",\n  \"achievements\": [",
                                 kernel.title_id());
  bool first = true;
  int icons = 0;
  for (const auto& a : list) {
    std::string icon;
    if (a.image_id && db.is_valid()) {
      if (const auto block = db.GetEntry(rex::system::util::XdbfSection::kImage, a.image_id)) {
        icon = fmt::format("icons/{}.png", a.image_id);
        std::ofstream file(dir / icon, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(block.buffer), std::streamsize(block.size));
        icons += file.good() ? 1 : 0;
      }
    }
    json += fmt::format(
        "{}\n    {{\"id\": {}, \"name\": {}, \"description\": {}, \"locked_description\": {}, "
        "\"gamerscore\": {}, \"icon\": {}}}",
        first ? "" : ",", a.id, JsonString(a.label), JsonString(a.description),
        JsonString(a.unachieved_description), a.gamerscore, JsonString(icon));
    first = false;
  }
  json += "\n  ]\n}\n";
  const fs::path path = dir / fmt::format("{:08X}.list.json", kernel.title_id());
  fs::path temp = path;
  temp += ".tmp";
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    file << json;
    if (!file.good()) {
      REXLOG_WARN("[achievements] could not write {}", temp.string());
      return;
    }
  }
  fs::rename(temp, path, ec);
  if (ec) {
    REXLOG_WARN("[achievements] could not write {}: {}", path.string(), ec.message());
    return;
  }
  REXLOG_INFO("[achievements] list for the launcher: {} ({} icons)", path.string(), icons);
}

}  // namespace

void SetAchievementsShower(std::function<void(bool show)> shower) {
  g_show_achievements = std::move(shower);
}

void OpenAchievements() {
  if (g_show_achievements) {
    g_show_achievements(true);
  }
}

void StartAchievements(const std::filesystem::path& user_data_root) {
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
  ExportAchievements(*kernel, list, user_data_root);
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
  std::lock_guard lock(nbajam::g_pads_mutex);
  const bool panel_open = nbajam::PanelOpenLocked();
  auto& pad = nbajam::g_pads[nbajam::PadIndex(user)];
  pad.hidden &= buttons;
  // Back + Start: the settings menu. Both stay hidden until released, so Start doesn't pause
  // the game as the menu opens. (Open, the menu closes itself on the same chord.)
  const bool chord = (buttons & nbajam::kMenuChord) == nbajam::kMenuChord;
  if (chord && !pad.chord && !panel_open) {
    nbajam::ToggleSettingsMenu();
    pad.hidden |= nbajam::kMenuChord;
  }
  pad.chord = chord;
  if (panel_open) {
    std::memset(base + state + 4, 0, 12);  // an idle controller
  } else if (pad.hidden) {
    nbajam::Store16(base, state + 4, buttons & ~pad.hidden);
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
  std::lock_guard lock(nbajam::g_pads_mutex);
  if (nbajam::PanelOpenLocked()) {
    ctx.r3.u64 = nbajam::kErrorEmpty;  // the panel has the controller
    return;
  }
  if (button) {
    auto& pad = nbajam::g_pads[nbajam::PadIndex(user)];
    if (pad.hidden & button) {
      ctx.r3.u64 = nbajam::kErrorEmpty;
      if (flags & rex::input::X_INPUT_KEYSTROKE_KEYUP) {
        pad.hidden &= ~button;  // released
      }
    }
  }
}
