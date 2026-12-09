// Frame clock: see nbajam_frame_clock.h.
//
// sub_823CC728(loop) is the frame-due check. It returns 0 while the loop is held (+48 above
// zero), else adds the clock's advance to +104 and returns 1 once +104 plus the carry at +112
// reaches the target at +72. sub_823CC7C0(loop) then starts the frame: it carries the overshoot
// to the next frame (+112) and works out the frame's time step (+132, seconds), which is the
// target itself for the logic loop and the measured time for the render loop.
// sub_823CCCF0 is the clock both use: (kernel tick count + 1) * 1,000,000 ns.

#include "nbajam_frame_clock.h"
#include "nbajam_lockstep.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

#include <fmt/format.h>
#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/string/utf8.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/presenter.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
#endif

REXCVAR_DECLARE(bool, frame_pacing_log);  // nbajam_frame_rate.cpp

REXCVAR_DEFINE_BOOL(precise_frame_clock, true, "nbajam/Video",
                    "Time the game's frames with a nanosecond clock. Off, the game uses the "
                    "kernel's millisecond tick count and frames come 16 or 17 ms apart");
REXCVAR_DEFINE_INT32(frame_rate, 60, "nbajam/Video",
                     "Frames per second the game aims for (20-240; 0 follows the display's "
                     "refresh rate, or a frame cap below it, such as the driver's). The game "
                     "logic steps 1/frame_rate each frame, so the game runs at its normal speed "
                     "at any rate");
REXCVAR_DEFINE_BOOL(display_frame_sync, false, "nbajam/Video",
                    "Start each frame on a refresh of the display showing the game when "
                    "frame_rate divides its refresh rate (60 fps on a 60, 120 or 240 Hz display), "
                    "and present without tearing. Otherwise frames follow the clock");

extern "C" REX_FUNC(__imp__sub_823CCCF0);  // the frame clock
extern "C" REX_FUNC(__imp__sub_823CC728);  // is a frame due
extern "C" REX_FUNC(__imp__sub_823CC7C0);  // start the frame

