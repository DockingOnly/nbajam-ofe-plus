// Frame clock: when the game starts a frame, and how often.
//
// The game paces itself; the guest vblank does not set its frame rate. Two loops run on their
// own threads, each an object with a frame target in nanoseconds at +72 (16,666,668: 60 fps):
// the logic loop steps the game by exactly that target each frame (a fixed step), and the
// render loop draws and swaps. Each spins (Sleep(0)) on sub_823CC728 until the time since its
// last frame reaches the target. The time comes from sub_823CCCF0: the kernel's millisecond
// tick count times 1,000,000, so frames came 16 or 17 ms apart, never 16.7.
//
// This replaces that clock and target:
//   precise_frame_clock (on by default) gives the loops the same clock in nanoseconds.
//   frame_rate sets the target for both loops. The logic still steps 1/rate a frame, so the
//     game runs at its normal speed at any rate. Above 60 the render loop also waits for the
//     guest vblank, so the guest video mode's refresh rate is raised to keep up.
//     0 follows the display's refresh, or the rate frames reach the screen when something
//     outside the game holds presents lower (a driver's frame cap: G-SYNC setups often cap a
//     few fps under the refresh). The presenter shows the newest game frame, so frames over
//     such a cap would never reach the screen. The guest vblank moves with the new rate.
//   display_frame_sync starts frames on the host display's refresh (IDXGIOutput::WaitForVBlank
//     on the monitor showing the window) when the frame rate divides its refresh rate, and
//     presents without tearing.

#pragma once

#include <cstdint>

namespace nbajam {

// Before the runtime is set up: applies the SDK settings the chosen frame rate and sync need.
void ConfigureFrameClock();

// Once the runtime is set up: starts watching the refresh of the display showing the game
// (for display_frame_sync, frame_rate 0 and the pacing log).
void StartFrameClock();

// The time between frames the game aims for, in milliseconds.
double FramePeriodMs();

// From the game's swap, once per frame on its render thread, with the frames swapped so far:
// with frame_rate 0, watches whether its frames all reach the screen (see frame_rate above).
void WatchPresents(uint64_t frames);

// Host display refreshes counted so far, or -1 while the display isn't being watched.
int64_t DisplayRefreshCount();
// The watched display's measured refresh rate, or 0.
double DisplayRefreshHz();

}  // namespace nbajam
