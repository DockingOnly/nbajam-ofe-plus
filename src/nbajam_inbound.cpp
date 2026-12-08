// The throw-in setup above 60 fps.
//
// Before a throw-in, the inbound rule (its update is sub_827C2040, rule r3) runs a setup phase
// (phase 2 at +144; +152 counts 60 Hz ticks from 0) in which every player walks to a spot, for
// up to 10 seconds. Each frame its setup check (sub_827B4588, vtable +48) sends each player
// toward his spot, and once the inbounder is in place it hurries the others: a player still in
// the far half from the inbounder (x * side < the line at +248, which is 0, midcourt) is
// teleported: straight to his spot if the spot is in that half too, otherwise onto the midcourt
// line (x = 0, his own z), on the way to it. With the teleport (queued with sub_8273E678 at
// priority 127) it turns him to the spot's facing (sub_82754668), not toward the spot.
//
// The next frame he walks on from the line. At 60 fps that first step already points into
// his spot's half and he never comes back. At 240 fps the first step is a quarter as long and
// starts along the spot's facing; for some spots that points back over the line into the far
// half, so the warp fires again, turns him back to the same facing, and so on every frame: he
// stood on the midcourt line until the setup's 10 seconds ran out. That was the 5 to 10 second
// wait before a throw-in at 240 fps, after a basket when a defender was still in the far half
// (a quick three from the left wing often left the shooter's teammate behind).
//
// Above 60 fps a player is now warped onto the line once a setup, as at 60 fps: if he is back
// in the far half in the frames after, the warp and its facing are left out and he walks on to
// his spot. Warps straight to a spot are unchanged. At 60 fps the game's own code runs.

#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_827C2040);  // inbound rule: update (rule r3, game r4)
extern "C" REX_FUNC(__imp__sub_8273E678);  // world: queue a teleport (r3 world, r4 player, r5 priority, v1 position)
extern "C" REX_FUNC(__imp__sub_82754668);  // world: queue a facing (r3 world, r4 player, r6 priority, f1 angle)

namespace {

// Return addresses of the setup check's warp: its teleport, and the facing that goes with it.
// At the teleport the check's r27 holds the rule.
constexpr uint32_t kWarpTeleportReturn = 0x827B4B78;
constexpr uint32_t kWarpFacingReturn = 0x827B4B84;

// Rule offsets.
constexpr uint32_t kPhase = 144;  // 2 = setup
constexpr uint32_t kLine = 248;   // the warp's line: the x the far half starts at (0, midcourt)

uint32_t LoadU32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

float LoadF(const uint8_t* base, uint32_t address) {
  const uint32_t v = LoadU32(base, address);
  float f;
  std::memcpy(&f, &v, sizeof(f));
  return f;
}

bool AboveSixty() {
  const double period_ms = nbajam::FramePeriodMs();
  return period_ms > 0 && 1000.0 / period_ms > 60.5;
}

// Players warped onto the line in the current setup, by rule (there is one inbound rule a match;
// room for a few).
struct Warped {
  uint32_t rule;
  uint32_t player;
};
Warped g_warped[16];
int g_warped_count = 0;
bool g_skip_facing = false;

bool WasWarped(uint32_t rule, uint32_t player) {
  for (int i = 0; i < g_warped_count; ++i) {
    if (g_warped[i].rule == rule && g_warped[i].player == player) return true;
  }
  return false;
}

void ForgetRule(uint32_t rule) {
  int n = 0;
  for (int i = 0; i < g_warped_count; ++i) {
    if (g_warped[i].rule != rule) g_warped[n++] = g_warped[i];
  }
  g_warped_count = n;
}

}  // namespace

// Out of the setup phase, the rule's next setup starts with no one warped.
extern "C" REX_FUNC(sub_827C2040) {
  const uint32_t rule = ctx.r3.u32;
  if (g_warped_count > 0 && LoadU32(base, rule + kPhase) != 2) ForgetRule(rule);
  __imp__sub_827C2040(ctx, base);
}

extern "C" REX_FUNC(sub_8273E678) {
  if (static_cast<uint32_t>(ctx.lr) != kWarpTeleportReturn || !AboveSixty()) {
    __imp__sub_8273E678(ctx, base);
    return;
  }
  const uint32_t rule = ctx.r27.u32;
  const uint32_t player = ctx.r4.u32;
  // v1 holds the guest vector byte-reversed: x is element 3.
  const float x = ctx.v1.f32[3];
  if (x != LoadF(base, rule + kLine)) {  // straight to his spot
    __imp__sub_8273E678(ctx, base);
    return;
  }
  if (WasWarped(rule, player)) {
    g_skip_facing = true;
    return;
  }
  if (g_warped_count < 16) g_warped[g_warped_count++] = {rule, player};
  __imp__sub_8273E678(ctx, base);
}

extern "C" REX_FUNC(sub_82754668) {
  if (g_skip_facing) {
    g_skip_facing = false;
    if (static_cast<uint32_t>(ctx.lr) == kWarpFacingReturn) return;
  }
  __imp__sub_82754668(ctx, base);
}
