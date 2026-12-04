// Controller button remapping: see nbajam_remap.h.

#include "nbajam_remap.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(remap_pad1, "", "nbajam/Input",
                      "Controller 1 button remap, e.g. \"a=b, b=a\" (names: a b x y lb rb lt rt "
                      "back start ls rs up down left right none)");
REXCVAR_DEFINE_STRING(remap_pad2, "", "nbajam/Input", "Controller 2 button remap");
REXCVAR_DEFINE_STRING(remap_pad3, "", "nbajam/Input", "Controller 3 button remap");
REXCVAR_DEFINE_STRING(remap_pad4, "", "nbajam/Input", "Controller 4 button remap");

namespace nbajam {
namespace {

// Inputs: the 14 XInput buttons, then the two triggers as buttons.
struct Input {
  const char* name;
  uint16_t bit;  // XINPUT_GAMEPAD_* (0 for the triggers)
  uint16_t vk;   // VK_PAD_*
};
constexpr int kLeftTrigger = 14, kRightTrigger = 15, kInputs = 16, kNone = -1;
constexpr std::array<Input, kInputs> kInput{{
    {"up", 0x0001, 0x5810},     {"down", 0x0002, 0x5811}, {"left", 0x0004, 0x5812},
    {"right", 0x0008, 0x5813},  {"start", 0x0010, 0x5814}, {"back", 0x0020, 0x5815},
    {"ls", 0x0040, 0x5816},     {"rs", 0x0080, 0x5817},   {"lb", 0x0100, 0x5805},
    {"rb", 0x0200, 0x5804},     {"a", 0x1000, 0x5800},    {"b", 0x2000, 0x5801},
    {"x", 0x4000, 0x5802},      {"y", 0x8000, 0x5803},    {"lt", 0, 0x5806},
    {"rt", 0, 0x5807},
}};
constexpr uint8_t kTriggerThreshold = 30;  // XINPUT_GAMEPAD_TRIGGER_THRESHOLD

int InputByName(std::string_view name) {
  if (name == "none") {
    return kNone;
  }
  for (int i = 0; i < kInputs; ++i) {
    if (name == kInput[i].name) {
      return i;
    }
  }
  return -2;
}

struct Map {
  std::string source;  // the setting it was parsed from
  bool identity = true;
  std::array<int, kInputs> to{};  // the game input each pad input acts as
};

std::mutex g_mutex;
std::array<Map, 4> g_maps;

std::string Trim(std::string_view s) {
  const size_t a = s.find_first_not_of(" \t");
  const size_t b = s.find_last_not_of(" \t");
  return a == std::string_view::npos ? std::string() : std::string(s.substr(a, b - a + 1));
}

void Parse(Map& map, const std::string& text, uint32_t user) {
  map.source = text;
  map.identity = true;
  for (int i = 0; i < kInputs; ++i) {
    map.to[i] = i;
  }
  std::string lower(text);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  size_t start = 0;
  while (start <= lower.size()) {
    size_t end = lower.find(',', start);
    if (end == std::string::npos) {
      end = lower.size();
    }
    const std::string pair = Trim(std::string_view(lower).substr(start, end - start));
    start = end + 1;
    if (pair.empty()) {
      continue;
    }
    const size_t eq = pair.find('=');
    const int from = eq == std::string::npos ? -2 : InputByName(Trim(pair.substr(0, eq)));
    const int to = eq == std::string::npos ? -2 : InputByName(Trim(pair.substr(eq + 1)));
    if (from < 0 || to == -2) {
      REXLOG_WARN("remap_pad{}: '{}' isn't pad=game (names: a b x y lb rb lt rt back start ls "
                  "rs up down left right none)",
                  user + 1, pair);
      continue;
    }
    map.to[from] = to;
    map.identity = false;
  }
  if (!map.identity) {
    REXLOG_INFO("remap_pad{}: {}", user + 1, text);
  }
}

// The map for a user, parsed again when its setting changed.
const Map* MapFor(uint32_t user) {
  if (user >= 4) {
    return nullptr;
  }
  static constexpr const char* kNames[] = {"remap_pad1", "remap_pad2", "remap_pad3",
                                           "remap_pad4"};
  const std::string text = rex::cvar::GetFlagByName(kNames[user]);
  Map& map = g_maps[user];
  if (text != map.source) {
    Parse(map, text, user);
  }
  return map.identity ? nullptr : &map;
}

}  // namespace

void RemapGamepad(uint32_t user, uint8_t* gamepad) {
  std::lock_guard lock(g_mutex);
  const Map* map = MapFor(user);
  if (!map) {
    return;
  }
  const uint16_t buttons = static_cast<uint16_t>(gamepad[0] << 8 | gamepad[1]);
  const uint8_t triggers[2] = {gamepad[2], gamepad[3]};
  uint16_t out_buttons = 0;
  uint8_t out_triggers[2] = {0, 0};
  for (int i = 0; i < kInputs; ++i) {
    const bool is_trigger = i >= kLeftTrigger;
    const uint8_t amount =
        is_trigger ? triggers[i - kLeftTrigger] : ((buttons & kInput[i].bit) ? 255 : 0);
    const int to = map->to[i];
    if (to == kNone || amount == 0) {
      continue;
    }
    if (to >= kLeftTrigger) {
      // A trigger keeps its travel; a button pressed is a trigger fully pulled.
      uint8_t& t = out_triggers[to - kLeftTrigger];
      t = std::max(t, amount);
    } else if (!is_trigger || amount > kTriggerThreshold) {
      out_buttons |= kInput[to].bit;
    }
  }
  gamepad[0] = static_cast<uint8_t>(out_buttons >> 8);
  gamepad[1] = static_cast<uint8_t>(out_buttons);
  gamepad[2] = out_triggers[0];
  gamepad[3] = out_triggers[1];
}

uint16_t RemapKeystroke(uint32_t user, uint16_t virtual_key) {
  std::lock_guard lock(g_mutex);
  const Map* map = MapFor(user);
  if (!map) {
    return virtual_key;
  }
  for (int i = 0; i < kInputs; ++i) {
    if (kInput[i].vk == virtual_key) {
      const int to = map->to[i];
      return to == kNone ? 0 : kInput[to].vk;
    }
  }
  return virtual_key;  // stick directions and the rest
}

}  // namespace nbajam
