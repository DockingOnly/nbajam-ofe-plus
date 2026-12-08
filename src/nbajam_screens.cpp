// Front-end screen tracking: see nbajam_screens.h.
//
// NotifyScreenChange (sub_8299EA00) takes two script values: the screen number
// (an int) and its path. It copies the path value into a global holder at
// 0x82B5FD48 (sub_8299DEF0) and passes both to the front end's listener. The
// holder's second word points to the string object, whose word at +8 points to
// the characters' header: length in the low 16 bits, characters 8 bytes on.
// The hook fetches argument 0 (the number) first, runs the original, then
// reads the path from the holder.

#include "nbajam_screens.h"
#include "nbajam_discord.h"
#include "nbajam_video_settings.h"

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

extern "C" REX_FUNC(__imp__sub_8299EA00);  // NotifyScreenChange
extern "C" REX_FUNC(__imp__sub_8232EEE8);  // script argument N (r3) -> value

namespace nbajam {
namespace {

constexpr uint32_t kPathHolder = 0x82B5FD48;
constexpr std::string_view kPrefix = "../bounce/screens/";

std::mutex g_mutex;
std::condition_variable g_changed;
std::string g_screen;

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

// Guest heap and image addresses only: anything else isn't a string object.
bool Plausible(uint32_t address) {
  return address >= 0x40000000 && address < 0xC0000000;
}

std::string ReadPath(const uint8_t* base) {
  const uint32_t object = Load32(base, kPathHolder + 4);
  if (!Plausible(object)) {
    return {};
  }
  const uint32_t chars = Load32(base, object + 8);
  if (!Plausible(chars)) {
    return {};
  }
  const uint32_t length = Load32(base, chars) & 0xFFFF;
  if (length == 0 || length > 200) {
    return {};
  }
  std::string path(reinterpret_cast<const char*>(base + chars + 8), length);
  if (path.starts_with(kPrefix)) {
    path.erase(0, kPrefix.size());
  }
  return path;
}

std::string Lower(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

bool Matches(const std::string& screen, std::string_view name) {
  if (screen.empty() || name.empty()) {
    return false;
  }
  const std::string s = Lower(screen);
  const std::string n = Lower(name);
  return s.size() >= n.size() && s.compare(s.size() - n.size(), n.size(), n) == 0 &&
         (s.size() == n.size() || s[s.size() - n.size() - 1] == '/');
}

}  // namespace

std::string CurrentScreen() {
  std::lock_guard lock(g_mutex);
  return g_screen;
}

bool WaitForScreen(std::string_view name, std::chrono::milliseconds timeout, std::string* last) {
  std::unique_lock lock(g_mutex);
  const bool found =
      g_changed.wait_for(lock, timeout, [&] { return Matches(g_screen, name); });
  if (last) {
    *last = g_screen;
  }
  return found;
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_8299EA00) {
  // Argument 0 (the screen number) while the script's arguments are still there.
  PPCContext probe = ctx;
  probe.r3.u64 = 0;
  __imp__sub_8232EEE8(probe, base);
  const uint32_t value = probe.r3.u32;

  __imp__sub_8299EA00(ctx, base);

  const auto id =
      nbajam::Plausible(value) ? static_cast<int32_t>(nbajam::Load32(base, value + 8)) : -1;
  std::string screen = id < 0 ? std::string() : nbajam::ReadPath(base);
  if (!screen.empty()) {
    REXLOG_INFO("screen: {} ({})", screen, id);
    nbajam::NoteScreenForVideoSettings(screen);
  }
  nbajam::NoteScreenForPresence(screen);
  {
    std::lock_guard lock(nbajam::g_mutex);
    nbajam::g_screen = std::move(screen);
  }
  nbajam::g_changed.notify_all();
}

