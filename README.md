<h1 align="center">NBA Jam OFE+</h1>

<p align="center">
  <b>NBA JAM: On Fire Edition, running natively on Windows.</b><br>
  The 2011 Xbox Live Arcade game, recompiled from its Xbox 360 code into a PC program,<br>
  with the sharpness, smoothness and PC features it never had.<br>
  <b>Now at up to 240 fps: the smoothest NBA Jam ever.</b>
</p>

<p align="center">
  <a href="https://github.com/DockingOnly/nbajam-ofe-plus/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/DockingOnly/nbajam-ofe-plus?style=for-the-badge&color=e8541c&label=download"></a>
  <img alt="60, 120, 144 or 240 fps" src="https://img.shields.io/badge/fps-60%20%7C%20120%20%7C%20144%20%7C%20240-f5b400?style=for-the-badge">
  <img alt="Windows 10 and 11, x64" src="https://img.shields.io/badge/windows-10%20%7C%2011%20x64-2e6bff?style=for-the-badge">
  <a href="LICENSE"><img alt="MIT licence" src="https://img.shields.io/badge/license-MIT-444?style=for-the-badge"></a>
</p>

<p align="center">
  <img src="docs/images/match.jpg" alt="A 2-on-2 match" width="900">
</p>

> [!IMPORTANT]
> **No game files are included.** You need your own copy of the Xbox Live Arcade game (title ID
> `584111EC`). The launcher builds the PC version from it, on your PC. This is an unofficial fan
> project, not affiliated with or endorsed by Electronic Arts, the NBA or Microsoft.

## 🔥 The smoothest NBA Jam ever

The console drew NBA Jam at 60 frames a second. OFE+ draws it at **120, 144, 240 fps
or your display's own refresh rate**, so every crossover, alley-oop and on-fire dunk is shown two to
four times as often. The game itself still runs at its normal speed: a match lasts as
long and plays the same at 240 fps as at 60.

- **Every screen, not just the court.** Menus, matches, instant replays and the post-match
  highlight reel all run at the high rate.
- **The same camera and highlights as at 60.** The match camera eases on real time, not per
  frame, so it pans as smoothly at 240 fps as at 60, and the replay records as often as at 60, so
  the post-match highlights are full length at every rate.
- **Even frames.** A precise frame clock spaces the frames out evenly instead of letting them
  bunch up, the same clock that holds 60 fps to within 2 ms on 99% of frames.
- **One setting.** Pick Frame Rate in the game's settings menu (F1, or Back + Start: 60, 120, 144
  or Match display),
  on the game's page in RecompLauncher, or set `frame_rate` in `nbajam.toml` (20 to 240, 0 for
  the display's rate, or the graphics driver's frame cap when that's lower). Press F3 in the
  game to see it.

60 stays the default, as on the console. The higher rates need a faster PC and a high
refresh rate display to show off.

## 🧰 Make your own mods

The **[NBA Jam OFE+ Mod Tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools)** let you
make mods of your own, working on your own game's files. They're plain Python and have their own
releases.

| What you can change | |
|---|---|
| 🏀 **Rosters and ratings** | Teams, players, ratings, the Jam Store and Road Trip, one field at a time or as a spreadsheet. More teams and players than the game's 67 and 509, each new team in an existing team's art, with names and numbers on its jerseys |
| 🗣️ **Commentary** | The commentary says your roster's names where the game has a clip of them: a new Davis is "Davis", never "Baron Davis with", and the Charlotte Hornets are "Charlotte" and "Hornets" |
| 💬 **Text** | Any line of the game's text |
| 🧍 **How players look** | Body (average, thin, ripped), head size, jersey cut, shoes, and another team's uniform |
| 🎨 **Textures** | Export to PNG, edit in any image editor, and drop it in your mod's `textures` folder: it replaces the game's texture by name, with no archive to rebuild |
| 🧱 **Build on a mod** | Put yours on top of another mod (`base` in its `mod.toml`), holding only what you change |
| 🔎 **Find anything** | One player's record, looks and every texture he wears, or a word across the game's textures, text and data |
| ✅ **Check a mod** | Catch files the game can't read and misspelled texture names before you play, and see what your mod changes |
| 📦 **Share it** | Pack your mod as one zip: players drop it on the launcher's Add a mod |
| 🧩 **PS3 mods** | The importer behind the launcher's Add a mod, to build on johnz1's editions |

**[Download the mod tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools/releases/latest)**
and unzip them into your NBA Jam OFE+ folder. The launcher's Add a mod also downloads them there,
with a Python to run them, the first time you use it. Their page is the guide to making a mod.

## What you get

