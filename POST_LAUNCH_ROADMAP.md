# Post-launch features roadmap

What comes after 0.9.x, ranked by what it gives players against what it costs to build. The
port itself is done ([ROADMAP.md](ROADMAP.md), M0–M9). This file plans the features no other
version of the game has, and the work that removes reasons players give up.

Done from the same list on 2026-12-03, recorded in ROADMAP.md:

- **A lighter first setup.** The launcher installs only the four Build Tools components the build
  uses, with no installer cache: 2.9 GB to download and 8.3 GB on disk, down from 4.0 GB and
  11.2 GB, and up to 4 GB of cache no longer kept. Checked with a real install.
- **Online play, first steps.** The game talks to EA's **Blaze** servers (BlazeSDK 3.09, service
  `nbajam-2012-xbl2`). NHL's server speaks EA's older lobby protocol, so it can't be reused here;
  its XNet layer and tunnel can. The README now explains how to play 2v2 over the internet today
  with Parsec. (Steam Remote Play Together doesn't work for non-Steam games.)

Polish done since, also recorded in ROADMAP.md:

- **Discord status** (1.0.6, 2026-12-08). The player's Discord profile shows what they're
  playing (JAM NOW, Road Trip, paused, halftime), a running mod with its author, and for how
  long, with the project's own logo, badges and invite banner ([docs/discord/](docs/discord/README.md)).

Polish ideas still open (2026-12-08), small enough to fit between the big items:

- **The 240 fps leftover:** halftime presses that get missed (ROADMAP.md, M6 open items). The
  throw-in that sometimes waited 5 to 10 s is fixed (2026-12-08).
- **A PC tab in the game's Settings** for the PC-only options that today live in `nbajam.toml` or
  the launcher, such as Discord status, button prompts and the intro.
- **Mute or pause when the window loses focus**, as most PC games do.
- **Code-signing the launcher**, so SmartScreen stops warning on first run.

## Value against time

```mermaid
quadrantChart
    title Value against time
    x-axis Short --> Long
    y-axis Lower value --> Higher value
    quadrant-1 Big bets
    quadrant-2 Do first
    quadrant-3 Fill-ins
    quadrant-4 Rethink
    Linux first look: [0.10, 0.70]
    HD texture hook: [0.25, 0.76]
    Ultrawide look: [0.12, 0.45]
    Smaller Clang: [0.16, 0.36]
    Online-only modes: [0.52, 0.90]
    Linux and Deck build: [0.62, 0.68]
    Online play: [0.90, 0.96]
    Commentary names: [0.30, 0.84]
    Two-man teams: [0.22, 0.55]
    Team, arena, player limits: [0.82, 0.88]
```

| # | Feature | Value | Time | Quadrant |
|---|---|---|---|---|
| 1 | [Linux and Steam Deck: first look](#1-linux-and-steam-deck) | High: the Deck is where people will ask first | 2–3 days | Do first |
| 2 | [HD texture replacement hook](#2-hd-texture-packs) | High: lets the community make HD packs | 1–2 weeks | Do first |
| 3 | [Online-only modes, playable offline](#3-online-only-modes-playable-offline) | Highest of the short list: no PC version has them | 3–4 weeks | Big bet: the headline of the next big release |
| 4 | [Ultrawide: first look](#4-ultrawide-219) | Medium: asked for, but a minority | 2–3 days | Fill-in |
| 5 | [120 fps](#5-120-fps) | Medium: a strong release-note line | **Done in 1.0** | — |
| 6 | [Smaller Clang](#6-a-smaller-clang) | Medium: the biggest part of the setup left | Days | Fill-in |
| 1b | [Linux and Steam Deck: the build](#1-linux-and-steam-deck) | High | 2–4 weeks, if the first look is good | Big bet |
| 7 | [Online play (M8)](#7-online-play-m8) | Highest overall | 5–7 weeks, in progress | Big bet |
| 8a | [Commentary says modded names](#8a-commentary-says-modded-names) | High: the complaint repeated most across the three mods | **Done 2026-12-09** | — |
| 8b | [Two-man teams without blank players](#8b-two-man-teams-without-blank-players) | Medium: removes a workaround players can see | 1–2 weeks | Fill-in |
| 8c | [More teams, arenas and players](#8c-more-teams-arenas-and-players) | Highest for mod makers: nothing else lifts it | 2–3 weeks (teams, players and jerseys done) | Big bet |

### Suggested order

Linux and the Steam Deck (1 and 1b) moved to the very end on 2026-12-13, after the releases and
only if at all: there is no Linux PC or Deck to test on. The live order is in
[CONTINUED_CONTENT_AND_POLISH.md](CONTINUED_CONTENT_AND_POLISH.md).

1. ~~**Linux first look**~~: moved to the end (above).
2. **HD texture hook**, since it's short, visible, and gets mod makers working while we do the rest.
3. **Online-only modes** as the headline of the next big release.
4. **Ultrawide look** and **smaller Clang** fit into gaps between the big items.
5. **Online play** after that. It touches separate code (network layer, our own server), so it can
   run alongside the others in its own session.
6. ~~**The Linux build**~~: moved to the end (above).
7. ~~**120 fps**~~: done, the headline of 1.0.
8. **The mods' limits** (8a–8c): the clip catalog and the team and player repros first (a few days
   each, they size the rest; the team and player repros are done), then commentary names (done
   2026-12-09), then two-man teams, then jerseys for new teams, arenas and player looks. Order and reasons under [8](#8-past-the-ps3-mods-limits).

## 1. Linux and Steam Deck

The launcher compiles the game on the player's PC, and that can't run under Proton, so the Deck
needs a native Linux build.

**Better than expected:** the ReXGlue SDK already builds on Linux. Its CI builds `linux-amd64` and
`linux-aarch64`, with Vulkan on by default there, and this repository's `CMakePresets.json`
already has a `linux-base` preset with Clang 20.

**What the first look checks (2–3 days):**
- The SDK and this game configure and compile on Linux, starting with WSL2 or a container on this PC.
- The SDK patches the build applies (NHL's, then this project's 0016–0024). Several are D3D12 only: resolution scaling (0004, 0008–0010), the present
  queue (0007), the MSAA choice (0015). The look lists which need a Vulkan version.
- Our own `src/`: about 10 `_WIN32` spots.
- The launcher is WPF, which is Windows only. On Linux a script (`--prepare` does the work today)
  or a small cross-platform front end would replace it.

**Tools:** the SDK's own Linux CI workflows as the recipe. On the Deck, its desktop mode has a
package manager for Clang and CMake. Gamescope for scaling.

## 2. HD texture packs

**The hook: done (2026-12-08).** A `.png` or `.dds` in a mod's `textures/` folder replaces a
texture by name when the game loads it, with no archive rebuild (`src/nbajam_textures.cpp`, see
[docs/MODS.md](docs/MODS.md)); `tools/xenos_tex.py export ARCHIVE` writes an archive's textures
under those names. **Left for a pack: mipmaps** (days). A replacement has one level, so an
upscaled texture drawn small (players across the court) can shimmer; the DDS files already carry
mips, and the hook needs to lay them out as the GPU reads linear mips.

**A caution about shipping a pack ourselves:** upscaled textures are still EA's art. The project
ships none of the game's files (`make_release.ps1` refuses them), and a pack would break that.
Ship a **script that upscales the player's own textures** on their PC instead, the same way the
launcher builds the game from their own copy. Community packs are each author's call, like the
PS3 mods.

**Tools:** the RenderDoc MCP connected here (`export_texture`, `list_resources`) shows which
textures a scene uses and at what size, to choose what's worth upscaling first. Open-source
upscalers such as Real-ESRGAN or chaiNNer do the upscaling (check each licence before bundling one).

## 3. Online-only modes, playable offline

Remix 2v2, 21, Domination, Elimination and Smash went dark with EA's servers.

**Where it stands:** their rules are plain XML in `data/common/gamemode`.
`make_test_mod.py --mode fgm_rx_2v2` lays a mode over JAM NOW. Remix 2v2 and Backboard Smash
play that way. Domination and the boss game stop at a null read in `sub_8264C7E0`, the
scene-graph code that links a model's nodes to its influences. 21 stops at team select, which
can't lay out one-player teams. Those crashes may come from the shortcut and not from the port.

**The work (3–4 weeks):** a real menu choice for each mode, probably a mode row on JAM NOW's
setup screen. Each mode's rules, CPU opponents and 2–4 local players. Fixing what JAM NOW's
shortcut skips, which the crashes point to.

**Tools:** the Ghidra MCP to find how the online screens start these modes, which is the path to
copy. The WinDbg MCP for the two crashes (SDK patch 0019 already logs the guest `lr`). The
reverse-engineering skill already installed.

## 4. Ultrawide (21:9)

**The first look (2–3 days):** run at 21:9 and see what stretches. The 3D view usually needs only a
projection change. The HUD and menus depend on how Bounce anchors them. If they anchor to the
screen edges, it's cheap; if they're laid out for 16:9, each screen needs a hook.

**Tools:** the RenderDoc MCP. One capture shows every HUD draw's position and the projection the
arena uses.

## 5. 120 fps

**Done in 1.0.** The arena behind the post-match screens went black above 60 fps because the
game's highlight clip buffer is a fixed 2.5 MB and a 3 s clip at 120 fps didn't fit, so the
highlight reel came out empty and never faded the arena back in. The buffer now grows with the
frame rate (`src/nbajam_highlights.cpp`); 120, 144 and 240 fps play every screen. The details are in
ROADMAP.md, M6.

## 6. A smaller Clang

Clang is now the biggest part of the setup: 4.4 GB installed, 1.7 GB to download, because
Microsoft's component carries every LLVM tool for x64 and Arm64. The build only needs `clang`,
`clang++`, `lld-link` and the runtime headers.

**Worth measuring (days):** LLVM's own Windows release of the same major version, or only the
files the build uses. The trade-offs: the download would no longer be Microsoft's signed
installer (the launcher checks that signature today), and the launcher would have to pin and
verify a version. `tools/buildtools_size.py` gives the numbers to compare against.

## 7. Online play (M8)

**Where it stands (2026-12-03):** the game uses Blaze through EA's redirector
`gosredirector.ea.com` (service `nbajam-2012-xbl2`, client `XBL2/JAM11`). On the Xbox it reached
the redirector through Xbox LIVE's LSP. It uses Blaze's game manager (create, find, join,
matchmaking, start, end), rooms, playgroups, leaderboards and game reporting. Details are in
ROADMAP.md's M8.

**The goal: public online play.** In the end anyone with the game should be able to choose Online
Arena and find a match on a public server we run, with no Tailscale or port forwarding. Self-hosting
stays possible (one server program, as in NHL), but it's the fallback, not the main way. Every step
below is built so it can face the internet: the server has rate limits and per-address tokens (as
NHL's tunnel has), no secret ships in the client, and nothing assumes a friends-only network.

**What changed the plan (2026-12-05):**
- **The match itself is NHL's.** NBA Jam's match code is the same EA DirtySDK as NHL's: `ConnApi`,
  `NetGameDist` (inputs shared in lockstep) and `PeerConnectionManager`, plus a "rebroadcaster"
  peer that suggests the game can already run a match through a server. NHL's UDP tunnel
  (`server/tunnel.py`), lockstep relay (`nhl3on3_lockstep_relay.cpp`) and Xbox LIVE emulation
  (`nhl3on3_net.cpp`) already make that work, so the new work is mostly the Blaze lobby.
- **High frame rates and lockstep conflict.** Above 60 fps the logic loop steps 1/N of a second
  (M6), and lockstep needs both PCs to take identical steps. An online match locks the logic to
  60 on both PCs, at least at first.

**How it fits together:**
- **The game:** NHL's net layer ported as `src/nbajam_net.cpp`: a signed-in profile, a working
  XNet, and EA's server lookups sent to our server.
- **One server program** (Python, like NHL's): EA's redirector, the Blaze lobby (login, game
  manager, game reports, stats in SQLite) and NHL's UDP tunnel, which gives each PC a virtual
  address so nobody opens ports.
- **Hosting:** a public instance we run (the default `online_server`), plus self-hosting on a PC,
  a VPS or Docker.

**The plan (5–7 weeks):**

| # | Phase | Done when | Time |
|---|---|---|---|
| 0 | **Recon.** Port NHL's sign-in, XNet and DNS/LSP redirection; point them at a server that only logs. In Ghidra, read Blaze's component and command IDs, the fields for creating a game and matchmaking, and which match topology the game asks for (peer mesh or rebroadcaster). | We know whether the first connection is TLS or plain, and the order of the login calls | 3–4 days |
| 1 | **Redirector and Blaze login** (PocketRelay as the wire-format reference) | Online Arena's lobby opens on one PC | 1–2 weeks |
| 2 | **Game manager:** a private game by name first, then quick match | Two copies reach pre-game together | 2 weeks |
| 3 | **The match over the tunnel:** logic locked to 60, desync hashes, matching only the same build and mod set | A 2v2 Online Arena match plays to the end, first on one PC, then across the internet | 1–2 weeks |
| 4 | **End of match:** game reports, stats and leaderboards kept by the server, the two Arena achievements | A match ends cleanly back in the lobby | 1 week |
| 5 | **Public release:** the public server deployed and hardened, README section, launcher settings (server and gamertag), self-host scripts, a self-test like NHL's | A stranger plays a match on the public server from the README alone | 1 week |

**Phase 0 results (2026-12-05):** NHL's XNet layer is ported (`src/nbajam_net.cpp`, `--online`).
With it the game signs in, and on Online Arena it looks up two Xbox LIVE title servers (LSP),
`digaprod` and `gos-core` (`XTitleServerCreateEnumerator`, which the SDK doesn't have; ours
answers with `online_server`), then connects to `gos-core` port **42124 in plain TCP: no SSL**.
The first packet is Redirector `getServerInstance` (service `nbajam-2012-xbl2`, profile
`xbox360Secure_v3`, BlazeSDK 3.9.4.1, DirtySDK 8.8.5.0). Answered with an `IpAddress` (union
member 0), the game connects to that Blaze port and sends Util `preAuth` (component 9, command
7): the same opening as Mass Effect 3, so PocketRelay's sequence applies. Two more stubs had to
go on the way (`XNetLogonGetTitleID`, `XNetLogonGetMachineID`). The tools: `server/blaze/tdf.py`
(TDF decode and encode, round-trips the game's packets), `server/nbajam_server.py` (redirector
plus a Blaze logger), `server/probe.py`, `tests/input/to_online_arena.txt`, and the TDF member
tags of any class can be read from the recompiled visitor functions (e.g. `ServerInstanceInfo`
is ADDR, AMAP, MSGS, NMAP, SECU, XDNS in `sub_826E2B90`).

**Phase 1 results (2026-12-05):** Online Arena's lobby opens on one PC: the player card, the
Arena clock and medals, and the three Arena challenges all show. The game logs in with
Authentication `xboxLogin` (0xAA); the server takes the XUID and gamertag on trust, since there
are no Xbox LIVE tickets to check. Players and their Blaze user settings are kept in SQLite
(`server/storage.py`, `server/data/`). What the login needed, beyond PocketRelay's sequence:
- **`UserAdded` with exact types.** BlazeHub stays at AUTHENTICATE_TRANSITION until a
  UserSessions `UserAdded` notification decodes. A wrong wire type makes the game drop a message
  without a word: `CVAR` must be an int list (type 7), not an int.
- **No QoS sites in preAuth.** With a site listed, DirtySDK pings it through an LSP title server
  and the login fails after 30 s (`OSDK_A_R30`). With none, the step passes at once. Measuring
  latency properly is still to do (phase 2 or 3).
- **OSDK settings** (component 0x8C9): the Arena's `weeklyDay`/`weeklyHour` and medal thresholds
  (`O_*_THRES`, `O_*_RWD`) are integer settings, and missing ones crash on reaching the lobby.
  EA's real values are lost; the server's are placeholders.
- **`FirstTimeFlag` = "0"** (a Blaze user setting) skips EA's Welcome Back and Information
  Sharing screens.
- **Roster and custom data checks:** OSDK compares `ROSTER_VER` (OSDK_ROSTER) and
  `OSDK_CUSTOMDATAFILE_CRC_1` (OSDK_CUSTOM_DATA) with the game's own value as strings and offers a
  download on a mismatch. The game's value is `4294967295` (the disc's roster, which everyone plays
  with). The roster's key names themselves come from OSDK_CORE.
- **The lobby:** Playgroups `createPlaygroup` (component 6) needs a `JoinPlaygroupResponse` and a
  `NotifyJoinPlaygroup` (0x33); Stats `getLeaderboardTreeAsync` (0x11) answers with
  `LeaderboardTreeNode` notifications (0x33), the last one flagged; CensusData `getRegionCounts` is
  polled every ~20 s.
- **Two fixes in the game's net layer:** a failed HTTP connect to port 8008 left a stale
  `WSAENOTCONN` that came back from the Blaze socket's `recv` and dropped the connection;
  `ResolveStaleSocketError` now clears it.

The lobby then creates its own Arena game (GameManager `createGame`, 2 players, game mode 8),
which waits on the game manager: that's where phase 2 starts. Still unanswered and harmless so
far: the HTTP service on port 8008, Messaging `sendMessage` (playgroup control messages) and Stats
leaderboard reads (commands 0xA, 0xC, 0xE). Tools: `tools/blaze_tags.py <class>` prints a TDF
class's members and types from the recompiled visit functions; `--guest_log` logs OSDK's own
messages as `[osdk]`; the server's TDF codec handles lists of unions (`HNET`).

**Phase 2 results (2026-12-06):** two copies on one PC are matched into one game and reach
Choose Teams together; with Advance pressed on both, the match loads and plays on both in step
(same clock, score and positions, each copy's own player as P1). The game manager is
`server/game_manager.py`; NHL's UDP tunnel (`server/tunnel.py`, copied) now runs inside the server,
so each copy gets a virtual address (10.66.x.y) and no ports are opened. What it took:
- **The Arena uses matchmaking, not private games.** Advance in the lobby leaves the lobby's own
  game (removePlayer), then Start Search sends `startMatchmaking` (mode 3 = find or create, 20 s,
  game mode, room, category and matchup hash as exact rules). The server pairs two searches with
  the same exact rules and protocol version; the older one hosts. With nobody found in time it
  sends `NotifyMatchmakingFailed` (timed out) and the game searches again.
- **The setup sequence:** the host gets `NotifyGameSetup` (reason: MatchmakingSetupContext,
  SUCCESS_CREATED_GAME) and answers with `finalizeGameCreation` (its XSession info, `XSES`/`XNNC`);
  only then does the joiner get its `NotifyGameSetup` (SUCCESS_JOINED_NEW_GAME) and the host
  `NotifyPlayerJoining`. Both connect through the tunnel and report it with
  `updateMeshConnection`; the host moves the game to IN_GAME (`advanceGameState`) on Advance.
- **A join completes only after both ends report the link.** Completing it on the first report
  (`NotifyGamePlayerStateChange` ACTIVE_CONNECTED, `NotifyPlayerJoinCompleted`) reached the joiner
  before its own end of the link was up, so OSDK never made its message stream to the host: the
  host sat on "Synching AI Data" and the link timed out.
- **DirtySDK's send-address remap** (`sub_82827F88`, NHL's `sub_82753958` with a context first)
  sent peer traffic to 127.0.0.1 (the server); peers now keep their own address, as in NHL.
- **XSession arbitration:** at the match start the host registers for arbitration
  (`XSessionArbitrationRegister`, XGI 0xB001A) and waits for as many registrants as players,
  retrying 5 times a second apart before failing (state 22), which makes ConnApi drop every peer
  as the match loads. The runtime returns success without filling the results; `nbajam_net.cpp`
  now fills them from the session's members (one registrant per machine).
- **Ids and layouts** come from the game: GameManager command names from `sub_826A34F8`,
  notification ids from `sub_826A4118`, error codes from `sub_826A37F0`, enum values from the
  executable's name tables; they match PocketRelay's.
- **A full match plays to the end.** With both copies passing and shooting, a four-quarter match
  ran 9 minutes in step and ended on GAME COMPLETED (23-20) on both. The link held throughout, at
  about 32 datagrams a second each way. At the buzzer the host moves the game to POST_GAME, then
  each copy sends a game report (component 0xC command 1: `GRID` game id, `FNSH` 1, `ATRB` GTIME,
  and an `RPRT` map of per-player stats by player id: SCORE, points, dunks, shots, USERRESULT,
  network figures). The two reports agree. Then each copy leaves the game (removePlayer). The
  empty reply the server sends now is accepted. With nobody pressing buttons, a match stays 0-0
  and goes to overtime after overtime.

Still open: the game report (component 0xC, above) and Stats `getStatGroup` ('ReportStats') and
`getStatsByGroupAsync` (phase 4: records, Arena wins and leaderboards come from them), the
XSession object pointer is the same (`DEADF00D`) for every session, and one copy crashed once
on reaching the lobby (found and fixed in phase 3, below). Tests: `tests/input/online_arena_search.txt` (to a search)
and `online_arena_match.txt` (to the match), one per copy, each with its own
`--online_gamertag`; `--trace-tunnel` on the server logs the datagrams between players each
second.

**Phase 3 results (2026-12-06):** on one PC, a 2v2 Online Arena match plays to the end with
the desync hashes on: 31,200 lockstep frames (about 9 minutes, halftime included), a hash a second
on each copy, all equal, and both copies reached the final buzzer in the same second. A deliberately
changed word on one copy was caught by the server within that second. Across the internet is
still to do: it needs a second PC and a player elsewhere. The code is `src/nbajam_lockstep.cpp`
(hashes and the 60 fps lock), `src/nbajam_net.cpp` (compat id, hash packets) and
`server/game_manager.py` (matching and comparing). What it took:
- **Where the lockstep is.** DirtySDK's NetGameDist (`NetGameDistInputQuery` `sub_8282FB38`,
  wrapping `NetGameDistInputQueryMulti` `sub_8282EF60`, which returns the frame number). The game
  has two input managers: a two-PC one (`sub_825B5350`, which returns 1 when it hands out a
  frame; its dist is at `*(manager+9768)+8`) and a many-PC one (`sub_825B4E00` pumps,
  `sub_825B51B0` hands out; dist at `manager+9744`). The Online Arena uses the two-PC one. Both
  are hooked: each frame handed out is a lockstep frame. A new dist is a new match.
- **The logic is held at 60 fps while online.** Above 60 the logic loop steps 1/N of a second,
  so two PCs at different rates would drift. `OnlineLogicLocked()` holds both game loops at 60
  from joining an XSession (the lobby's game or a match) until two seconds after the last
  lockstep frame; `frame_rate` is left as set and comes back on its own.
- **Only the same build and mod set are matched.** Each copy hashes (XXH3) its source id, the
  loaded `rexruntime*.dll` and every file of the running mod (path and contents) at startup, in
  the background, a few ms. The source id is a SHA-256 of the files the game is built from
  (`src/`, `thirdparty/`, CMakeLists.txt, the ReXGlue tomls, `generated/rexglue.cmake`; CRLF
  read as LF), made at build time by `src/source_id.cmake`. Not the exe itself: it holds its own
  source paths and link time, so two builds of the same sources differ, and the launcher builds
  the game on each PC. The 32-bit result, the compat id, goes to the server in the tunnel's
  hello (the field NHL used for its roster) and is part of the matchmaking key, so copies that
  differ never meet. Each copy's log and the server log show it.
- **Desync hashes.** Every 60 lockstep frames each copy hashes the frame number plus the game
  state and sends it through the tunnel (kind 7: vip, match, frame, 64-bit hash). The server
  pairs hashes by game and frame; when they differ it logs `game N: DESYNC at lockstep frame F`
  and sends kind 8 to both copies, which log `[lockstep] DESYNC` once a match. The state hashed is
  the first 0x80000 bytes of the 16 MB guest arena at 0xBB5E0000 (a pool of 0x23AC-byte
  animation blend objects, vtable 0x820283E8, tag 'VBR2'; every player's pose and position) plus
  24 bytes at 0x82B618A8 (a random-number block). They were found by dumping all committed guest
  memory of both copies at three frames (`lockstep_state_dump`) and keeping what is equal on both
  and changes between frames. Thread stacks (0x70xxxxxx), the dists
  themselves and most heap pointers differ between copies and are left out. Before hashing, each
  copy checks the ranges are committed and the pool's signature is in place, so a game version
  with a different layout sends nothing rather than false alarms. A copy that took a detour
  through JAM NOW first (a different heap history) still hashed equal to the other.
- **The lobby crash** was the server's leaderboard tree. The client makes a node with CHDS 0 a
  leaderboard (a 28-byte leaf) and any other node a folder whose children are the node ids
  CHDS <= id < CHDE (`sub_826D8078`). The tree's root came as a leaf, but the lobby reads the
  root's child list (`node+48`, through `sub_82AAE2D8` and `sub_82AAF530`), so it read past the
  object into whatever the heap held next: harmless until the heap was reused, which made the
  crash come and go (once in five lobby visits in one run). The root is now a folder with the
  empty child range [2, 2). 20 lobby visits in a row (`online_arena_lobby_loop.txt`) pass.
- **Later lobby visits join a playgroup.** Leaving the lobby with B and coming back works the
  first time; from the third visit on the game sends `joinPlaygroup` (playgroup 0) instead of
  `createPlaygroup`, and an empty reply left it on "Please Wait". The server now answers it like
  a create. The second visit also leaves without `removePlayer`, so its lobby game stays on the
  server and the game makes no new one after that; searching still works (phase 4 looks at
  leaving games cleanly).
- **On screen:** a desync also shows a banner across the top of the game window for 12 seconds
  ("Out of sync with the other player since 0:20 ..."), an ImGui dialog that exists only while
  shown, since the runtime's drawer hooks the window's input while it has any dialog.
- **Internet conditions on one PC:** the server's `--sim-latency`, `--sim-jitter` and `--sim-loss`
  hold or drop the datagrams between players. At 50 ms each way (a 100 ms round trip, about
  Indiana to the UK through the server), 15 ms jitter and 1% loss a full match played to the end
  in step, all hashes equal, the logic at 60 fps throughout; it took 10:24 against 9:52 with no
  delay (the lockstep waits for input now and then).
- **Debug settings** (nbajam/Online): `lockstep_state_dump` (frames to dump guest memory at, to
  `lockstep_<frame>_<pid>.bin`), `lockstep_hash_ranges` (hash other `addr:len` ranges),
  `lockstep_test_desync` (change one hashed word at a frame, to test the alarm) and
  `lockstep_free_logic` (no 60 fps hold; with it a 120 fps copy lost the link within 300 frames).

Still open: the test between two PCs and then across the internet (steps in
`docs/ONLINE_TESTING.md`). Tests: `online_arena_play.txt` on both copies plays a match; `online_arena_detour.txt` against
`online_arena_wait.txt` gives one copy a different memory history; `--lockstep_test_desync=3000`
on one copy checks the alarm.

**Phase 4 results (2026-12-06):** on one PC, a match ends in the server's records and the lobby
shows them: back in the lobby the winner's panel reads SESSION RECORD 1-0 and (with a first
threshold of one win, see ArenaStats below) BRONZE 1/1, one bronze
medal in the Arena history and "BRONZE x1" on the player card, the loser's 0-1, and the winner's
copy unlocks **Arena Noob** a few seconds later. The Arena challenges (FRIENDS, CO-OP, VERSUS) show
each player's totals. The code is `server/stats.py` (the stat group, medals, the challenge
leaderboard) and the stats and game report handlers in `server/nbajam_server.py`; the server
keeps one row per player per match in `arena_results` (SQLite, `server/data/nbajam.db`). What it
took:
- **The game report.** Both copies send one at the buzzer (game reporting component 0xC,
  command 1): `FNSH` 1, and for each player `pointSpread` (positive for the winner),
  `timePlayed`, `USERRESULT` (0 played to the end, 3 quit) and the challenge stats. The server
  checks the game and its players against the match it made, records the first report for every
  player in it and compares the second with it. A player wins on a positive point spread, or by
  playing to the end when everyone else quit; one who quit counts as a game not finished.
- **ArenaStats.** The lobby asks for the stat group 'ArenaStats' (wins, losses, a count per medal
  colour, time and games played, games not finished) for all time and for the current week
  (`getStatGroup`, then `getStatsByGroupAsync`, whose values come as a notification). The client
  files the values under the notification's KEY and reads them back from `No_Scope_Defined`,
  Blaze's name for a group with no key scopes: any other key left it reading a null, which
  crashed both copies on reaching the lobby. The week ends at `weeklyDay`/`weeklyHour` (UTC); a
  week's wins reach the medal thresholds (`O_BRONZE_THRES` ... `O_DIAMOND_THRES`) one after
  another, each a medal of that colour. They are 5/10/15/20/25 wins, the game's own step: the
  lobby's medal bar takes the week's wins / 5 as the medal being earned (`sub_826629E8`, plus one
  in `sub_82659160`) and draws the wins against that medal's threshold (`sub_82669A98`; the
  thresholds sit in the Arena object at +8, the rewards at +28, set by `sub_82659190`). The
  first tests used 1/3/6/10/15, which left the bar on BRONZE 2/1 and 3/1. The lobby's
  countdown matches the server's week.
- **The two achievements come with it.** The client adds up the medal columns into the profile
  value `PROFILE_ARENA_MEDALS` (`sub_82663B18`) and its achievement code unlocks Arena Noob at 1
  and Arena Vet at 10 from that; the server only has to send the medals. Arena Vet needs ten
  medals, so several weeks of wins; not tried.
- **The challenge leaderboard.** The challenges read one leaderboard in the tree
  'ArenaChallenges', with a column per challenge stat (assists, timesOnFire, ... and the same with
  `coop_`), matched by name (`sub_82666810`). The client's leaderboard service picks the board by
  place, not by name: the first leaderboard of the first folder of the first folder under the root
  (`sub_82AAF530`); a tree of 4 x 4 x 4 boards, each named after its place, showed which. The
  board's own rows (`getLeaderboard`, the player's friends) add up to the FRIENDS progress; the
  player's row comes from `getFilteredLeaderboard` and is put after them unless it is among them,
  and the last row is read as the player's (CO-OP and VERSUS). So `getLeaderboard` must end with
  the player; with no friends lists here it is the player alone. Which stat a challenge counts is
  the game's data (this week's FRIENDS challenge, "Razzle Dazzle shots", reads taunts).
- **Leaving.** After the match each copy leaves the game (removePlayer) and the empty game goes;
  back in the lobby the copies can search again.
- **The lobby game left behind** (phase 3) needs nothing more: a player is in one game at a
  time, and the server takes them out of the old one when they search, make or join a game, or
  disconnect, so the second visit's lobby game stays only while that player idles in the menus
  (20 lobby visits in a row leave one such game; a search removes it).

Still open: medal rewards (`O_*_RWD`, JAM points per medal, shown as NEXT REWARD) are 100, 250,
500, 1000 and 2000 (3,850 for a full week), but the game has not paid one yet: the win that
made five in the week (a bronze medal; the bar then moved on to SILVER 5/10, NEXT REWARD 250)
paid only the match rewards (won game 425, online completion bonus 125 to 150, plus the in-game
bonuses; a lost game pays 75 plus the bonus). Where the game pays them is not found; perhaps
when the Arena week ends. Leads: the Arena object (made by `sub_8265D0B8` in `sub_826660A8`,
kept at +56 of its owner) gives a medal's reward through its method +20 (`sub_82659118`,
reward = slot medal + 7) and the medal being earned through +28 (`sub_82659160`); and the
game report's `currentArenaWins` comes back 0 from a player with wins that week, a count the
server never fills. 'ReportStats', a stat group the game asks for when a match starts
(`sub_82668560`, with "onl_2v2" and "quickmatch"), is answered with no columns and the game
carries on. Friends lists for the FRIENDS challenge; Arena Vet untried. Test:
`online_arena_full.txt` on both copies plays a match and returns to the lobby.

**After that:** Remix 2v2, 21, Domination, Elimination and Smash online (Online Arena modes, mostly
mode lists once the flow works), Jam Party, four separate PCs, and direct PC-to-PC links with the
tunnel as a fallback to cut latency.

**Phase 5 and hosting:** `docs/PUBLIC_HOSTING.md` lists everything left before online play goes
public and the plan for the public server (a VPS in Chicago or New Jersey, picked in the closed
beta). Nothing from online play is pushed
or released until all of it is done.

**Testing:** two copies on one PC, each with its own virtual address, driven by the input scripts;
then a second PC; then a long-distance player.

**Decided:** the first release is Online Arena 2v2 between two PCs, each with up to two local
players. The server is Python, reusing NHL's tunnel; PocketRelay is read for the wire format, not
forked. No rollback: saving the whole guest state every frame isn't practical, so the game's own
lockstep stays (about 70–85 ms of input delay each from Indiana to the UK, against Parsec's
~120 ms for guests).

**Identity (2026-12-08):** there are no Xbox LIVE tickets, so each install makes a random XUID
and secret once (`online_identity.toml`) and proves the secret at the start of every TCP
connection to the server; the server accepts a login only for the XUID that connection proved,
and gamertags are unique on the server. Details and known limits: `docs/PUBLIC_HOSTING.md`
items 13 and 14. Found on the way: the game's saves follow the signed-in XUID
(`Documents\nbajam\<XUID>`), so online play has saves of its own, apart from the offline
profile's (`B13EBABEBABEBABE`); before this every online run started a new folder.

**Open risks:** how much of the setup leans on Xbox LIVE party features (`XPARTY`).

**Tools:** [PocketRelay](https://github.com/PocketRelay/Server), a Mass Effect 3 server on
BlazeSDK 3.x from the same year. It has a redirector, a TDF codec, SSLv3 for Blaze's old TLS and a
game manager. Check its licence before borrowing code; at the least it documents the wire format.
NHL's `tunnel.py` and `nhl3on3_net.cpp`. The Ghidra MCP for NBA Jam's own TDF fields, since
BlazeSDK's `Blaze::...` type names are in the executable. Wireshark for the first connection.

**Until then:** the README's Parsec section.

## 8. Past the PS3 mods' limits

Planned 2026-12-08. johnz1's release notes for the 1990s, 2020s and Legends mods list what a
PS3 mod can't change ([docs/MODS.md](docs/MODS.md), "Improving the published mods"). Three of
those are code, so only this port can fix them. The splice idea in 8a is johnz1's own, so the
docs and the Credits page credit johnz1 for it.

**Order:** two short recon jobs first, because they decide how big the rest is: the clip
catalog (8a step 1) and the team and player repros (8c step 1). Then 8a, the most-repeated
complaint and contained in one subsystem. Then 8b. Then 8c's tables, the longest and riskiest.
Every step runs the game, so only one session tests at a time.

**Rules:** nothing here ships EA audio, art or databases. Mod tables point at clips and assets
already in the player's own copy. New mod-maker tools go in the mod tools repository
(`tools/sync_mod_tools.ps1`).

### 8a. Commentary says modded names

**What we know (2026-12-08):**
- The commentary is EA's AudioFramework speech module. It loads plain XML at run time
  (`data/xenon/audio/speech/loadfile_commentary_eng.xml`): `sentences.xml` (each trigger's
  phrases), `graffitiruntime.xml` (tag tables: a tag and value to the clips that have it),
  `keyworddatabase.xml`, and the clips in `samples.sbr`/`.sbs` (about 11,900 Tim Kitzrow clips,
  240 MB).
- A phrase is a sample bank tag plus a `playerID` or `teamID` tag. The engine plays a clip
  found in both tables. When no clip matches, the module sends "Sample Not Found" (string at
  `0x82097B9C`, in a table at `0x82B45028`), which is a way in.
- `playerID` is the player's `SpeechID` in `bounce.db` (9 bits). There are clips for 282 values
  (0 to 391, plus 9999). Each player's name was recorded about nine ways: `PS_ATT`, `PS_ATT_HERES`,
  `PS_PASSES`, `PS_PASSES_TO`, `PS_S_SUF_HIGH`, `PS_S_SUF_MED`, `PS_W_SUF_MED`, `PS_F_SUF`,
  `PS_TIP_OFF`, with one to three takes of each.
- `teamID` is the team's `SpeechID` (clips for 60 values, 0 to 70). Team names are spoken
  inside whole lines, about ten kinds: `FE_TEAM`, `INTRO_HOME`, `INTRO_AWAY`, `TS_UP_BY`,
  `TS_DOWN_BY`, `EOG_WON_TS`, `EOG_LOST_TS`, `ALLEYOOP_TEAM_HEAT` and `_FIRE`.
- In Legends, 91 of 509 players have `SpeechID` 511, which has no clips. Michael Jordan,
  Charles Barkley, Luka Doncic and Victor Wembanyama are among them, so their names are never
  said. Others borrow a namesake's ID: Anthony Davis has 49, which is Baron Davis's. The
  Charlotte Hornets have 2, which is the Bobcats'.

**Steps:**

| # | Step | Done when | Time |
|---|---|---|---|
| 1 | **Clip catalog.** Done 2026-12-08: `tools/commentary_clips.tsv` (results below). Get every clip out as WAV and list, per `SpeechID`, what each name clip says: a last name, or a full name. For teams, list per kind of line whether it says the city or the nickname. Also check what `playerID` 9999 is. Use vgmstream if it reads EA's `.sbr`/`.sbs` with XMA; that's a download, so ask first. Otherwise, add a debug flag that plays one clip by id in the game, and record it with `audio_meter.ps1 -Game -Wav`. | A table that says, for every name and team line, what's spoken | 2–3 days |
| 2 | **Take tables, as data first.** Done 2026-12-09: the game reads a mod's tables, so no code was needed (results below). `graffitiruntime.xml` is plain XML the game loads at run time, and a `playerID_<n>_2` table is just a list of clip keys. Test whether a mod's copy is honoured: a new table at an unused value (400) holding only Joe Johnson's last-name takes, and a test player given `SpeechID` 400. If the game reads it, no code is needed. If not, find the graffiti lookup in Ghidra and filter the takes there (`src/nbajam_speech.cpp`). | A player on 400 hears "Johnson" lines and never "Joe Johnson with" | 2–3 days |
| 3 | **The mod tool.** Done 2026-12-09: `tools/mod_commentary.py`, which `mod_import.py` runs on every import. From the mod's roster: each namesake gets a new `SpeechID` whose table holds the namesake speaker's last-name takes only (no full-name, first-name or nickname takes). Each team on another team's ID gets a table with the city takes of one and the nickname takes of the other (the Charlotte Hornets: the Bobcats' "Charlotte" takes, New Orleans' "Hornets" takes), leaving out intros that name the wrong team. It writes the mod's `graffitiruntime.xml` and the new `SpeechID`s in `bounce.db`, from `tools/commentary_clips.tsv`. | Legends' namesakes and renamed teams are covered | 2–3 days |
| 4 | ~~**Clip splicing and trimming.**~~ Dropped 2026-12-08: the player lines say the last name alone, so no name needs two clips, and no clip in the bank says the surnames of the players who have none. Team intros say city and nickname inside one sentence; a renamed team goes without them. | — | — |
| 5 | **Checks.** Done 2026-12-09 (results below). Scripted Legends matches with remapped players and teams. Record the game's audio only and listen; the base game's commentary is unchanged. | Every remapped name is right in every line it gets; nothing else changes | 2 days |

**Open questions the catalog answered:** which bank to use for each part of a splice (none:
the lines say the last name alone, so there's nothing to splice), and whether a player with no
clips should get 9999's lines (no: they're guest names, so silence is better).

**Tools:** the Ghidra MCP for the speech module, vgmstream or the game itself for the
catalog, `audio_meter.ps1 -Game -Wav` for the checks, and `tools/tdb.py` for `SpeechID`.

**Step 1 results (2026-12-08).**
- **How it was made.** vgmstream (r2168, from its GitHub releases, kept outside the
  repository) reads `samples.sbr`: 11,872 XMA2 clips, 44.1 kHz mono. `-m -I -s 1 -S 0` lists
  every clip's length as JSON in 23 s, and `-s N -o x.wav` decodes one. A clip's stream name is
  its key in hex. `samples.xml` names each key after its recording: phrase type, a code from the
  name (two letters of the first, five of the last), and the take (`01`, `NK` for nickname,
  `R1` for a re-record), as in `PS_ATT_HERES_JOJOHNS_01`. `graffitiruntime.xml`'s
  `playerID_<SpeechID>_2` and `teamID_<SpeechID>_2`/`_3` tables list the keys. whisper.cpp
  (b5907 with the `small.en` model, also outside the repository) transcribed the 2,977 player
  name clips and 723 team lines with no hint, in about 12 minutes at idle priority, using
  `-ac 384` (a 7.7 s window instead of 30 s).
- **The table:** `tools/commentary_clips.tsv`, one row per clip: index, key, name, tag,
  `SpeechID`, phrase type, code, take, the base game's name for that `SpeechID`, the transcript,
  length, and `says`. `says` is worked out from the transcript: `last`, `first`, `full` or
  `other` for players, and `city`, `nickname`, `both` or `neither` for teams. It's automatic, so
  read `other`/`neither` rows by their transcript: most are surnames Whisper spells by ear
  ("Elijah won" for Olajuwon), nicknames ("the mailman") or short forms ("the Mavs").
- **Players say the last name.** In take 1 of eight phrase types, 55–72% of transcripts match
  the last name, and most of the rest are misheard surnames. `PS_W_SUF_MED` take 1 says the full
  name ("Joe Johnson with…", 62%), and its later takes say the last name. The extra takes some
  players have say the first name or a nickname ("Dominique!", "'Nique!").
- **Teams say one or the other.** Each short line (tip-off, up by, down by, won, lost) has a
  nickname take ("The Bobcats win the tip!") and a city take ("Charlotte wins the tip.").
  `INTRO_HOME`, `INTRO_AWAY` and `FE_TEAM` say both ("This is the Charlotte Bobcats").
- **`playerID` 9999 is a pool of guest names** (Mark Cuban, Mrs. Claus, Sean Elliott, Black
  Thought), not generic lines. A player with no clips is better left silent.
- **What the mods' players hear.** About 50 to 57 players per mod are namesakes (Jalen Johnson
  on Joe Johnson's clips, Draymond Green on Jeff Green's): most lines already say the right
  last name, and only the full-name and first-name takes are wrong. About 150 to 240 per mod
  have someone else's clips or none (`SpeechID` 511), and for only one to three of those does any
  speaker share their last name (Moses Malone and Karl Malone). So the bank can't say most
  of those names at all, and splicing two clips wouldn't change that.
- **So steps 2 to 4 change:** take selection instead of splicing, perhaps as data alone (steps
  above). Teams gain the most: a renamed team gets every short line right.

**Steps 2, 3 and 5 results (2026-12-09).**
- **The game reads a mod's tables.** A test mod's `graffitiruntime.xml` added a
  `playerID_400_2` table holding Joe Johnson's last-name takes, and its `bounce.db` put LeBron
  James on `SpeechID` 400. In a JAM NOW match he was "Johnson" six times and never "Joe Johnson
  with". So no code and no Ghidra hook were needed: new tables at unused values work as data.
- **The tool: `tools/mod_commentary.py`** (`check MOD` says what changes, `write MOD` does it;
  `mod_import.py` runs it on every import). From the mod's roster:
  - A player named like one of the game's speakers but put on other clips goes back to his own.
  - A namesake gets a new `SpeechID` (392 up) whose table holds the speaker's last-name takes
    only: the eight short phrases and the later takes of `PS_W_SUF_MED`. Left out are the full-name
    take, first names, nicknames and the `_BOSS` lines ("the Mailman"). Namesakes of one speaker
    share a number. Names are matched loosely, to get past the game's own typos ("Dwayne" and
    "Dwyane" Wade, "Mourninig") and suffixes (Jr., II).
  - A team whose city and nickname the game has, but not together, gets a new `SpeechID` (69,
    then 71 up). It holds the city takes of the team from that city and the nickname takes of the
    team with that nickname, in `teamID` `_2` and `_3` (up by, down by) and `tID_scoring_team`
    (the alley-oop "heating up" and "on fire" lines). Intros and `FE_TEAM` say both names, so
    they're left out. A team with half a match (the Vancouver Grizzlies, only "Grizzlies") gets
    that half.
  - The rest stay as they are, since no clip says their name. Records the same as the game's own
    (the hidden Shaquille O'Neal on team 99) are never touched.
  - It's idempotent: a player on a number it made counts as on the clips that number's table
    holds, so a second run gives the same files. A `graffitiruntime.xml` the mod maker wrote is
    left alone (a `write` refuses). `tools/test_mod_tools.py` tests all of this.
- **The catalog gained the alley-oop team lines**: 184 `tID_scoring_team` clips
  (`ALLEYOOP_TEAM_FIRE`/`_HEAT`), transcribed like the rest. Team `says` was rechecked with the
  short forms the commentator uses (LA, OKC, Sixers, Blazers, Sonics) and singular nicknames.
- **What it does to the published mods:** 1990s, 9 players and 4 teams (the Charlotte Hornets
  twice, the Vancouver Grizzlies and the Washington Bullets, each with the half the game has);
  2020s, 19 players and 3 teams (the Brooklyn Nets, the Charlotte Hornets, the New Orleans
  Pelicans); Legends, 15 players and the Charlotte Hornets. A mod added before this gets them
  with `python tools/mod_commentary.py write <mod>`.
- **Checks.** Scripted matches recorded only the game's audio (`audio_meter.ps1 -Game -Wav`),
  then whisper.cpp transcribed it with the names as a hint. In Legends with the tool's tables:
  - Charlotte Hornets against the Detroit Pistons, whose Ben Wallace is on Gerald Wallace's
    last-name takes: "Wallace with the touch", "Wallace firing for two", "To Wallace". The
    commentary said "Charlotte down by two" at the end of the first quarter. The intro named
    only Detroit, and neither "Bobcats" nor "Gerald" came up.
  - LA Clippers against the LA Lakers, whose Anthony Davis is on Baron Davis's last-name takes:
    "Davis.", "Here's Davis!", "Davis is getting into a rhythm", never "Baron". The two teams' own
    lines were as before ("The Clippers down by four", "Los Angeles down by nine").
  - The base game with no mod, the Dallas Mavericks against the Miami Heat: the full intro
    ("the Dallas Mavericks versus the Miami Heat"), "The Mavs win the tip", "LeBron fires",
    "Here's James", "Here's Wade", "Dirk with a big block". That's as before, since the tool
    writes only into a mod's folder and the game has no new code.
  - Not heard in these matches: the Hornets' alley-oop lines (`tID_scoring_team` 69) and their
    tip-off. They come from the same kind of table as the lines that played.

### 8b. Two-man teams without blank players

**What we know:** the base game already has two teams with two players each: team 46 (Gorilla
and Slamson) and team 56 (Colin Cowherd and Michelle Beadle). Legends pads 10 two-man teams with
a blank third player: name `"   "`, `SpeechID` 177, rating 0, a stickman body. That lets you pick
either real player, but you can also pick the blank. The online mode 21 stops at team select with
one-player teams, probably in the same code (see 3).

**Steps:**

| # | Step | Done when | Time |
|---|---|---|---|
| 1 | **Baseline.** In the base game, pick teams 46 and 56 and note what team select allows: who you control, and whether you can switch. Do the same for a Legends team with a blank player. | We know exactly what breaks | Half a day |
| 2 | **Find the roster code.** In Ghidra, find the C++ that gives the front end a team's roster and the player choice. Pull team select's Apt script out of the `fe` archive with `tools/bgfa.py` and find what assumes three or more players. | The check that skips the choice is found | 2–4 days |
| 3 | **The fix.** With two players, team select lets the human choose either one, and the CPU or partner gets the other. Use a C++ hook. If the check is in the Apt script, patch it in memory at load time, because we ship no EA files. | Either player of a two-man team can be picked, in every mode with team select | 2–4 days |
| 4 | **Imports.** `mod_import.py` can drop the blank fillers (blank name, rating 0, stickman body) from the player's own import, with a line in `import_report.txt`. Ask before making that the default. | Legends imports without blank players, and two-man teams still work | 1 day |

**Done when:** teams 46 and 56 and Legends' two-man teams let you play either player. Teams of
three or more are unchanged.

### 8c. More teams, arenas and players

**What we know (2026-12-08):** the databases have room; the limits are in the code or the art.

- **Teams:** the `team` table has 67 rows (IDs 0 to 66), but its ID fields go to 100. Player
  `TeamId` 99 is the pool of players with no team (194 in Legends), and `userteamwins` already
  has 100 rows. Each team's art IDs (`AssetID`, `RenderAssetID`) top out at 66. Teams past 67
  play, and since 2026-12-08 their jerseys have names and numbers too (step 1 results below).
- **Arenas:** the 39 are `environment` rows 0 to 38. Row 39 is the tutorial and the rows after
  it are the half courts for the online modes. Each arena is a row, a collection in the attribute
  database (`atlanta_0`), and its art.
- **Players:** the `player` table has 509 rows (IDs 0 to 508). Its ID field is 10 bits, with a
  meta range to 600. All three mods have exactly 509: they reuse the base game's 31 deleted rows
  (`Deleted` 1, `TeamId` 100) rather than add any, so 509 is where they stopped. The game
  itself takes more (step 1 below). Per-player save tables match that count: `playerunlocks`
  has 509 rows and `userplayerwins` 508; players past them still play.
- **Player looks** (johnz1's "model slots"): a player's `AttribKey` names a `ge_gen3player`
  collection, which sets the body, head, jersey cut and uniform textures. There are about 390
  (779 collections, each with its reflection). The mods use 335 to 369 of them and share 96 to
  129 between players, so a new player borrows someone's look and the mod changes its textures.
  A new look needs a new collection, and `tools/attribdb.py` can't add one yet. `AssetID`
  (9 bits, to 500) goes to 417 in the base game and 440 in the mods; what it selects is still to
  find (probably the front end's portrait).
- The game reads these tables through EA's T3db manager into its own record classes (their
  field names are at `0x82017A00`–`0x82017E80`), so the counts come from the database at run
  time. The limits will be arrays or loops in the code that uses the records.

**Steps:**

| # | Step | Done when | Time |
|---|---|---|---|
| 1 | **Repros.** Test mods made with `tools/tdb.py add`, run under the WinDbg MCP (SDK patch 0019 logs the guest `lr` at a crash). Teams: a 68th team that reuses team 0's art IDs and arena, with three players moved onto it, so only the count changes. Players: a 510th player, a copy of an Atlanta player with a new ID. Whatever works with reused art is tried next with new art IDs (`AssetID`, `RenderAssetID`). | Each crash and what it reads, or proof that the count alone is fine | 2–3 days |
| 2 | **Find the fixed tables.** ~~Every array sized for 67 teams or 509 players.~~ Done 2026-12-08: there were none for the counts. The only limit was the jersey name and number sets, which exist for teams 0–66. | — | done |
| 3 | **Raise them.** Done 2026-12-08 by `src/nbajam_jerseys.cpp`: a team numbered 67 or more uses its `RenderAssetID`'s jersey sets. | A test mod with 80 teams and 600 players reaches team select and plays team 79 with player 599 (passed: "NINETYNINE 99") | done |
| 4 | **Arenas.** The same approach for a 40th arena that reuses another arena's art, then one with its own. | A match plays in arena 44 | 1 week |
| 5 | **New player looks.** `tools/attribdb.py` learns to add a `ge_gen3player` collection (and its reflection and texture packs) copied from an existing one under a new name. Check that the game loads the bigger vault and draws a player with a look of his own, with textures from the mod's `textures/` folder. | A new player with his own look plays in a match | 1 week |
| 6 | **Checks.** The base game and the three mods play as before; saves load; the big test mod saves and reloads. Online play matches only the same mod set, so it needs nothing new. | All pass | 2–3 days |

**Risk:** some limit may be in an asset, not the code, such as a front-end texture holding all
67 logos. That would need art from mod makers rather than a hook. The repros and step 2 show this
early. We stop and report before step 3 if the list is long.

**Step 1 results (2026-12-08).** Every test mod copied Atlanta's team row and Joe Johnson's
player row, so the art IDs, arena and colours stayed the same and only the counts and numbers
changed. Matches were against the Heat, in Miami.

| Test mod | Result |
|---|---|
| A 68th team (row 67, ID 67) with McGrady, Stuckey and Villanueva moved onto it from Detroit | Boots; team select lists 68 teams. The grid sorts by city, so the new team sat on page 1 and Washington moved to page 2. Matches hung on the loading screen 3 times out of 3 on the 17:44 build, while Mavericks against the Heat loaded. On the 20:58 build it loads in about 4 s, 5 times out of 5. Nothing about teams changed between the two builds, so the hang was probably a race. |
| The Hawks renumbered to 67, still 67 teams | Plays. |
| 68 teams, the new one numbered 49 (an empty "INVALID" slot) | Plays. |
| A 510th player (ID 509) on the Hawks, jersey number 99 | Plays; the jersey reads "FIVETENTH 99" from the new row. The HUD name plate and the team-select portrait are Joe Johnson's, so they follow `AssetID`. |
| 80 teams (IDs to 79) and 600 players (IDs to 599); team 79 has only players 598 and 599 | Boots and lists all 80 teams; team 79 plays. Its jerseys have no name or number, front or back. |

- **So the counts aren't the limit**, at least up to 80 teams and 600 players. The `playerunlocks`
  and `userplayerwins` tables needed no new rows. Team IDs past 100 and player IDs past 600 are
  still untested, because the meta XML's ranges stop there.
- **Why the jerseys are blank:** each player's name and number texture is built from three sets
  of assets, each named by team number and each present only for 0–66:
  - `jersey_font_<team>_<n>`, the font: `JERSEY_FONT_*` entries in
    `genbigs/jersey_font_big.ast`. Built in `sub_82263E58`.
  - `font_<team>_<n>`, the number placement: `render_font_placement` in the attribute database.
    Built in `sub_82260088`.
  - `team_remap_<team>_<kit>`, the colours: `render_recolouring`. Built in `sub_82260108`.

  The team number comes from the player's match slot (+0x0C) and the match team record (+0x00,
  set from team select by `sub_822D4BB0`). The Hawks numbered 67 were blank too, and the Heat
  next to them weren't, so the cut is at 67. None of the three mods changes these sets.
- **The fix (2026-12-08), `src/nbajam_jerseys.cpp`.** At startup it reads the team table of the
  `bounce.db` the game will read: the mod's, through the layered game drive, or else the game's.
  Each team numbered 67 or more is given its `RenderAssetID`, the team whose uniforms it wears,
  or its `AssetID` if that is past 66 too. A hook on the string formatter (`sub_824902B8`)
  swaps the team number when the format is one of the three set names. Teams 0–66 are
  unchanged. The log names each remapped team ("67 as 0, …"), and warns about a team with
  neither art ID under 67. Test: the 80-team mod's team 79 (a copy of Atlanta) reads
  "NINETYNINE 99" and "NINETYEIGHT 98" in Atlanta's font and colours, and Wade's "WADE 3"
  beside them is unchanged. The base game logs nothing. (Digits in a last name come out as
  junk glyphs: the name font has none.)
- **Still open:** a new team with art of its own (`AssetID` and `RenderAssetID` past 66: logos,
  uniforms, jersey sets), arenas (step 4) and new player looks (step 5). Also worth checking:
  the mods' retro teams numbered under 67 wear another team's uniforms (the 1990s Team USA
  1992 is ID 30 with `RenderAssetID` 28) but keep their own ID's jersey sets, so their names
  and numbers may not match the uniform. The same remap, driven by a table in the mod, would
  fix that if they don't.
- **If a load hangs again:** `cdbX64 -pv -p <pid> -c "~*k 40; q"` gives every thread's stack. Name
  the frames with the exe's `.pdata` function starts and `nbajam_now.map`: the generated functions
  keep their addresses between builds, and an overridden one shows as `__imp__sub_...`.

## Plugins and tools checked

The Claude plugin catalog has nothing for these items beyond the reverse-engineering skill that's
already installed. The useful tools are already connected to this project: **Ghidra** (modes,
Blaze fields, texture hook), **RenderDoc** (textures, ultrawide, the 120 fps black frame),
**WinDbg** (the mode crashes) and **context7** (Vulkan and library docs for the Linux build).
The outside programs that help are named under each item: PocketRelay, Wireshark, an upscaler,
Gamescope.
