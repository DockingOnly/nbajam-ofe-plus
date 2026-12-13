// Frame rate: see nbajam_frame_rate.h. Each frame is also handed to Dock UI's performance
// overlay (dock::perf), with the frame clock's target.
//
// sub_8250C590 is the XDK's D3D swap: it writes the swap packet (VdSwap) into the command
// buffer. The game swaps once a frame, when its own frame clock says a frame is due
// (nbajam_frame_clock.h), not on the guest vblank. So the gaps measured here are the guest's
// pacing; what the host display then shows depends on its refresh rate (60 fps on a 144 Hz
// screen holds frames for 2 or 3 refreshes unless variable refresh is on; the presenter
// presents at once and allows tearing, which is what variable refresh needs). When the
// display's refresh is being watched, the log also counts the refreshes between frames.

#include "nbajam_frame_rate.h"

#include "nbajam_frame_clock.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

#include <fmt/format.h>

#include <dock/dock_perf.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

REXCVAR_DEFINE_BOOL(frame_pacing_log, false, "nbajam/Video",
                    "Log every 5 seconds how evenly the game hands frames to D3D: the gaps "
                    "between frames against the frame rate's period (16.7 ms at 60 fps), and "
                    "how many display refreshes each frame spans");

extern "C" REX_FUNC(__imp__sub_8250C590);  // the game's D3D swap

namespace nbajam {
namespace {

using Clock = std::chrono::steady_clock;

std::atomic<uint64_t> g_frame_count{0};
std::atomic<double> g_fps{0};
std::atomic<double> g_frame_time_ms{0};

// Gaps between frames over one log window.
struct PacingWindow {
  double period_ms = 1000.0 / 60.0;  // the frame rate's
  uint32_t frames = 0;
  double sum_ms = 0;
  double sum_sq_ms = 0;
  double min_ms = 1e9;
  double max_ms = 0;
  uint32_t steady = 0;   // within 0.25 ms of the period
  uint32_t early = 0;    // over 2 ms short of the period: two frames close together
  uint32_t on_time = 0;  // within 2 ms of the period
  uint32_t slow = 0;     // over 2 ms long, under 1.5 periods
  uint32_t missed = 0;   // 1.5 periods or more: a frame skipped
  // Display refreshes between frames, while the display is watched: 1, 2, 3, 4 or more.
  uint32_t refreshes[5] = {};
  uint32_t refresh_frames = 0;

  void Add(double ms) {
    ++frames;
    sum_ms += ms;
    sum_sq_ms += ms * ms;
    min_ms = std::min(min_ms, ms);
    max_ms = std::max(max_ms, ms);
    if (std::abs(ms - period_ms) <= 0.25) {
      ++steady;
    }
    if (ms < period_ms - 2.0) {
      ++early;
    } else if (ms <= period_ms + 2.0) {
      ++on_time;
    } else if (ms < period_ms * 1.5) {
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
  static int64_t last_refresh = -1;

  static double target_period_ms = 0.0;

  const auto now = Clock::now();
  // Dock UI's performance overlay (F9): every frame, and the rate the frame clock aims for.
  dock::perf::FrameSwapped();
  if (const double period = FramePeriodMs(); period != target_period_ms && period > 0.0) {
    target_period_ms = period;
    dock::perf::SetTargetFps(1000.0 / period);
  }
  WatchPresents(g_frame_count.fetch_add(1, std::memory_order_relaxed) + 1);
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
  const int64_t refresh = DisplayRefreshCount();
  if (last_frame != Clock::time_point{}) {
    pacing.Add(std::chrono::duration<double, std::milli>(now - last_frame).count());
    if (refresh >= 0 && last_refresh >= 0) {
      ++pacing.refreshes[std::clamp<int64_t>(refresh - last_refresh, 0, 4)];
      ++pacing.refresh_frames;
    }
  } else {
    log_start = now;
    pacing.period_ms = FramePeriodMs();
  }
  last_frame = now;
  last_refresh = refresh;
  const double seconds = std::chrono::duration<double>(now - log_start).count();
  if (seconds >= 5.0 && pacing.frames) {
    const double mean = pacing.sum_ms / pacing.frames;
    const double sd =
        std::sqrt(std::max(0.0, pacing.sum_sq_ms / pacing.frames - mean * mean));
    const double pct = 100.0 / pacing.frames;
    std::string display;
    if (pacing.refresh_frames) {
      const double rpct = 100.0 / pacing.refresh_frames;
      display = fmt::format(" | display {:.2f} Hz, refreshes per frame: 0 {:.1f}%, 1 {:.1f}%, 2 {:.1f}%, "
                            "3 {:.1f}%, 4+ {:.1f}%",
                            DisplayRefreshHz(), pacing.refreshes[0] * rpct, pacing.refreshes[1] * rpct,
                            pacing.refreshes[2] * rpct, pacing.refreshes[3] * rpct,
                            pacing.refreshes[4] * rpct);
    }
    REXLOG_INFO(
        "[pacing] {:.1f} fps | gap {:.2f} ms average, {:.2f} sd, {:.1f}-{:.1f} | on time "
        "({:.1f} +-2 ms) {:.1f}%, steady (+-0.25 ms) {:.1f}%, early {:.1f}%, slow {:.1f}%, missed a frame {:.1f}%{}",
        pacing.frames / seconds, mean, sd, pacing.min_ms, pacing.max_ms, pacing.period_ms,
        pacing.on_time * pct, pacing.steady * pct, pacing.early * pct, pacing.slow * pct, pacing.missed * pct,
        display);
    pacing = {};
    pacing.period_ms = FramePeriodMs();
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
