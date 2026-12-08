// Online matches in lockstep (POST_LAUNCH_ROADMAP.md section 7, phase 3).
//
// The match is EA DirtySDK's NetGameDist: every PC sends its controller input each frame and
// the game steps only once it holds every PC's input for that frame, so the PCs stay in step
// only as long as each one simulates the same frame the same way. Three things guard that:
//   - The logic runs at 60 fps on every PC while online (OnlineLogicLocked), since above 60 the
//     logic loop steps 1/N of a second (see nbajam_frame_clock.h).
//   - Matchmaking only pairs copies with the same build and mod set (the compat id, sent to the
//     server by the tunnel; nbajam_net.cpp).
//   - Desync hashes: each PC hashes the game state every kHashInterval lockstep frames and the
//     server compares them (here and in server/tunnel.py).

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>

namespace rex::ui {
class ImGuiDrawer;
}

namespace nbajam {

// Lockstep frames between desync hashes (one a second at 60 fps).
constexpr uint32_t kHashInterval = 60;

// While true the frame clock holds both game loops at 60 fps: from joining an online game
// session (the Online Arena lobby or a match) until the last one ends, and for two seconds
// after the last lockstep frame.
bool OnlineLogicLocked();

// --- from nbajam_net.cpp ---------------------------------------------------------------------

// From OnPostSetup: with --online, starts working out the compat id (a hash of the build and
// the running mod) for matchmaking.
void StartOnline();

// From OnConfigurePaths, before a mod moves the saves: the folder that keeps this install's
// online identity (online_identity.toml), the same whichever mod runs.
void SetOnlineDataFolder(const std::filesystem::path& folder);

// An Xbox session (XSession) has members: the Online Arena lobby's game or a match.
bool OnlineSessionActive();

// Sends a desync hash for a lockstep frame of the current match to the server; nothing without
// the tunnel. `match` is this copy's own count of lockstep matches, for its log and the reply.
void SendLockstepHash(uint32_t match, uint32_t frame, uint64_t hash);

// --- from nbajam_lockstep.cpp ----------------------------------------------------------------

// The server says the hashes of the current match disagreed at this frame (another PC has a
// different game state): logged once a match, and shown in the game window through the
// shower (seconds into the match).
void NoteDesync(uint32_t match, uint32_t frame);

// For NbajamApp: how to show the desync notice (it posts ShowDesyncNotice to the UI thread),
// and closing one still open at shutdown.
void SetDesyncShower(std::function<void(uint32_t seconds)> shower);
void ShowDesyncNotice(rex::ui::ImGuiDrawer* drawer, uint32_t seconds);
void CloseDesyncNotice();

}  // namespace nbajam
