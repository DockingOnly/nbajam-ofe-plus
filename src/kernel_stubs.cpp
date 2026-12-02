// Kernel exports the game imports but the ReXGlue runtime does not provide.
// Pattern from 3on3NHL-recomp's kernel_stubs.cpp.

#include <rex/hook.h>
#include <rex/types.h>

namespace nbajam {

// Xbox Live Vision camera (XCAM; the SDK leaves xboxkrnl_usbcam.cpp out of its build).
// Report no camera attached; the game only probes for it.
rex::u32 XUsbcamGetState_entry() {
  return 0;  // 0 = not connected
}

}  // namespace nbajam

REX_EXPORT(__imp__XUsbcamGetState, nbajam::XUsbcamGetState_entry)
REX_EXPORT_STUB_RETURN(__imp__XUsbcamSetConfig, 0)