namespace nbajam {
namespace {

constexpr int64_t kGameTargetNs = 16666668;  // the game's own: 60 fps

// The display being watched: its measured refresh period (0 until known), whether that is
// steady (a variable refresh display follows the game's frames instead), its mode's nominal
// period, refreshes so far (-1 until watched) and when the last one came (steady clock, ns).
std::atomic<int64_t> g_refresh_period_ns{0};
std::atomic<bool> g_refresh_steady{false};
std::atomic<int64_t> g_nominal_period_ns{0};
std::atomic<int64_t> g_refreshes{-1};
std::atomic<int64_t> g_last_refresh_ns{0};
// With frame_rate 0: the longest frame period that gets every frame to the screen, when
// something outside the game holds presents under the display's refresh; 0 while none has
// been seen. Cleared when the game's display changes.
std::atomic<int64_t> g_screen_period_ns{0};
// The guest refresh rate ConfigureFrameClock set up, which the guest vblank goes back to when
// g_screen_period_ns is cleared.
std::atomic<double> g_start_guest_refresh_hz{0};

// Above 60 fps the render loop waits for the guest vblank as well as the clock, so a frame
// due between two vblanks waits for the second one. So the guest vblank runs at the aim's
// rate, and moves when the aim does (the runtime picks the change up). Full precision: a
// vblank a hair off the aim makes one frame wait an extra vblank only every few hours.
void SetGuestRefreshHz(double hz) {
  rex::cvar::SetFlagByName("video_mode_refresh_rate",
                           fmt::format("{}", std::clamp(hz, 24.0, 240.0)));
}

inline uint32_t Load32(uint8_t* base, uint32_t address) {
  return __builtin_bswap32(*reinterpret_cast<volatile uint32_t*>(base + address));
}

inline int64_t Load64(uint8_t* base, uint32_t address) {
  return static_cast<int64_t>(
      __builtin_bswap64(*reinterpret_cast<volatile uint64_t*>(base + address)));
}

inline void Store64(uint8_t* base, uint32_t address, int64_t value) {
  *reinterpret_cast<volatile uint64_t*>(base + address) =
      __builtin_bswap64(static_cast<uint64_t>(value));
}

int64_t SteadyNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// The game's clock in nanoseconds: guest uptime, on the same scale as the original (which is
// one millisecond ahead of the tick count).
int64_t PreciseClockNs() {
  using rex::chrono::Clock;
  const uint64_t uptime_100ns = Clock::QueryGuestSystemTime() - Clock::guest_system_time_base();
  return static_cast<int64_t>(uptime_100ns) * 100 + 1000000;
}

bool DisplayFresh() {
  const int64_t last = g_last_refresh_ns.load(std::memory_order_relaxed);
  return last && SteadyNs() - last < 100000000;  // a refresh in the last 100 ms
}

// Online, lockstep needs every PC to step the logic alike: 60 fps (nbajam_lockstep.h).
bool HeldAt60() {
  static std::atomic<bool> held{false};
  const bool now = nbajam::OnlineLogicLocked();
  if (held.exchange(now) != now && REXCVAR_GET(frame_rate) != 60) {
    REXLOG_INFO("[frame clock] {}", now ? "online game: holding the logic at 60 fps"
                                        : fmt::format("back to frame rate {}",
                                                      REXCVAR_GET(frame_rate)));
  }
  return now;
}

int64_t TargetNs() {
  const int32_t rate = REXCVAR_GET(frame_rate);
  if (rate == 60 || HeldAt60()) {
    return kGameTargetNs;
  }
  if (rate <= 0) {
    // The display's measured refresh when it is steady, else its mode's; slower when frames
    // reach the screen less often than that (WatchPresents).
    const int64_t measured = g_refresh_period_ns.load(std::memory_order_relaxed);
    const int64_t nominal = g_nominal_period_ns.load(std::memory_order_relaxed);
    const int64_t display = measured > 0 && g_refresh_steady.load(std::memory_order_relaxed)
                                ? measured
                            : nominal > 0 ? nominal
                                          : kGameTargetNs;
    return std::max(display, g_screen_period_ns.load(std::memory_order_relaxed));
  }
  return std::llround(1e9 / std::clamp(rate, 20, 240));
}

// Display refreshes per frame when the frame target fits the display's refresh, else 0.
int64_t RefreshesPerFrame(int64_t target_ns) {
  const int64_t period = g_refresh_period_ns.load(std::memory_order_relaxed);
  if (period <= 0 || !g_refresh_steady.load(std::memory_order_relaxed) || !DisplayFresh()) {
    return 0;
  }
  const int64_t n = std::llround(double(target_ns) / double(period));
  if (n < 1 || std::abs(n * period - target_ns) > target_ns / 50) {  // within 2%
    return 0;
  }
  return n;
}

// The loop this thread runs (each loop has its own thread) and the display refresh its next
// frame waits for.
struct Loop {
  uint32_t self = 0;
  int64_t next_refresh = 0;
};
thread_local Loop t_loop;

#if defined(_WIN32)

using Microsoft::WRL::ComPtr;

// The game's window: this process's largest visible top-level window.
HWND GameWindow() {
  struct Search {
    DWORD pid;
    HWND best;
    int64_t area;
  } search{GetCurrentProcessId(), nullptr, 0};
  EnumWindows(
      [](HWND hwnd, LPARAM param) -> BOOL {
        auto& s = *reinterpret_cast<Search*>(param);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        RECT r;
        if (pid != s.pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) ||
            !GetWindowRect(hwnd, &r)) {
          return TRUE;
        }
        const int64_t area = int64_t(r.right - r.left) * (r.bottom - r.top);
        if (area > s.area) {
          s.area = area;
          s.best = hwnd;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  return search.best;
}

ComPtr<IDXGIOutput> FindOutput(IDXGIFactory1* factory, HMONITOR monitor, DXGI_OUTPUT_DESC* desc) {
  ComPtr<IDXGIAdapter1> adapter;
  for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
    ComPtr<IDXGIOutput> output;
    for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o) {
      if (SUCCEEDED(output->GetDesc(desc)) && desc->Monitor == monitor) {
        return output;
      }
    }
  }
  return nullptr;
}

// Whether anything uses the display's refresh: display sync, frame_rate 0 or the pacing log.
bool WatchNeeded() {
  return REXCVAR_GET(display_frame_sync) || REXCVAR_GET(frame_rate) == 0 ||
         REXCVAR_GET(frame_pacing_log);
}

// Logs whether display_frame_sync can hold frames to the display, when that changes.
void LogSyncState(std::string& state) {
  if (!REXCVAR_GET(display_frame_sync)) {
    state.clear();
    return;
  }
  const int64_t target = TargetNs();
  const int64_t period = g_refresh_period_ns.load(std::memory_order_relaxed);
  // The state, and a message for it (logged when the state changes).
  std::string now, message;
  if (period <= 0 || !DisplayFresh()) {
    now = "unknown";
    message = "frames follow the clock: the display's refresh isn't known";
  } else if (!g_refresh_steady.load(std::memory_order_relaxed)) {
    now = "varies";
    message = fmt::format("frames follow the clock: the display's refresh varies ({:.1f} Hz "
                          "now; variable refresh follows the game's frames by itself)",
                          1e9 / period);
  } else if (const int64_t n = RefreshesPerFrame(target)) {
    now = fmt::format("every {} at {} fps", n, std::llround(1e9 / target));
    message = fmt::format("frames start every {} refresh{} of the {:.2f} Hz display", n,
                          n == 1 ? "" : "es", 1e9 / period);
  } else {
    now = fmt::format("no fit at {} fps", std::llround(1e9 / target));
    message = fmt::format("frames follow the clock: {:.2f} fps doesn't fit the display's "
                          "{:.2f} Hz",
                          1e9 / target, 1e9 / period);
  }
  if (now != state) {
    REXLOG_INFO("[frame clock] display sync: {}", message);
    state = std::move(now);
  }
}

// Counts the refreshes of the display showing the game window, following the window when it
// moves to another display.
void WatchDisplay() {
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    REXLOG_WARN("[frame clock] no DXGI factory; can't watch the display's refresh");
    return;
  }
  HMONITOR monitor = nullptr;
  ComPtr<IDXGIOutput> output;
  auto next_check = std::chrono::steady_clock::now();
  int64_t last = 0;
  double period = 0;
  double jitter = 0;  // average distance of a gap from the period
  int64_t count = 0;
  bool warned = false;
  std::string sync_state;
  for (;;) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= next_check) {
      next_check = now + std::chrono::seconds(1);
      if (!WatchNeeded()) {  // let the display go until a setting needs it
        output.Reset();
        monitor = nullptr;
        g_last_refresh_ns = 0;
        sync_state.clear();
        std::this_thread::sleep_for(std::chrono::seconds(1));
        continue;
      }
      LogSyncState(sync_state);
      const HWND window = GameWindow();
      const HMONITOR m = window ? MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY)
                                : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
      if (!factory->IsCurrent()) {  // displays were added, removed or changed
        factory.Reset();
        CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        monitor = nullptr;
      }
      if (factory && m != monitor) {
        monitor = m;
        DXGI_OUTPUT_DESC desc{};
        output = FindOutput(factory.Get(), monitor, &desc);
        last = 0;
        period = 0;
        jitter = 0;
        g_refresh_period_ns = 0;
        g_refresh_steady = false;
        g_nominal_period_ns = 0;
        if (g_screen_period_ns.exchange(0) != 0) {
          SetGuestRefreshHz(g_start_guest_refresh_hz.load());
          REXLOG_INFO("[frame clock] the display changed: following its refresh again");
        }
        if (output) {
          DEVMODEW mode{};
          mode.dmSize = sizeof(mode);
          if (EnumDisplaySettingsW(desc.DeviceName, ENUM_CURRENT_SETTINGS, &mode) &&
              mode.dmDisplayFrequency > 1) {
            period = 1e9 / mode.dmDisplayFrequency;  // a start; measured from here on
            g_nominal_period_ns = std::llround(period);
            jitter = period * 0.05;  // unsteady until measured
          }
          REXLOG_INFO("[frame clock] watching the refresh of {} ({} Hz)",
                      rex::string::to_utf8(std::u16string_view(reinterpret_cast<const char16_t*>(desc.DeviceName))), mode.dmDisplayFrequency);
        }
      }
    }
    if (!output || FAILED(output->WaitForVBlank())) {
      if (!warned) {
        REXLOG_WARN("[frame clock] can't wait for the display's refresh; frames follow the clock");
        warned = true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    const int64_t t = SteadyNs();
    if (last) {
      const int64_t gap = t - last;
      if (gap < 1000000) {
        // Returned without a refresh (the display is off or asleep): don't spin.
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }
      const int64_t refreshes = period > 0 ? std::max<int64_t>(1, std::llround(gap / period)) : 1;
      if (refreshes == 1 && gap < 100000000) {
        if (period > 0) {
          jitter += (std::abs(gap - period) - jitter) * 0.02;
          period += (gap - period) * 0.02;
        } else {
          period = double(gap);
          jitter = period * 0.05;  // unsteady until measured
        }
      }
      count += refreshes;
    }
    last = t;
    g_refresh_period_ns.store(std::llround(period), std::memory_order_relaxed);
    // Steady: gaps within 2% of the period on average, and the period within 2% of the mode's
    // (Windows rounds 59.94 Hz down to 59). A variable refresh display, refreshing when the
    // game presents, fails one or the other.
    const int64_t nominal = g_nominal_period_ns.load(std::memory_order_relaxed);
    g_refresh_steady.store(period > 0 && jitter < period * 0.02 &&
                               (nominal <= 0 || std::abs(period - nominal) < nominal * 0.02),
                           std::memory_order_relaxed);
    g_refreshes.store(count, std::memory_order_relaxed);
    g_last_refresh_ns.store(t, std::memory_order_relaxed);
  }
}

