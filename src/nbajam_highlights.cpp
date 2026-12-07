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
// The replay doesn't record every frame: its channel (record sub_82679578) counts frames
// (+52) and records one when the count divides by +56, which the game sets to 2: 30 Hz at
// 60 fps. Playback (sub_82677CA8) blends the two recorded frames either side of its time, so
// 30 Hz plays back smoothly. Above 60 fps this scales +56 with the frame rate (8 at 240, 4 at
// 120, 5 at 144), so the replay records at 30 Hz (or just under) as at 60 fps, and clips are
// the size the game was built for. Before that, a 3 s clip took about 1.6-2 MB at 60 fps,
// 3.3 MB at 120 and 6.5 MB at 240, and above 60 fps every save failed.
//
// Should a clip still not fit, above 60 fps it is saved shorter instead, keeping its end (the
// play itself).
//
// The clip buffer itself must stay at 2.5 MB. Each saved clip is written as a file to the
// game's in-memory file system (memmap:\clips\, written by an I/O job, sub_8221E098), whose
// storage is a fixed 105 MB: 42 clips of 2.5 MB. Clips are only deleted at halftime and at the
// end of the match, and a half saves up to about 40. 1.0 to 1.0.3 grew the clip buffer with the
// frame rate (5.25 MB at 240 fps), so clips grew too and the storage filled a few minutes into
// a half; the next clip then failed to get more storage (the out-of-memory handler, see
// nbajam_out_of_memory.cpp: "[MemMap] Foreign storage pool" from "Sys::Cache") and the game
// crashed writing it.

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_82677668);  // save a clip from the replay buffer
extern "C" REX_FUNC(__imp__sub_82679578);  // replay channel: record this frame (or not)
extern "C" REX_FUNC(__imp__sub_827FC000);  // replay: an object's state in the two frames played

namespace {

double FrameRate() {
  const double period_ms = nbajam::FramePeriodMs();
  return period_ms > 0 ? 1000.0 / period_ms : 60.0;
}

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

// Per replay channel: the game's own "record every N frames" and the N we set in its place.
struct Channel {
  uint32_t game_every = 0;
  uint32_t our_every = 0;
};
std::mutex g_mutex;
std::unordered_map<uint32_t, Channel> g_channels;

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

// A replay channel's record (channel r3): it counts frames (+52) and records when the count
// divides by +56. Above 60 fps +56 is scaled up so it records as often per second as at 60 fps
// (rounded so it is never more often).
extern "C" REX_FUNC(sub_82679578) {
  const uint32_t channel = ctx.r3.u32;
  const uint32_t every = Load32(base, channel + 56);
  const double rate = FrameRate();
  {
    std::lock_guard lock(g_mutex);
    Channel& c = g_channels[channel];
    if (every != c.our_every) {
      c.game_every = every;  // set by the game (a new channel, or reset)
    }
    uint32_t want = c.game_every;
    if (rate > 60.5 && c.game_every) {
      want = static_cast<uint32_t>(std::ceil(c.game_every * rate / 60.0 - 0.01));
    }
    if (want && want != every) {
      Store32(base, channel + 56, want);
      REXLOG_INFO("[highlights] replay records every {} frames ({:.1f} Hz) at {:.0f} fps "
                  "(the game's {} at 60 fps)",
                  want, rate / want, rate, c.game_every);
    }
    c.our_every = want;
  }
  __imp__sub_82679578(ctx, base);
}

// Replay playback looks an object up in the two recorded frames either side of the playback
// time (sub_827FC000: object r3, id r4; out frame A *r5, frame B *r6, blend *r7). Every caller
// checks frame A, but the camera's (sub_823B7688, and its sibling at 0x823B2C20) then reads frame
// B unchecked whenever the blend isn't 0; one caller (0x8264EAA0) does check, and uses frame A
// alone. Once, in testing at 240 fps, the halftime screen crashed reading a missing frame B
// (guest 0 at 0x823B76F8). It never recurred, and a normal half makes some 420,000 lookups
// without one, so the cause is unknown; an object missing from frame B now holds its frame A
// state, as that checking caller does.
extern "C" REX_FUNC(sub_827FC000) {
  const uint32_t out_a = ctx.r5.u32, out_b = ctx.r6.u32, id = ctx.r4.u32, caller = ctx.lr;
  __imp__sub_827FC000(ctx, base);
  const uint32_t a = Load32(base, out_a), b = Load32(base, out_b);
  if (a && !b) {
    Store32(base, out_b, a);
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 5) {
      REXLOG_INFO("[highlights] replay object {} missing from the next recorded frame (lr {:08X}); "
                  "holding the previous one", id, caller);
    }
  }
}
