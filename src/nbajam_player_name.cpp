// Your name: see nbajam_player_name.h.

#include "nbajam_player_name.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>

#include "nbajam_runtime_export.h"

REXCVAR_DEFINE_STRING(player_name, "", "nbajam/Game",
                      "Your name: player 1's in the game. Letters, digits and single spaces, "
                      "starting with a letter, up to 15 characters (empty = the profile's, "
                      "\"User\")")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace nbajam {

std::string CleanName(std::string_view raw, size_t limit) {
  std::string name;
  bool space = false;
  for (const char c : raw) {
    const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    const bool digit = c >= '0' && c <= '9';
    if (c == ' ') {
      space = true;
    } else if (letter || (digit && !name.empty())) {
      if (space && !name.empty()) {
        name += ' ';
      }
      name += c;
      space = false;
    }
  }
  name.resize(std::min(name.size(), limit));
  while (!name.empty() && name.back() == ' ') {
    name.pop_back();
  }
  return name;
}

std::string PlayerName(size_t limit) {
  std::string name = CleanName(REXCVAR_GET(player_name), limit);
  if (name.empty()) {
    name = REX_KERNEL_STATE()->user_profile()->name().substr(0, limit);
  }
  return name;
}

}  // namespace nbajam

// With online play built in, nbajam_net.cpp hooks these two calls itself: it names player 1
// with PlayerName too, and online players as well.
#if !defined(NBAJAM_ONLINE)

namespace {

// Overwrites player 1's NUL-terminated name buffer with PlayerName.
void StorePlayerName(uint8_t* buffer, uint32_t size) {
  if (size == 0) {
    return;
  }
  const std::string name = nbajam::PlayerName(15);
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) {
    REXLOG_INFO("player 1 is named '{}'", name);
  }
  const size_t n = std::min<size_t>(name.size(), size - 1);
  std::memset(buffer, 0, size);
  std::memcpy(buffer, name.data(), n);
}

}  // namespace

// Player 1 keeps the signed-in profile and goes by player_name.
extern "C" REX_FUNC(__imp__XamUserGetSigninInfo) {
  static const nbajam::GuestFunc original =
      nbajam::ResolveRuntimeExport("__imp__XamUserGetSigninInfo");
  const uint32_t user_index = ctx.r3.u32;
  const uint32_t info = ctx.r5.u32;
  original(ctx, base);
  if (user_index == 0 && info && ctx.r3.u32 == 0) {
    StorePlayerName(base + info + 0x18, 16);  // X_USER_SIGNIN_INFO::szUserName[16]
  }
}

extern "C" REX_FUNC(__imp__XamUserGetName) {
  static const nbajam::GuestFunc original = nbajam::ResolveRuntimeExport("__imp__XamUserGetName");
  const uint32_t user_index = ctx.r3.u32, buffer = ctx.r4.u32, length = ctx.r5.u32;
  original(ctx, base);
  if (user_index == 0 && ctx.r3.u32 == 0 && buffer && length) {
    StorePlayerName(base + buffer, std::min<uint32_t>(length, 16));
  }
}

#endif  // !NBAJAM_ONLINE