double PrimaryRefreshHz() {
  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? mode.dmDisplayFrequency
                                                                      : 60.0;
}

#else

void WatchDisplay() {}
double PrimaryRefreshHz() { return 60.0; }

#endif

}  // namespace

void ConfigureFrameClock() {
  const int32_t rate = REXCVAR_GET(frame_rate);
  // Above 60 fps the render loop waits for the guest vblank too, which comes at the guest
  // video mode's refresh rate.
  const double needed = rate == 0 ? PrimaryRefreshHz() : std::clamp(rate, 20, 240);
  if (needed > 60) {
    const double current = std::atof(rex::cvar::GetFlagByName("video_mode_refresh_rate").c_str());
    if (current < needed) {
      rex::cvar::SetFlagByName("video_mode_refresh_rate",
                               fmt::format("{}", std::min(std::ceil(needed), 240.0)));
    }
  }
  g_start_guest_refresh_hz =
      std::atof(rex::cvar::GetFlagByName("video_mode_refresh_rate").c_str());
  if (REXCVAR_GET(display_frame_sync)) {
    rex::cvar::SetFlagByName("d3d12_allow_variable_refresh_rate_and_tearing", "false");
  }
  if (rate != 60 || REXCVAR_GET(display_frame_sync) || !REXCVAR_GET(precise_frame_clock)) {
    REXLOG_INFO("[frame clock] frame rate {}, {} clock, display sync {}; guest refresh {} Hz, "
                "tearing {}",
                rate == 0 ? std::string("display") : fmt::format("{}", std::clamp(rate, 20, 240)),
                REXCVAR_GET(precise_frame_clock) ? "precise" : "millisecond",
                REXCVAR_GET(display_frame_sync) ? "on" : "off",
                rex::cvar::GetFlagByName("video_mode_refresh_rate"),
                rex::cvar::GetFlagByName("d3d12_allow_variable_refresh_rate_and_tearing") == "true"
                    ? "allowed"
                    : "off");
  }
}

