// Post-match highlights above 60 fps.
//
// During play the post-match director saves highlight clips (dunks, steals, ...) out of the
// replay ring buffer into one clip buffer, which it allocates once in its setup
// (sub_82725730): 0x280000 bytes (2.5 MB) through the allocator sub_8223FA08, stored with its
// size at clip slot +8 / +12. The replay save (sub_82677668) copies a clip's frames into that
// buffer and fails, returning 0, if they don't fit. A 3 s clip takes about 1.7 MB at 60 fps,
// so at 120 fps it needs about 3.4 MB and every save fails.
//
// With no clips the highlight reel (sub_82724ED0) comes out empty and never starts the
// director's post-match sequence (+190), the one that fades the screen back in after the
// buzzer's fade out. So above 60 fps the post-match screens stayed black.
//
// This makes that one allocation grow with the frame rate, as far as the game's heap allows
// (about 5 MB: enough for 144 fps), and puts the new size in the clip slot. Where a clip
// still doesn't fit (240 fps), it is saved shorter instead of not at all.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_8223FA08);  // allocate (size r3, heap r4, name r5, align r6)
extern "C" REX_FUNC(__imp__sub_82725730);  // post-match director setup
extern "C" REX_FUNC(__imp__sub_82677668);  // save a clip from the replay buffer

namespace {

constexpr uint32_t kClipBufferSize = 0x280000;
constexpr uint32_t kClipBufferCall = 0x82725AE4;  // return address of the allocation in setup
constexpr uint32_t kStep = 0x40000;

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t v;
  std::memcpy(&v, base + address, sizeof(v));
  return __builtin_bswap32(v);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

// The clip buffer size the director got last, or 0 if it got the game's own size.
uint32_t g_clip_buffer_size = 0;

double FrameRate() {
  const double period_ms = nbajam::FramePeriodMs();
  return period_ms > 0 ? 1000.0 / period_ms : 60.0;
}

// A 3 s clip took up to 1.7 MB at 60 fps; this allows that per 60 fps plus 15%.
uint32_t ClipBufferSizeForFrameRate(double rate) {
  const double wanted = 1.7 * 1.15 * 1048576.0 * std::min(rate, 240.0) / 60.0;
  return std::max(kClipBufferSize, (static_cast<uint32_t>(wanted) + kStep - 1) & ~(kStep - 1));
}

}  // namespace

// The allocation in the director's setup: the largest buffer up to the wanted size that the
// game's heap has room for, never less than the game's own.
extern "C" REX_FUNC(sub_8223FA08) {
  if (ctx.lr != kClipBufferCall || ctx.r3.u32 != kClipBufferSize) {
    __imp__sub_8223FA08(ctx, base);
    return;
  }
  g_clip_buffer_size = 0;
  const double rate = FrameRate();
  const uint32_t wanted = rate > 60.5 ? ClipBufferSizeForFrameRate(rate) : kClipBufferSize;
  for (uint32_t size = wanted; size > kClipBufferSize; size -= kStep) {
    PPCContext attempt = ctx;
    attempt.r3.u64 = size;
    __imp__sub_8223FA08(attempt, base);
    if (attempt.r3.u32) {
      g_clip_buffer_size = size;
      ctx = attempt;
      REXLOG_INFO("[highlights] clip buffer {:.2f} MB for {:.0f} fps (wanted {:.2f} MB)",
                  size / 1048576.0, rate, wanted / 1048576.0);
      return;
    }
  }
  if (wanted != kClipBufferSize) {
    REXLOG_WARN("[highlights] no room for a larger clip buffer at {:.0f} fps", rate);
  }
  __imp__sub_8223FA08(ctx, base);
}

// Saving a clip (replay r3, start r4 and end r5 in ns, buffer r6 of r7 bytes; returns the
// bytes used, 0 if it didn't fit). Above 60 fps a clip that still doesn't fit is saved
// shorter, keeping its end (the play itself), so the highlight reel isn't left empty.
extern "C" REX_FUNC(sub_82677668) {
  const PPCContext in = ctx;
  __imp__sub_82677668(ctx, base);
  if (ctx.r3.u32 || FrameRate() <= 60.5) {
    return;
  }
  const int64_t start = in.r4.s64, end = in.r5.s64;
  for (const double keep : {0.8, 0.65, 0.5, 0.35}) {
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

extern "C" REX_FUNC(sub_82725730) {
  const uint32_t director = ctx.r3.u32;
  __imp__sub_82725730(ctx, base);
  if (!g_clip_buffer_size) {
    return;
  }
  // The clip slots: a vector of pointers at director +408 (begin) .. +412 (end).
  const uint32_t begin = Load32(base, director + 408);
  const uint32_t end = Load32(base, director + 412);
  for (uint32_t it = begin; it && it < end; it += 4) {
    const uint32_t slot = Load32(base, it);
    if (slot && Load32(base, slot + 12) == kClipBufferSize) {
      Store32(base, slot + 12, g_clip_buffer_size);
    }
  }
  g_clip_buffer_size = 0;
}
