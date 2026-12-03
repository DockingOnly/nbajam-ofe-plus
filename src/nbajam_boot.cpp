// Skip intro: the boot goes straight to the title screen with "PRESS START" showing.
//
// The boot runs the EA SPORTS movie, then the Bootflow screens Legal and Logo (5 s each), then
// the title, which shows "PRESS START" after 4 s. None of them take input.
//
// The movie: the intro state's enter function (sub_82271138) hands the movie player (the
// global at 0x82B26AA4) its playlist through sub_82275918, which loads the list (one entry,
// EASbrand_eng_HD, at 0x82B26AA8) and calls the player's start, sub_82274758. The state's
// update (sub_82271188) moves on as soon as the player has no list (+0x48), which is where it
// is when the movie ends. Skipping the call leaves it with none, so the next update moves on.
//
// The screens: sub_822E3360(this, step) enters each Bootflow step and schedules a call to a
// script function through sub_823CFD08(scheduler, _, "_global", name, arg), with the delay in
// ms in f1: AdvanceBootflowScreen(step) after 5000 ms for Legal and Logo (called from
// 0x822E3438), and ShowPressStart after 4000 ms for the title (from 0x822E33AC). The hook
// shortens those two delays.

#include <cstdint>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(skip_intro, false, "nbajam/Game",
                    "Skip the EA SPORTS movie and the legal and logo screens at boot, and show "
                    "PRESS START on the title screen at once");

extern "C" REX_FUNC(__imp__sub_82275918);  // play the intro playlist
extern "C" REX_FUNC(__imp__sub_823CFD08);  // schedule a script call after a delay

namespace {

constexpr uint32_t kAdvanceBootflowReturn = 0x822E343C;  // Legal, Logo: AdvanceBootflowScreen
constexpr uint32_t kShowPressStartReturn = 0x822E33B0;   // title: ShowPressStart
// Short enough not to notice, long enough for the screen to finish entering first.
constexpr double kShortDelayMs = 100.0;

}  // namespace

extern "C" REX_FUNC(sub_82275918) {
  if (REXCVAR_GET(skip_intro)) {
    REXLOG_INFO("skip_intro: intro movie skipped");
    return;
  }
  __imp__sub_82275918(ctx, base);
}

extern "C" REX_FUNC(sub_823CFD08) {
  if (REXCVAR_GET(skip_intro)) {
    const auto from = static_cast<uint32_t>(ctx.lr);
    if (from == kAdvanceBootflowReturn || from == kShowPressStartReturn) {
      ctx.f1.f64 = kShortDelayMs;
    }
  }
  __imp__sub_823CFD08(ctx, base);
}
