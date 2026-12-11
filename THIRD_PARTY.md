# Third-party software

The release contains code from these projects. Their license texts are in
[`dist/licenses/`](dist/licenses) and ship in the release's `licenses` folder.

| Project | License | Where it is in the release |
|---|---|---|
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.10.0, including code derived from [Xenia](https://xenia.jp) | BSD 3-Clause | `rexruntime.dll`, `rexgpu-xenos.dll`, `nbajam.exe` |
| [FFmpeg](https://ffmpeg.org) (libavcodec, libavutil), commit `0604b464c7` | LGPL 2.1 or later | `rexruntime.dll` |
| [libmspack](https://www.cabextract.org.uk/libmspack/), commit `3059077` | LGPL 2.1 | `rexruntime.dll` |
| [SDL 3](https://www.libsdl.org) | zlib | `rexruntime.dll` |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | `rexruntime.dll`, `nbajam.exe` (the achievements panel and toasts) |
| [spdlog](https://github.com/gabime/spdlog) | MIT | all binaries |
| [fmt](https://github.com/fmtlib/fmt) | MIT | all binaries (through spdlog) |
| [o1heap](https://github.com/pavel-kirienko/o1heap) | MIT | `rexruntime.dll` |
| [xxHash](https://github.com/Cyan4973/xxHash) | BSD 2-Clause | SDK headers in the build kit |
| [toml++](https://github.com/marzer/tomlplusplus) | MIT | `rexruntime.dll`, `nbajam.exe` (settings and `mod.toml`) |
| [SIMDe](https://github.com/simd-everywhere/simde) | MIT | `nbajam.exe` (through the recompiled code) |
| [stb_image](https://github.com/nothings/stb) v2.29 | MIT or public domain (your choice) | `nbajam.exe` (reads the PNG textures of a mod; source in `buildkit/source/thirdparty/stb`) |
| [UTF8-CPP](https://github.com/nemtrif/utfcpp) | Boost Software License 1.0 | header-only, used by the ReXGlue runtime |
| [Recomp Achievements](https://github.com/elripalda/RecompAchievements) (rl-achievements), commit `ba51afd`, with [rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT) and [cJSON](https://github.com/DaveGamble/cJSON) (MIT) | Recomp Achievements License 1.0 (see below) | `nbajam.exe` (source in `buildkit/source/thirdparty/rl-achievements`) |
| [Dock UI](https://github.com/DockingOnly/dock-ui) by DockingOnly (the toasts and the achievements panel; a git submodule) | MIT | `nbajam.exe` (source in `buildkit/source/thirdparty/dock-ui`); `NBA Jam OFE+ Launcher.exe` (its WPF library, Dock.Wpf: the launcher's look, achievements page and toasts) |
| [Inter](https://github.com/rsms/inter) 4.1, through Dock UI | SIL Open Font License 1.1 | the build kit only (`buildkit/source/thirdparty/dock-ui/fonts`, with `OFL.txt`); Windows builds use Segoe UI |
| [3on3NHL-recomp](https://github.com/Wndwsqrrl/3on3NHL-recomp) by Sage Grohs and DockingOnly (the launcher this one grew from, the kernel stub pattern, the guest logger, the 14 generic SDK patches) | MIT | `NBA Jam OFE+ Launcher.exe`, `nbajam.exe` |
| [3on3ArcadeRecomp](https://github.com/startupandhold/3on3ArcadeRecomp) by startupandhold (online play: Xbox LIVE/XNet emulation and the tunnel client, through 3on3NHL-recomp) | MIT | `nbajam.exe` |

The SDK patches in [`patches/rexglue`](patches/rexglue/README.md) build on 3on3NHL-recomp's;
its patch `0004` ports the `resolve_downscale` shader from
[Xenia Canary](https://github.com/xenia-canary/xenia-canary) (BSD 3-Clause, the same license as
the Xenia-derived code in ReXGlue, whose notice is in `ReXGlue.txt`).

Releases also contain a build kit (`buildkit/`) that the launcher compiles the game from on the
player's PC. `buildkit/sdk` is the patched ReXGlue SDK install: the DLLs above, their import and
static libraries (built from the projects above), and headers of ReXGlue, SDL 3, Dear ImGui,
spdlog, fmt, SIMDe, toml++, UTF8-CPP and xxHash. It also contains `TracyClient.dll` from
[Tracy](https://github.com/wolfpld/tracy) (BSD 3-Clause, `Tracy.txt`), which the SDK's CMake
package expects but the game does not load. `buildkit/source` is this repository's source. The
game itself is compiled on the player's PC with Microsoft's C++ Build Tools, which the launcher
installs from Microsoft, under Microsoft's license terms, if they are missing.

The launcher is a .NET 8 application. The self-contained build includes Microsoft's .NET
runtime, redistributed under the Microsoft .NET Library License (`dotnet-LICENSE.txt`), with its
third-party notices in `dotnet-ThirdPartyNotices.txt`.

The release ships no mod tools and no Python. The mod tools are this project's own, use only
Python's standard library, and are released from
[nbajam-ofe-plus-mod-tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools). The
launcher's Add a mod downloads them into the `tools` folder, and
[Python](https://www.python.org)'s official embeddable build for Windows (3.14.10) from
python.org into the `python` folder, unchanged; Python's license (PSF License Agreement), with
the notices of the libraries it bundles (OpenSSL, libffi, SQLite, zlib and others), is
`python\LICENSE.txt` there.

## Recomp Achievements

`thirdparty/rl-achievements` is the library RecompLauncher's achievements are reported through
(`src/nbajam_recomp_achievements.cpp`). Its license, `RecompAchievements.txt`, lets anyone use,
change and ship it in or with a game, free or paid, as long as its license and copyright notice
stay with copies of its source and rcheevos' and cJSON's notices stay with theirs (both are in
the same file and in the library's folder). It does not cover launchers: using it in or for
software that finds, installs, starts or shows other people's games needs its authors' written
permission. Here it is built only into `nbajam.exe`, the game; `NBA Jam OFE+ Launcher.exe`
builds and starts this one game and never links it or reads its messages. A fork that wants it
in a launcher of its own must ask its authors first. The license gives no rights to the names
"Recomp Achievements" or "RecompLauncher" beyond saying that the game supports them.

## LGPL components

FFmpeg is built without GPL, version-3 or non-free components (`CONFIG_GPL 0`,
`CONFIG_VERSION3 0`, `CONFIG_NONFREE 0`). FFmpeg and libmspack are linked statically into
`rexruntime.dll`. To use a modified version of either, rebuild `rexruntime.dll` from the
ReXGlue source (FFmpeg and libmspack are its `thirdparty/FFmpeg` and `thirdparty/libmspack`
submodules at the commits above) with the patches in `patches/rexglue`, and replace the DLL in
the game's folder. The complete source for this port and its build instructions are in this
repository.
