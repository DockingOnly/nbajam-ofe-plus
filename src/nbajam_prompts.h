// Front-end movies edited at startup.
//
// Controller-aware button prompts: the front end shows PlayStation buttons and controllers
// when a PlayStation pad is connected as the game starts (button_prompts = "auto"), or always
// ("playstation"), or never ("xbox"). The game's front end was shared with its PS3 version and
// the Xbox 360 data still carries the PS3 art; each movie picks one by platform. The movies
// that draw buttons are copied with that choice turned to the PS3 art (see
// tools/button_prompts.py for the details). Texts that name the platform (Xbox LIVE, saves)
// are unchanged.
//
// Always: the JAMnet panel's status text field is made to fill the panel, for the patch notes
// (nbajam_patch_notes.cpp).
//
// The edited copies go into a folder in the cache, which is then laid over the game's files.

#pragma once

#include <filesystem>

namespace rex {
class Runtime;
}

namespace nbajam {

// From OnPostSetup: writes the edited movies and returns their folder (laid out like the game,
// for OverlayGameDrive), or an empty path if there are none. Movies come from the running mod
// when it has its own copy.
std::filesystem::path BuildFrontEndMovies(rex::Runtime* runtime);

}  // namespace nbajam
