// Kernel exports the game imports but the ReXGlue runtime does not provide.
// Pattern from 3on3NHL-recomp's kernel_stubs.cpp.

#include <rex/hook.h>
#include <rex/types.h>

#include "nbajam_achievements.h"

namespace nbajam {

// Xbox Live Vision camera (XCAM; the SDK leaves xboxkrnl_usbcam.cpp out of its build).
// Report no camera attached; the game only probes for it.
rex::u32 XUsbcamGetState_entry() {
  return 0;  // 0 = not connected
}

// The main menu's Achievements icon and the pause menu's Achievements item ask the system to
// show its achievements UI, which the SDK only stubs. Open the runtime's achievements list
// (F7) instead.
rex::u32 XamShowAchievementsUI_entry(rex::u32 user_index, rex::u32 flags) {
  (void)user_index;
  (void)flags;
  OpenAchievements();
  return 0;  // X_ERROR_SUCCESS
}

}  // namespace nbajam

REX_EXPORT(__imp__XUsbcamGetState, nbajam::XUsbcamGetState_entry)
REX_EXPORT_STUB_RETURN(__imp__XUsbcamSetConfig, 0)
REX_EXPORT(__imp__XamShowAchievementsUI, nbajam::XamShowAchievementsUI_entry)
