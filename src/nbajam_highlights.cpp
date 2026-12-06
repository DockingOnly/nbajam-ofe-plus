// Post-match highlights above 60 fps.
//
// During play the post-match director saves highlight clips (dunks, steals, ...) out of the
// replay ring buffer into one clip buffer, which it allocates once in its setup
// (sub_82725730): 0x280000 bytes (2.5 MB) through the allocator sub_8223FA08 from the
// "HighlightManager::mPendingSaves::SaveData::buffer" category, stored with its size at clip
// slot +8 / +12. The replay save (sub_82677668) copies a clip's frames into that buffer and
// fails, returning 0, if they don't fit. A 3 s clip takes about 1.7 MB at 60 fps, so at 120 fps
// it needs about 3.4 MB and every save fails.
//
// With no clips the highlight reel (sub_82724ED0) comes out empty and never starts the
// director's post-match sequence (+190), the one that fades the screen back in after the
// buzzer's fade out. So above 60 fps the post-match screens stayed black.
//
// Above 60 fps the director gets a larger clip buffer, sized for the frame rate, from the
// runtime's system heap rather than the game's. The game still makes its own 2.5 MB
// allocation, so its heap is left exactly as at 60 fps; the director is lent the larger buffer
// in its place, and when the game frees it (sub_82244AB8) it frees its own allocation instead.
//
// 1.0 to 1.0.3 grew the game's own allocation instead, as far as its heap had room. At 240 fps
// that took about 5.25 MB, all the room the heap had, and a few minutes into a match some
// other allocation found none left: the game's memory-exhausted handler, then a crash.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "nbajam_frame_clock.h"

extern "C" REX_FUNC(__imp__sub_8223FA08);  // allocate (size r3, heap r4, name r5, align r6)
extern "C" REX_FUNC(__imp__sub_82244AB8);  // free (pointer r3)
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

double FrameRate() {
  const double period_ms = nbajam::FramePeriodMs();
  return period_ms > 0 ? 1000.0 / period_ms : 60.0;
}

// A 3 s clip took up to 1.7 MB at 60 fps; this allows that per 60 fps plus 15%.
uint32_t ClipBufferSizeForFrameRate(double rate) {
  const double wanted = 1.7 * 1.15 * 1048576.0 * std::min(rate, 240.0) / 60.0;
  return std::max(kClipBufferSize, (static_cast<uint32_t>(wanted) + kStep - 1) & ~(kStep - 1));
}

// A larger clip buffer, from the system heap, lent to a director in place of the game's own.
struct Buffer {
  uint32_t address = 0;
  uint32_t size = 0;
  uint32_t game_buffer = 0;  // the game's allocation it stands in for; 0 while not lent
};

std::mutex g_mutex;
std::vector<Buffer> g_buffers;
std::atomic<int> g_lent{0};  // buffers lent out, so the free hook can skip the lock

// The game's clip buffer from the allocation just made in the director's setup, waiting for
// the setup to store it in the clip slot; 0 if there is none to replace.
uint32_t g_new_game_buffer = 0;
uint32_t g_wanted_size = 0;

// Lends a buffer of at least `size` bytes in place of `game_buffer`: an idle one big enough,
// else a new one. Returns its address, 0 if the system heap has no room.
uint32_t Lend(uint32_t size, uint32_t game_buffer) {
  std::lock_guard lock(g_mutex);
  for (Buffer& b : g_buffers) {
    if (!b.game_buffer && b.size >= size) {
      b.game_buffer = game_buffer;
      g_lent.fetch_add(1);
      return b.address;
    }
  }
  auto* memory = REX_KERNEL_MEMORY();
  for (auto it = g_buffers.begin(); it != g_buffers.end();) {
    if (!it->game_buffer) {  // idle but too small (the frame rate went up): let it go
      memory->SystemHeapFree(it->address);
      it = g_buffers.erase(it);
    } else {
      ++it;
    }
  }
  const uint32_t address = memory->SystemHeapAlloc(size, 0x1000);
  if (!address) {
    return 0;
  }
  g_buffers.push_back({address, size, game_buffer});
  g_lent.fetch_add(1);
  return address;
}

// If `address` is a lent buffer, takes it back and returns the game's allocation it stood in
// for; otherwise returns `address`.
uint32_t Return(uint32_t address) {
  if (!address || g_lent.load() == 0) {
    return address;
  }
  std::lock_guard lock(g_mutex);
  for (Buffer& b : g_buffers) {
    if (b.game_buffer && b.address == address) {
      const uint32_t game_buffer = b.game_buffer;
      b.game_buffer = 0;
      g_lent.fetch_sub(1);
      return game_buffer;
    }
  }
  return address;
}

}  // namespace

// The allocation in the director's setup: the game's own, then above 60 fps the size the
// director will get instead, once the setup has stored the buffer in the clip slot.
extern "C" REX_FUNC(sub_8223FA08) {
  const bool clip_buffer = ctx.lr == kClipBufferCall && ctx.r3.u32 == kClipBufferSize;
  __imp__sub_8223FA08(ctx, base);
  if (!clip_buffer) {
    return;
  }
  g_new_game_buffer = 0;
  const double rate = FrameRate();
  if (rate > 60.5 && ctx.r3.u32) {
    g_new_game_buffer = ctx.r3.u32;
    g_wanted_size = ClipBufferSizeForFrameRate(rate);
  }
}

// Freeing (delete sub_8223FB80 ends here; the director's teardown calls it directly): a lent
// buffer goes back to the pool and the game frees its own allocation.
extern "C" REX_FUNC(sub_82244AB8) {
  const uint32_t address = ctx.r3.u32;
  ctx.r3.u64 = Return(address);
  if (ctx.r3.u32 != address) {
    REXLOG_INFO("[highlights] clip buffer given back; the game frees its own");
  }
  __imp__sub_82244AB8(ctx, base);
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
  const uint32_t game_buffer = g_new_game_buffer;
  g_new_game_buffer = 0;
  if (!game_buffer) {
    return;
  }
  // The clip slots: a vector of pointers at director +408 (begin) .. +412 (end).
  const uint32_t begin = Load32(base, director + 408);
  const uint32_t end = Load32(base, director + 412);
  for (uint32_t it = begin; it && it < end; it += 4) {
    const uint32_t slot = Load32(base, it);
    if (!slot || Load32(base, slot + 8) != game_buffer ||
        Load32(base, slot + 12) != kClipBufferSize) {
      continue;
    }
    const uint32_t buffer = Lend(g_wanted_size, game_buffer);
    if (!buffer) {
      REXLOG_WARN("[highlights] no room for a {:.2f} MB clip buffer; keeping the game's 2.5 MB",
                  g_wanted_size / 1048576.0);
      return;
    }
    Store32(base, slot + 8, buffer);
    Store32(base, slot + 12, g_wanted_size);
    REXLOG_INFO("[highlights] clip buffer {:.2f} MB for {:.0f} fps", g_wanted_size / 1048576.0,
                FrameRate());
    return;
  }
}