void StartFrameClock() {
#if defined(_WIN32)
  // Never throttle the game for power: Windows may otherwise run its threads at a lower clock
  // or on efficiency cores (EcoQoS), and stop honouring the 1 ms timer resolution it asked for
  // (SDL does), when it decides the game isn't in front. Either makes frames uneven.
  PROCESS_POWER_THROTTLING_STATE throttling{};
  throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
  throttling.ControlMask =
      PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
  throttling.StateMask = 0;
  if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling,
                             sizeof(throttling))) {
    REXLOG_WARN("[frame clock] couldn't turn off power throttling ({})", GetLastError());
  }
#endif
  std::thread(WatchDisplay).detach();  // runs as long as the process; it holds no state to free
}

double DisplayRefreshHz() {
  const int64_t period = g_refresh_period_ns.load(std::memory_order_relaxed);
  return period > 0 && DisplayFresh() ? 1e9 / period : 0.0;
}

double FramePeriodMs() { return TargetNs() / 1e6; }

void WatchPresents(uint64_t frames) {
  // Only the game's render thread calls this, so the statics have one writer. The presenter
  // outlives the game's threads.
  static rex::ui::Presenter* presenter = nullptr;
  static int64_t window_start = 0;
  static uint64_t window_frames = 0;
  static uint64_t window_presents = 0;
  static int held_windows = 0;  // windows in a row with frames held back
  static double held_rate_sum = 0;
  if (REXCVAR_GET(frame_rate) > 0 || nbajam::OnlineLogicLocked()) {
    window_start = 0;
    return;
  }
  if (!presenter) {
    auto* runtime = rex::Runtime::instance();
    auto* graphics = runtime ? runtime->graphics_system() : nullptr;
    presenter = graphics ? graphics->presenter() : nullptr;
    if (!presenter) {
      return;
    }
  }
  const int64_t now = SteadyNs();
  const uint64_t presents = presenter->present_count();
  if (!window_start) {
    window_start = now;
    window_frames = frames;
    window_presents = presents;
    return;
  }
  const double seconds = (now - window_start) / 1e9;
  if (seconds < 1.0) {
    return;
  }
  const double fps = double(frames - window_frames) / seconds;
  const double presents_per_s = double(presents - window_presents) / seconds;
  window_start = now;
  window_frames = frames;
  window_presents = presents;
  // Held: the game keeps its pace, yet over 1.5% of its frames never reach the screen, while
  // presents go on at a rate a display shows (not a minimized window's trickle). A driver's
  // frame cap does this: the presenter waits in Present and shows the newest frame after.
  const double target_hz = 1e9 / TargetNs();
  const int64_t nominal = g_nominal_period_ns.load(std::memory_order_relaxed);
  const double floor_hz = nominal > 0 ? 0.75e9 / nominal : 45.0;
  const bool held = std::abs(fps - target_hz) < target_hz * 0.03 &&
                    presents_per_s < fps * 0.985 && presents_per_s >= floor_hz;
  if (!held ||
      (held_windows && std::abs(presents_per_s - held_rate_sum / held_windows) >
                           presents_per_s * 0.02)) {
    held_windows = 0;
    held_rate_sum = 0;
    if (!held) {
      return;
    }
  }
  held_rate_sum += presents_per_s;
  if (++held_windows < 3) {
    return;
  }
  const double cap = held_rate_sum / held_windows;
  held_windows = 0;
  held_rate_sum = 0;
  // Aim 1% under the cap, so it never has a frame to hold back: the game runs a little over
  // its aim (137.8 fps aiming at 137.4, under a 138 cap at 144 Hz).
  const int64_t period = std::llround(1e9 / (cap * 0.99));
  if (period > g_screen_period_ns.load(std::memory_order_relaxed)) {
    g_screen_period_ns.store(period, std::memory_order_relaxed);
    // A guest vblank at the display's refresh would make about every 20th frame wait for a
    // second vblank (a frame twice as long, 7 times a second at 144 Hz).
    SetGuestRefreshHz(1e9 / period);
    REXLOG_INFO("[frame clock] frames reach the screen at most {:.1f} times a second (a frame "
                "cap outside the game, such as the driver's): aiming at {:.1f} fps so none is "
                "skipped",
                cap, 1e9 / period);
  }
}