| Feature | |
|---|---|
| 🏀 **The whole offline game** | JAM NOW, every Road Trip challenge, and JAM Central's badges and store, for up to four players, with saves and unlocks that carry over |
| 🔥 **Sharp** | Internal resolution up to 4K, up to 4x anti-aliasing, anisotropic filtering, widescreen or letterboxed |
| ⏱️ **Smooth** | **[120, 144, 240 fps or your display's rate](#-the-smoothest-nba-jam-ever)** at the game's normal speed, or a locked 60 with even frame pacing (99% of frames within 2 ms of 16.7 ms), and no shader stutter in play |
| ⚙️ **Settings in the game** | A PC settings menu over the game on F1 (or Back + Start on a controller): display, graphics, edition, intro, button prompts and Discord status, with mouse, keyboard or controller |
| 📊 **Performance overlay** | F9 shows a frame counter, then a window with a frame time graph, pacing and input latency, then nothing; also in Settings > Display |
| 🏆 **Achievements** | All 12 (200G), with toasts as they unlock and a panel on F7 or the game's Achievements items (mouse, keyboard or controller) |
| 🎮 **Any controller** | Xbox or PlayStation pads, up to four. PlayStation button prompts appear on their own with a DualShock or DualSense. Per-player remapping, the keyboard as player 1, Steam Input friendly |
| 💬 **Discord status** | Your Discord profile shows what you're playing: JAM NOW, Road Trip, paused or halftime, a running mod with its author, and for how long |
| 🧩 **Mods** | The community's PS3 mods (johnz1's 1990s, 2020s and Legends): drop the download on the launcher and play, each version with its own saves and its author in the game's Credits. Switch between them in the game's Settings. Or [make your own](#-make-your-own-mods) |
| 🚀 **A launcher** | Checks your copy, builds the game, picks mods, sets your name in the game, updates itself from GitHub and saves a problem report for bug reports |

<p align="center">
  <img src="docs/images/main-menu.jpg" alt="The main menu, with patch notes in the JAMnet panel" height="250">
  <img src="docs/images/launcher.png" alt="The NBA Jam OFE+ launcher" height="250">
</p>

## Get started

1. **Download** the latest [release](https://github.com/DockingOnly/nbajam-ofe-plus/releases/latest)
   and unzip it somewhere you can write to (not Program Files).
2. **Run `NBA Jam OFE+ Launcher.exe`** and drop your game on it: the `584111EC` folder, the
   package file inside it, or an unpacked copy.
3. **Click Build game.** It takes 5–30 minutes, once. If Microsoft's free C++ Build Tools aren't
   installed, the launcher installs them first.
4. **Tip off.**

Using [RecompLauncher](https://recomplauncher.com)? The release works there too: Easy Setup takes
your package, builds the game, and keeps its saves and settings with it.

The release's [README.txt](dist/README.txt) covers controls, settings, achievements and mods.

## System requirements

| | Minimum | Recommended | High frame rate |
|---|---|---|---|
| **Plays at** | 60 fps, 720p to 1440p | 60 fps at 4K, 4x AA | 120 to 240 fps |
| **OS** | Windows 10 64-bit | Windows 11 64-bit | Windows 11 64-bit |
| **CPU** | 4 cores, 8 threads (Ryzen 3 3100, Core i3-10100) | 6 cores (Ryzen 5 3600, Core i5-10400) | 8 fast cores (Ryzen 7 7700, Core i7-12700) |
| **Graphics** | DirectX 12 (GTX 1050 Ti, RX 570, Arc A380) | RTX 3070, RTX 4060 Ti or RX 6700 XT | RTX 3070 for 1440p at 144 fps, RTX 4080 for 4K at 144 fps |
| **Memory** | 8 GB | 16 GB | 16 GB |
| **Storage** | 14 GB free: the C++ Build Tools (8.3 GB), the game (1.1 GB) and 4 GB on the system drive while it builds | The same, on an SSD | The same, on an SSD |
| **Display** | Any | Any | A 120, 144 or 240 Hz display, ideally G-Sync or FreeSync |

**What these are based on:** 4K at 60 fps with 4x AA was confirmed by testers on an RTX 4070
and on an RTX 3070 with an i9-10850K. On an RTX 4080 with a Ryzen 7 9800X3D, a match takes 11%
of the GPU at 720p and 30% at 4K, and 71–76% at 4K and 144 fps. The game uses 1.7 GB of memory
at 720p and 3.2 GB at 4K. An Intel Arc tester plays at 60 fps. The minimum column is worked
out from those numbers and hasn't been tried on a PC that slow yet, so
[reports](https://github.com/DockingOnly/nbajam-ofe-plus/issues) from older hardware are very
welcome.

The graphics card needs DirectX 12 at feature level 11_0 or later. Building the game the first
time takes 5–30 minutes depending on the CPU. After that, it starts in seconds.

## Play with friends over the internet

The game's own online modes need EA's servers, which are gone (see [Progress](#progress)). Until
there's a server of our own, you can still play 2v2 with friends anywhere: one PC runs the game
and streams it, and each friend's controller joins it as if it were plugged in. Every mode that
takes four local players works this way, JAM NOW included.

[Parsec](https://parsec.app) is free and is what we suggest:

1. **The host** installs Parsec, signs in, starts the game, and shares a link from Parsec's
   **Share** button (or adds friends in Parsec).
2. **Each friend** installs Parsec, opens the link, and presses a button on their controller.
   Parsec gives the host's PC a virtual Xbox controller for each guest, and the game sees it like
   any other pad: up to four players in all, the host included.
3. Pick sides in the game as usual.

Guests get controller access only unless the host grants more. Everyone sees the host's screen,
so the host's upload speed and the distance between you set the delay. Friends nearby play best.

**Steam Remote Play Together doesn't work** with the game: Steam offers it only for Steam games
whose developer turned it on, and NBA Jam OFE+ is a non-Steam game there. Steam's own Remote Play
(one player streaming to their own other device) does work.

## How it works

Nothing emulates the game. Its PowerPC code is translated, function by function, into C++ by the
[ReXGlue](https://github.com/rexglue/rexglue-sdk) static recompiler and compiled into a native
Windows program. ReXGlue's runtime stands in for the Xbox 360's kernel and its Xenos GPU, on
Direct3D 12.

The recompiled code is EA's, so it can't be shared. Instead, a release carries the recompiler,
this project's sources and the patched SDK, and the launcher does the rest on your PC:

```mermaid
flowchart LR
    A["Your XBLA package"] --> B["Launcher<br>checks title + hash,<br>unpacks"]
    B --> C["ReXGlue<br>PowerPC → C++"]
    C --> D["Clang<br>compiles"]
    D --> E["nbajam.exe 🔥"]
```

## Progress

| | Milestone | |
|---|---|---|
| ✅ | Recompiles, builds and boots | The whole executable translated; every kernel and XAM call the game makes answered |
| ✅ | Renders correctly | Every menu and a full match, as on the console |
| ✅ | Audio, video, input | Music, commentary, the intro movie, four controllers |
| ✅ | Fully playable | Every offline mode plays to its end; saves and unlocks persist |
| ✅ | Sharp and smooth | 4K at 60 fps on an RTX 3070 and an RTX 4070, a precise frame clock, no stutter in play |
| ✅ | PC features | In-game video settings, achievements, prompts, remapping, mods, Discord status |
| ✅ | Release | The launcher builds the game from your own copy in a few clicks |
| ✅ | Above 60 fps | 120, 144 and 240 fps at the game's own speed (1.0), with the camera and post-match highlights as at 60 (1.0.5) |
| 💭 | Online play | The game's servers are gone; it talks to EA's Blaze, so it needs a Blaze server of our own. Until then, [Parsec](#play-with-friends-over-the-internet) |

The full story, with the findings behind each step, is in the [roadmap](ROADMAP.md).

## Building from source

For developers: [docs/DEVELOPING.md](docs/DEVELOPING.md) covers building the game and the
launcher, scripted controller input for tests, reading the game in Ghidra, and the tools in
[`tools/`](tools). Mod makers: the [mod tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools),
whose README is the guide; [mods/README.md](mods/README.md) says how to play mods.

## Credits

- [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), the recompiler and runtime, which
  builds on [Xenia](https://xenia.jp)
- [3on3NHL-recomp](https://github.com/Wndwsqrrl/3on3NHL-recomp), our sister port, where the
  launcher and most SDK patches started
- [openjam](https://github.com/gtteancum/openjam), whose findings on the PS3 mod formats showed
  the way for mod support
- johnz1, for the 1990s, 2020s and Legends mods, and the idea behind the commentary saying a
  mod's names

## Code signing policy

The launcher in each release is built from this repository by GitHub Actions
([launcher.yml](.github/workflows/launcher.yml)). We've applied to have it signed through the free
SignPath Foundation program, and until that's approved, releases are unsigned. Once it is, every
signature is approved by hand, and the signed launcher shows SignPath Foundation as its
publisher. The game itself is never signed or shipped: the launcher builds `nbajam.exe` on your
PC from your own copy.

- Committers and reviewers: [DockingOnly](https://github.com/DockingOnly)
- Approvers: [DockingOnly](https://github.com/DockingOnly)

**Privacy:** the launcher and the game send nothing anywhere unless you ask them to, with one
exception. The launcher asks GitHub for the newest release at most twice a day, to tell you when
an update is out, and downloads it from GitHub only when you click **Update now**. GitHub sees
your IP address, as with any visit (see
[GitHub's privacy statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement)).
Turn the check off with `"CheckForUpdates": false` in `launcher.json`. It's also off when the game
runs from RecompLauncher. Everything else happens only when you click for it:

- **Build game**, if Microsoft's C++ Build Tools are missing, downloads their installer from
  Microsoft.
- **Add a mod** downloads the mod tools from GitHub, and Python from python.org, the first time.
- **Report it** saves a zip on your PC and uploads nothing.

Discord status talks only to the Discord app on your own PC; turn it off with
`discord_presence = false` in `nbajam.toml`.

## License

This project's own code is [MIT](LICENSE); third-party code and its licences are listed in
[THIRD_PARTY.md](THIRD_PARTY.md). NBA JAM: On Fire Edition and its assets belong to Electronic
Arts; NBA and team names and logos are trademarks of NBA Properties, Inc. No game code or data is
in this repository or its releases.
