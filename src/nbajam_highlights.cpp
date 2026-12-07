// Post-match highlights above 60 fps.
//
// During play the post-match director saves highlight clips (dunks, steals, ...) out of the
// replay ring buffer into one clip buffer, which it allocates once in its setup
// (sub_82725730): 0x280000 bytes (2.5 MB). The replay save (sub_82677668) copies a clip's
// frames into that buffer and fails, returning 0, if they don't fit.
//
// With no clips the highlight reel (sub_82724ED0) comes out empty and never starts the
// director's post-match sequence (+190), the one that fades the screen back in after the
// buzzer's fade out. So above 60 fps the post-match screens stayed black.
//
// The replay records at a fixed share of the frames, so a 3 s clip takes about 1.6-2 MB at
// 60 fps, about 3.3 MB at 120 fps and about 6.5 MB at 240 fps, and above 60 fps every save
// failed. Above 60 fps a clip that doesn't fit is saved shorter instead, keeping its end (the
// play itself): at 240 fps about the last second of it.
//
// The clip buffer itself must stay at 2.5 MB. Each saved clip is written as a file to the
// game's in-memory file system (memmap:\clips\, written by an I/O job, sub_8221E098), whose
// storage is a fixed 105 MB: 42 clips of 2.5 MB. Clips are only deleted at halftime and at the
// end of the match, and a half saves up to about 40. 1.0 to 1.0.3 grew the clip buffer with the
// frame rate (5.25 MB at 240 fps), so clips grew too and the storage filled a few minutes into
// a half; the next clip then failed to get more storage (the out-of-memory handler, see
// nbajam_out_of_memory.cpp: "[MemMap] Foreign storage pool" from "Sys::Cache") and the game
// crashed writing it.

#include <cstdint>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_82677668);  // save a clip from the replay buffer

namespace {

double FrameRate() {
  const double period_ms = nbajam::FramePeriodMs();
  return period_ms > 0 ? 1000.0 / period_ms : 60.0;
}

}  // namespace

// Saving a clip (replay r3, start r4 and end r5 in ns, buffer r6 of r7 bytes; returns the
// bytes used, 0 if it didn't fit). Above 60 fps a clip that doesn't fit is saved shorter,
// keeping its end, so the highlight reel isn't left empty.
extern "C" REX_FUNC(sub_82677668) {
  const PPCContext in = ctx;
  __imp__sub_82677668(ctx, base);
  if (ctx.r3.u32 || FrameRate() <= 60.5) {
    return;
  }
  const int64_t start = in.r4.s64, end = in.r5.s64;
  for (const double keep : {0.8, 0.65, 0.5, 0.42, 0.35, 0.3, 0.25, 0.2, 0.15}) {
    PPCContext attempt = in;
    attempt.r4.s64 = end - static_cast<int64_t>((end - start) * keep);
    __imp__sub_82677668(attempt, base);
    if (attempt.r3.u32) {
      REXLOG_INFO("[highlights] clip saved at {:.0f}% of its length to fit", keep * 100);
      ctx = attempt;
      return;
    }
  }
}