int64_t DisplayRefreshCount() {
  return DisplayFresh() ? g_refreshes.load(std::memory_order_relaxed) : -1;
}

}  // namespace nbajam

extern "C" REX_FUNC(sub_823CCCF0) {
  if (!REXCVAR_GET(precise_frame_clock)) {
    __imp__sub_823CCCF0(ctx, base);
    return;
  }
  ctx.r3.u64 = static_cast<uint64_t>(nbajam::PreciseClockNs());
}

extern "C" REX_FUNC(sub_823CC728) {
  const uint32_t self = ctx.r3.u32;
  const int64_t target = nbajam::TargetNs();
  if (nbajam::Load64(base, self + 72) != target) {
    nbajam::Store64(base, self + 72, target);
  }
  __imp__sub_823CC728(ctx, base);
  if (!REXCVAR_GET(display_frame_sync)) {
    return;
  }
  auto& loop = nbajam::t_loop;
  if (loop.self != self) {
    loop = {self, 0};
  }
  if (!nbajam::RefreshesPerFrame(target)) {
    loop.next_refresh = 0;
    return;  // the clock's answer stands
  }
  const bool held = static_cast<int32_t>(nbajam::Load32(base, self + 48)) > 0;
  ctx.r3.u64 =
      !held && nbajam::g_refreshes.load(std::memory_order_relaxed) >= loop.next_refresh ? 1 : 0;
}

extern "C" REX_FUNC(sub_823CC7C0) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_823CC7C0(ctx, base);
  auto& loop = nbajam::t_loop;
  if (!REXCVAR_GET(display_frame_sync) || loop.self != self) {
    return;
  }
  if (const int64_t n = nbajam::RefreshesPerFrame(nbajam::Load64(base, self + 72))) {
    // The next frame starts n refreshes on, at a multiple of n so both loops keep one phase.
    loop.next_refresh = (nbajam::g_refreshes.load(std::memory_order_relaxed) / n + 1) * n;
    nbajam::Store64(base, self + 112, 0);  // nothing carried: the display sets the time
  }
}
