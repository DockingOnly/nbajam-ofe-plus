// Frame rate: see nbajam_frame_rate.h.
//
// sub_8250C590 is the XDK's D3D swap: it writes the swap packet (VdSwap) into the command
// buffer. The game swaps once a frame and its frames follow the vblank, which the runtime
// makes with a 60 Hz timer (GraphicsSystem's vsync worker), not from the host display's
// refresh. So the gaps measured here are the guest's pacing; what the host display
// then shows depends on its refresh rate (60 fps on a 144 Hz screen holds frames for 2 or 3
// refreshes unless variable refresh is on; the presenter presents at once and allows tearing,
// which is what variable refresh needs).

#include "nbajam_frame_rate.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(frame_pacing_log, false, "nbajam/Video",
                    "Log every 5 seconds how evenly the game hands frames to D3D: the gaps "
                    "between frames against the 60 Hz vblank (16.7 ms)");

extern "C" REX_FUNC(__imp__sub_8250C590);  // the game's D3D swap

namespace nbajam {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kVblankMs = 1000.0 / 60.0;

std::atomic<uint64_t> g_frame_count{0};
std::atomic<double> g_fps{0};
std::atomic<double> g_frame_time_ms{0};

// Gaps between frames over one log window.
struct PacingWindow {
  uint32_t frames = 0;
  double sum_ms = 0;
  double sum_sq_ms = 0;
  double min_ms = 1e9;
  double max_ms = 0;
  uint32_t early = 0;    // under 14.7 ms: two frames close together
  uint32_t on_time = 0;  // within 2 ms of a vblank
  uint32_t slow = 0;     // 18.7-25 ms
  uint32_t missed = 0;   // 25 ms or more: at least one vblank without a new frame

  void Add(double ms) {
    ++frames;
    sum_ms += ms;
    sum_sq_ms += ms * ms;
    min_ms = std::min(min_ms, ms);
    max_ms = std::max(max_ms, ms);
    if (ms < kVblankMs - 2.0) {
      ++early;
    } else if (ms <= kVblankMs + 2.0) {
      ++on_time;
    } else if (ms < 25.0) {
      ++slow;
    } else {
      ++missed;
    }
  }
};

// Called once per frame from the swap, always on the game's render thread, so the statics
// have one writer.
void CountFrame() {
  static Clock::time_point window_start = Clock::now();
  static uint32_t window_frames = 0;
  static Clock::time_point last_frame{};
  static Clock::time_point log_start = window_start;
  static PacingWindow pacing;

  const auto now = Clock::now();
  g_frame_count.fetch_add(1, std::memory_order_relaxed);
  ++window_frames;
  const double window = std::chrono::duration<double>(now - window_start).count();
  if (window >= 0.5) {
    g_fps.store(window_frames / window, std::memory_order_relaxed);
    g_frame_time_ms.store(window * 1000.0 / window_frames, std::memory_order_relaxed);
    window_start = now;
    window_frames = 0;
  }

  if (!REXCVAR_GET(frame_pacing_log)) {
    last_frame = {};
    return;
  }
  if (last_frame != Clock::time_point{}) {
    pacing.Add(std::chrono::duration<double, std::milli>(now - last_frame).count());
  } else {
    log_start = now;
  }
  last_frame = now;
  const double seconds = std::chrono::duration<double>(now - log_start).count();
  if (seconds >= 5.0 && pacing.frames) {
    const double mean = pacing.sum_ms / pacing.frames;
    const double sd =
        std::sqrt(std::max(0.0, pacing.sum_sq_ms / pacing.frames - mean * mean));
    const double pct = 100.0 / pacing.frames;
    REXLOG_INFO(
        "[pacing] {:.1f} fps | gap {:.2f} ms average, {:.2f} sd, {:.1f}-{:.1f} | on time "
        "(16.7 +-2 ms) {:.1f}%, early {:.1f}%, slow {:.1f}%, missed a vblank {:.1f}%",
        pacing.frames / seconds, mean, sd, pacing.min_ms, pacing.max_ms, pacing.on_time * pct,
        pacing.early * pct, pacing.slow * pct, pacing.missed * pct);
    pacing = {};
    log_start = now;
  }
}

}  // namespace

rex::ui::FrameStats GuestFrameStats() {
  rex::ui::FrameStats stats;
  stats.frame_count = g_frame_count.load(std::memory_order_relaxed);
  stats.fps = g_fps.load(std::memory_order_relaxed);
  stats.frame_time_ms = g_frame_time_ms.load(std::memory_order_relaxed);
  return stats;
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_8250C590) {
  nbajam::CountFrame();
  __imp__sub_8250C590(ctx, base);
}
