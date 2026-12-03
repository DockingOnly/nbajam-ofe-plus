// Frame rate: frames the game hands to D3D, for the F3 overlay and a frame pacing log.
//
// The game's D3D swap (sub_8250C590, the only caller of VdSwap) runs once per frame on the
// game's render thread. Hooking it counts the frames the game finishes, whatever the host
// then does with them, and times the gap between them.

#pragma once

#include <rex/ui/overlay/debug_overlay.h>

namespace nbajam {

// Frames the game handed to D3D, averaged over the last half second; shown by the F3
// debug overlay (rex::ReXApp::SetGuestFrameStats).
rex::ui::FrameStats GuestFrameStats();

}  // namespace nbajam
