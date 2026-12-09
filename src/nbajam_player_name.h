// Your name (player_name in nbajam.toml, set by the launcher's name button): player 1's name in
// the game. The game asks for it through XamUserGetName and XamUserGetSigninInfo, which
// nbajam_player_name.cpp answers for player 1 offline.

#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace nbajam {

// A name as the game keeps it: ASCII letters, digits and single spaces, starting with a letter,
// at most `limit` characters. Other characters are dropped. Empty when nothing is left. The
// launcher cleans names the same way (PlayerName.Clean in launcher/Support.cs).
std::string CleanName(std::string_view raw, size_t limit);

// player_name, cleaned to at most `limit` characters, or else the profile's name ("User").
std::string PlayerName(size_t limit);

}  // namespace nbajam
