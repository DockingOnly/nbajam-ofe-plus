// Discord Rich Presence: what the player is doing shows on their Discord profile ("Playing
// NBA Jam OFE+", then "JAM NOW: in a match", a running mod with its author, and the time).
//
// It talks to the Discord app on this PC through its local pipe (\\.\pipe\discord-ipc-N): a
// handshake with the application's id, then SET_ACTIVITY messages. No SDK or DLL. Without
// Discord running it does nothing and looks again every 15 seconds, so starting Discord later
// works; quitting the game clears the presence. `discord_presence = false` turns it off.
//
// What it shows comes from the front end's screens (nbajam_screens.h): a match is the screen
// staying empty after a loading screen, a mode is the screens that led there (Road Trip's hub,
// JAM NOW's side select). The art (`logo`, `online`, `roadtrip`, `mod`) is uploaded to the
// application in Discord's Developer Portal; tools/make_discord_art.py draws it.

#pragma once

#include <string>

namespace nbajam {

// From OnPostSetup: starts the presence thread.
void StartDiscordPresence();

// From the screen hook: every screen change, "Menus/MainMenu" or empty (between screens and
// in play).
void NoteScreenForPresence(const std::string& screen);

}  // namespace nbajam
