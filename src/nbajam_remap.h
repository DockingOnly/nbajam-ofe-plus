// Controller button remapping per player: remap_pad1 ... remap_pad4 in nbajam.toml, e.g.
// remap_pad1 = "a=b, b=a" (the pad's A acts as B and its B as A). Names: a b x y lb rb lt rt
// back start ls rs up down left right, and none (a button that does nothing). Buttons not named
// keep their place. It applies to the game's reads of the controller (XInputGetState and
// XInputGetKeystroke, hooked in nbajam_achievements.cpp), so it works on top of Steam Input,
// which hands the game an ordinary XInput pad. The keyboard plays as pad 1 and has its own
// keybind_* settings; pad 1's remap applies to it too.

#pragma once

#include <cstdint>

namespace nbajam {

// Remaps a guest XINPUT_GAMEPAD (big-endian buttons, then the two triggers) for a user index.
void RemapGamepad(uint32_t user, uint8_t* gamepad);

// A keystroke's virtual key (VK_PAD_*) for a user index after remapping; 0 to drop it.
uint16_t RemapKeystroke(uint32_t user, uint16_t virtual_key);

}  // namespace nbajam
