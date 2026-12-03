// Controller-aware button prompts: the front end shows PlayStation buttons and controllers
// when a PlayStation pad is connected as the game starts (button_prompts = "auto"), or always
// ("playstation"), or never ("xbox").
//
// The game's front end was shared with its PS3 version and the Xbox 360 data still carries
// the PS3 art; each movie picks one by platform. At startup the movies that draw buttons are
// copied, with that choice turned to the PS3 art, into a folder in the cache, which is then
// laid over the game's own files (see tools/button_prompts.py for the details). Texts that
// name the platform (Xbox LIVE, saves) are unchanged.

#pragma once

#include <filesystem>

namespace rex {
class Runtime;
}

namespace nbajam {

// From OnPostSetup: writes the patched movies when PlayStation prompts are wanted and returns
// their folder (laid out like the game, for OverlayGameDrive), or an empty path otherwise.
// Movies come from the running mod when it has its own copy.
std::filesystem::path BuildButtonPrompts(rex::Runtime* runtime);

}  // namespace nbajam
