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
| 7 | [Online play (M8)](#7-online-play-m8) | Highest overall | 6–8 weeks | Big bet |

### Suggested order

1. **Linux first look**, because a few days decide whether the Deck is a promise or a "no".
2. **HD texture hook**, since it's short, visible, and gets mod makers working while we do the rest.
3. **Online-only modes** as the headline of the next big release.
4. **Ultrawide look** and **smaller Clang** fit into gaps between the big items.
5. **Online play** after that. It touches separate code (network layer, our own server), so it can
   run alongside the others in its own session.
6. **The Linux build**, if the first look says yes.
7. ~~**120 fps**~~: done, the headline of 1.0.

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

**The plan (6–8 weeks):**
1. Port NHL's signed-in profile, XNet addressing and DNS/LSP redirection (`nhl3on3_net.cpp`), so
   the game connects to our server. Log its first bytes to learn whether it starts with TLS.
2. A redirector and Blaze login, until Online Arena's lobby opens.
3. The game manager: create, join and matchmaking for two PCs.
4. The match itself over NHL's UDP tunnel (`tunnel.py`), which gives each PC a virtual address.
5. Game reporting, so a match ends cleanly.

**Tools:** [PocketRelay](https://github.com/PocketRelay/Server), a Mass Effect 3 server on
BlazeSDK 3.x from the same year. It has a redirector, a TDF codec, SSLv3 for Blaze's old TLS and a
game manager. Check its licence before borrowing code; at the least it documents the wire format.
NHL's `tunnel.py` and `nhl3on3_net.cpp`. The Ghidra MCP for NBA Jam's own TDF fields, since
BlazeSDK's `Blaze::...` type names are in the executable. Wireshark for the first connection.

**Until then:** the README's Parsec section.

## Plugins and tools checked

The Claude plugin catalog has nothing for these items beyond the reverse-engineering skill that's
already installed. The useful tools are already connected to this project: **Ghidra** (modes,
Blaze fields, texture hook), **RenderDoc** (textures, ultrawide, the 120 fps black frame),
**WinDbg** (the mode crashes) and **context7** (Vulkan and library docs for the Linux build).
The outside programs that help are named under each item: PocketRelay, Wireshark, an upscaler,
Gamescope.
