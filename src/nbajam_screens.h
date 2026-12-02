// The front end's current screen, from the game's own notification.
//
// The Bounce front end's script calls the native NotifyScreenChange(id, path)
// (sub_8299EA00) with id -1 when a screen goes and then with the new screen's
// number and path, "../bounce/screens/Menus/MainMenu". Hooking it gives a log
// line per screen ("screen: Menus/MainMenu") and lets the input script wait for
// a screen instead of a fixed time. The match itself doesn't use it (its
// loading screen and the pause menu do): between screens and in play the
// current screen is empty.

#pragma once

#include <chrono>
#include <string>
#include <string_view>

namespace nbajam {

// "Menus/MainMenu", or empty between screens.
std::string CurrentScreen();

// Waits until the current screen's path ends with `name` (case-insensitive,
// "mainmenu" or "menus/mainmenu"), at most `timeout`. Returns whether it did;
// `last` gets the screen showing when it returned.
bool WaitForScreen(std::string_view name, std::chrono::milliseconds timeout, std::string* last);

}  // namespace nbajam
