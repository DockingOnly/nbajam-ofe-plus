# Developing NBA Jam OFE+

How to build the game from source, work on the launcher, script the game for tests, read the
game's code in Ghidra, and what each tool in `tools/` does. Players don't need any of this: the
launcher does the build (see the [README](../README.md)).

## Building from source

Windows 10/11 x64, Visual Studio 2022 or newer (Build Tools are enough) with its Clang, CMake,
Ninja and Python 3.

1. Build and install the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.10.0 with the
   patches from [3on3NHL-recomp](https://github.com/Wndwsqrrl/3on3NHL-recomp) (`patches/rexglue`),
   as in that project's `BUILDING.md`, plus this project's
   [patches/rexglue](../patches/rexglue/README.md).
2. Extract your package into `game/extracted/`:
   `python tools/stfs_extract.py <package> -o game/extracted`
3. Check it is the locked version: `python tools/xex_info.py game/extracted/default.xex`
   and compare the hashes with `game.lock.toml`.
4. Build: `build.cmd` (Release; `build.cmd win-amd64-debug` for a debug build). The first build
   runs the recompiler (about 30 s, 166 MB of C++ into `generated/default/`) and then compiles it.
   For crashes, `build.cmd win-amd64-relwithdebinfo` is the same `-O2` code with a PDB: in
   WinDbg the recompiled functions have their names (`bp nbajam!sub_829B90A0`) and
   `dx ((PPCContext*)@rcx)->lr` gives the guest return address.
5. Run `out\build\win-amd64-release\nbajam.exe`. It finds `game/extracted` on its own; saves go
   to `Documents\nbajam`, logs to `logs\` next to the exe. `--guest_log=true` adds the game's
   own messages. `--video_mode_width=1024 --video_mode_height=768` plays it in 4:3.
   **Settings** are in the game's settings menu, F1 or Back + Start (`src/nbajam_settings.cpp`
   for the rows, `src/nbajam_settings_menu.cpp` for Dock UI's settings sheet that shows them):
   display, graphics, edition, intro, button prompts, Discord status. Changes go into
   `nbajam.toml` next to the exe; a start that doesn't reach the main menu after a video
   setting marked Next start changed puts the old values back, and holding Shift (or LB + RB)
   while the game starts puts the video settings back to their defaults. In the repo layout a
   rebuild copies the repo's `nbajam.toml` over the exe's, which undoes changes made in the menu.
   **Mods** are chosen in the same menu (Game > Edition, shown when `mods/` holds any), then
   Restart now;
   see [mods/README.md](../mods/README.md). `--log_textures=true` logs each texture as it
   loads, by the name a mod's `textures/` folder replaces it by, and each one a mod replaces.
   `remap_pad1` .. `remap_pad4` in `nbajam.toml` remap a controller's buttons
   (`remap_pad1 = "a=b, b=a"`); it works on the game's XInput reads, so Steam Input still works
   on top.
   `--skip_intro=true` (or `skip_intro = true` in `nbajam.toml`) skips the EA movie and the
   legal and logo screens: the title is up in about 3 s.
   `--button_prompts=playstation` (or `xbox`; `auto`, the default, picks PlayStation when a
   PlayStation controller is connected as the game starts) shows PlayStation buttons in the
   menus, help bars and tutorials.
   `--gpu_hitch_log_ms=40` logs every frame over 40 ms and what it did
   (`tests\input\two_short_matches.txt` plays two short matches for it).
   F3 shows the game's frame rate; `--frame_pacing_log=true` logs how evenly frames come.
   `--frame_rate=120` (or any rate from 20 to 240, 0 for the display's, or a driver's frame cap under it) runs the game above 60 fps
   at its normal speed; `--display_frame_sync=true` starts frames on the
   display's refresh when the frame rate divides it, for even frames on a fixed refresh display.

## The launcher

[launcher/](../launcher) is a WPF app (.NET 8) that grew out of 3on3NHL-recomp's launcher and now has
a look of its own: an arena at night, the ball on fire. It verifies the copy (title `584111EC`
and the `default.xex` hash), unpacks it, finds or installs the build tools, runs ReXGlue's
codegen and the compile from the release's `buildkit/`, installs `nbajam.exe` next to itself,
and offers Play, a mod picker that adds PS3 mods from their downloads (Add a mod, or a drop on the
window; `ModImport.cs` runs `tools/mod_import.py`, which `ModTools.cs` first downloads with Python
(the mod tools repository's latest release, and python.org's embeddable build), video reset,
rebuild and a problem report. `--prepare --game=<path>` and `--play` run it without a window (for
RecompLauncher, [recomplauncher.json](../recomplauncher.json)); `--add-mod <zip or pkgs>` adds a
mod the same way. `NBAJAM_LAUNCHER_SCREEN=modimport` shows the Mods window mid-import.

- Build it: `dotnet build launcher -c Release` (needs the .NET 8 SDK or newer).
- Its look: `launcher/App.xaml` (palette, fonts, buttons) and `launcher/MainWindow.xaml`.
  `NBAJAM_LAUNCHER_SHOT=shot.png` saves the window as a picture and closes it;
  `NBAJAM_LAUNCHER_SCREEN=mods`, `=build` or `=install` shows that screen or dialog first. The icon is drawn by
  `python tools/make_icon.py`.
- A release: `pwsh tools/make_release.ps1 -Zip` writes `out/release` and a zip: the launcher,
  the build kit (this repository's sources and the patched SDK), the player's README and the
  licences; no mod tools and no Python, which Add a mod downloads. It refuses to package game files (`.xex`, `.ast`, `.viv`, ...),
  a built `nbajam.exe` or recompiled code, and refuses uncommitted changes (`-AllowDirty` to
  test). It also checks the launcher's title ID and `default.xex` hash against
  [game.lock.toml](../game.lock.toml), and stamps the GitHub repository (`-GitHubRepo owner/name`, or the
  `origin` remote's) into the launcher's update check and `recomplauncher.json`. Release notes go
  in [docs/releases/](releases). Third-party notices: [THIRD_PARTY.md](../THIRD_PARTY.md).
- Updates (`launcher/Updater.cs`): the launcher installs the newest full GitHub release (not a
  pre-release) from its `*-windows-x64.zip` asset, so publish each release with
  `make_release.ps1 -Zip`'s zip attached under that name and its tag `v<version>` matching
  `buildkit/kit.json`'s version, or the launcher refuses it. The download is checked against
  the asset's SHA-256 that GitHub lists, unpacked into `.update\` next to the launcher, and
  each top-level item the zip holds is swapped in by renaming (the old ones go to
  `.update\old`, put back if a move fails); `game\`, `nbajam.exe`, `nbajam.toml`, `launcher.json`,
  `logs\` and the player's mods are never touched. The new launcher deletes `.update\` and
  offers the rebuild. Under RecompLauncher the launcher neither checks nor updates.
- Test a release: `pwsh tools/launcher_smoke.ps1 -Release <copy of out\release> -Game <package>`
  drives the window through UI Automation (no mouse taken over): Build game, the Mods dialog,
  TIP OFF, and checks that `nbajam.exe` starts and keeps running.
  `NBAJAM_LAUNCHER_PRETEND_NO_TOOLS=1` makes the launcher act as if the Build Tools were missing,
  for the setup card, the install dialog and `--prepare`'s refusal.
  `NBAJAM_LAUNCHER_PRETEND_MISSING="C++ CMake tools for Windows;Windows 11 SDK"` makes it act as
  if this PC's Build Tools lacked those parts; add
  `NBAJAM_LAUNCHER_PRETEND_FOUND="Visual Studio Community 2026;18.1"` to have them on another
  product (a version below 18 is one too old to build with). With `NBAJAM_LAUNCHER_SHOT=<png>`
  and `NBAJAM_LAUNCHER_SCREEN=install`, that shows what the card and the install prompt say.
- Publish a release: bump `<Version>` in `launcher/NbaJamLauncher.csproj`, add the version to
  `patch_notes.txt`, its notes as `docs/releases/<version>.md` and a line under M9 in
  [ROADMAP.md](../ROADMAP.md). Build from a clean worktree at the commit to ship
  (`make_release.ps1 -Zip` refuses uncommitted changes), run the smoke test on a copy of
  `out\release`, push the commit, tag it `v<version>` and push the tag, then
  `gh release create v<version> out\nbajam-ofe-plus-<version>-windows-x64.zip --verify-tag
  --notes-file docs/releases/<version>.md`. (`gh release create --target <commit>` is refused
  with HTTP 422: tag first.)
  `NBAJAM_LAUNCHER_TOOLS_ROOT=E:\BuildToolsTest` tests the real install on a PC that has the
  tools: only a Build Tools copy under that folder counts, and the install puts a new one there
  (remove it afterwards in the Visual Studio Installer).
- RecompLauncher: [recomplauncher.json](../recomplauncher.json) follows its
  [developer guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/DEVELOPERS.md).
  Easy Setup runs `--prepare --game=<copy>` (with `--accept-vs-license` when the player ticks
  the Build Tools), and Play runs `--play --user_data_root={data}`. While it runs us,
  `RECOMPLAUNCHER_DATA` is set: the build tree goes in `{data}\cache\build`, and the game keeps
  its saves, achievements and shader cache in `{data}` even when started some other way. To
  test, add the release folder as a local build in its Developer tools, or drive it through
  its test control (`RECOMPLAUNCHER_TEST_CONTROL`, see its `docs/TEST-CONTROL.md`).
  Its achievements (Recomp Achievements) come over the pipe it names in `RL_SESSION`:
  `src/nbajam_recomp_achievements.cpp` sends the list, earlier unlocks and each new unlock
  through `thirdparty/rl-achievements`, and the game page's Developer tools show them in the
  Channel Log as they arrive. A copied Road Trip save in `{data}` (from `mods\test_rt`, say)
  makes the game write If You Wanna Be a Baller and Bronzed Out a few seconds after it starts,
  the quickest real unlock to test with. `--input_script`, `--input_inbox` or a mod make the
  session's unlocks Casual there.

## Scripted input (testing)

Up to four controllers can be driven by text commands instead of a person, with no need for
the game window to have focus. The commands (`press a`, `hold rb`, `stick left 1 0`,
`trigger right 1`, `wait 500`, `waitscreen mainmenu`, `player 2`, `unplug`,
`repeat 3 press down`, `log …`) are listed in
[src/nbajam_input_script.h](../src/nbajam_input_script.h).

- At boot: `nbajam.exe --input_script=tests\input\jam_now_setup.txt` runs a file. That one
  goes from launch to the start of a JAM NOW match; `tests\input\to_main_menu.txt` stops at
  the main menu and `tests\input\four_players.txt` sets up a match for four players.
- Scripts wait for the game's own screens rather than fixed times: `waitscreen mainmenu`, or
  `until menus/mainmenu press start a` to repeat a command until a screen shows. The log names
  each screen as it comes up (`screen: GameSetup/SideSelect (10)`).
- Live: start with `--input_inbox=true`, then send commands as you go:
  `tools\input.ps1 "press a" "wait 2000"` or `tools\input.ps1 -File <script>`.

A scripted controller only appears once a command uses it, so normal play is unchanged.

## Reading the game (Ghidra)

```
tools\xex_dump\build.cmd
tools\xex_dump\xex_dump.exe game\extracted\default.xex out\default.pe
python tools\make_symbols.py
tools\ghidra\make_project.cmd
```

This makes `out\ghidra\nbajam.gpr` (Ghidra 12.1.4, stock): the decrypted image split into its
sections, every function the recompiler knows, and the import thunks named. Run
`make_symbols.py` after a codegen so the list matches.

Claude Code can read that project too, through a
[pyghidra-mcp](https://github.com/clearbluejar/pyghidra-mcp) server on `127.0.0.1:8733` (the
`ghidra` MCP server, set up on the maintainer's machine, not in this repo). It holds the project
open, so stop it before you open `nbajam.gpr` in Ghidra or run `make_project.cmd` again.
The plugins this repo uses (clangd and Pyright language servers, Context7) are enabled in
`.claude/settings.json`.

## Tools

| Tool | What it does |
|---|---|
| `tools/stfs_extract.py` | Lists or extracts an Xbox 360 STFS package (LIVE / PIRS / CON) |
| `tools/xex_info.py` | Prints an XEX2's headers: addresses, format, XDK libraries, imports |
| `tools/xex_dump/` | Writes the decrypted, decompressed memory image of an XEX (`out/default.pe`), using ReXGlue's own AES and LZX |
| `tools/ppc_dis.py` | Disassembles `out/default.pe` at an address, with the `.pdata` function around it; `--xref` lists code that builds an address (needs `capstone`) |
| `tools/find_missed_funcs.py` | Finds functions the recompiler merged into others (code pointers in data or built in code that land mid-function), as TOML for `nbajam_functions.toml`; `--check` re-sizes the listed ones |
| `tools/import_audit.py` | Lists the game's imports and whether the ReXGlue runtime implements, stubs or lacks each (`--md` for a table) |
| `tools/make_symbols.py` | Writes `out/symbols.txt`: recompiled function starts and named import thunks |
| `tools/input.ps1` | Sends scripted controller input to a game started with `--input_inbox=true` and waits until it has run (see below) |
| `tools/screen_capture.ps1` | Captures the game's window (only it, even when covered) to PNGs every N ms, optionally launching the game first (for the boot movie and other quick screens); half size unless `-FullSize` |
| `tools/bench.ps1` | Plays a scripted 75-second JAM NOW match (`tests/input/bench_match.txt`) with any flags and prints its `[perf]` lines and CPU load, for comparing settings or builds; `-Shots` also captures the window |
| `tools/audio_meter.ps1` | Prints the peak level and clipped samples per 200 ms of the game's own audio (`-Game`, process loopback) or of everything the PC plays; `-Wav` saves it |
| `tools/bgfa.py` | Lists, extracts, checks and rebuilds the game's `.ast` archives (`rebuild ARCHIVE DIR -o OUT` puts changed entries back, compressed as before: zlib, or RefPack for `attribdb_big.ast`'s two entries) |
| `tools/refpack.py` | EA's RefPack (QFS) compression, for `bgfa.py`: `d IN OUT` decompresses, `c IN OUT` compresses |
| `tools/xenos_tex.py` | Xbox 360 textures (XPR2): `export` to PNG, `import` a PNG back laid out like the original (DXT1/3/5 or ARGB8, mips made), `info`; given an archive, `info` and `export` list and write its textures under the names a mod's `textures/` folder replaces them by (`--only NAME`); `dds` turns a PNG into a DDS for that folder; also converts PS3 textures for `mod_import.py`. How to change a texture: [the mod tools guide](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools#readme) |
| `tools/tdb.py` | Reads and writes EA's TDB databases: `bounce.db` (teams, players, ratings, the Jam Store, Road Trip) and `eng_us.db` (the game's text). `dump`, `find`, `get`, `set`, `add`, `export`/`import` as CSV, `diff` (what a mod changed: records by number, strings by id), `sort`, `check`. How to use it: [the mod tools guide](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools#readme) |
| `tools/attribdb.py` | Reads and edits the attribute database (`data/xenon/bigs/attribdb_big.ast`, EA's AttribSys vault): each player's body, head, jersey cut, shoes and uniform textures, materials, arenas, HUD and lighting. `classes`, `fields`, `list`, `get --follow`, `set`, `export`/`import` as CSV, `diff` (what a mod changed), `check`, `hash`. Format and findings: [docs/MODS.md](MODS.md#eas-attribute-database-toolsattribdbpy); how to use it: [the mod tools guide](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools#readme) |
| `tools/mod_import.py` | Converts a PS3 mod (its downloaded `.zip` or `.pkg` files) into a mod folder for this version, and adds an NBA Jam OFE+ mod's zip or folder as it is (through `mod_pack.py`); the launcher's Add a mod and `--add-mod` run it |
| `tools/ps3_pkg.py` | Lists or extracts retail PS3 `.pkg` files (no RPCS3), also from inside a `.zip` |
| `tools/mod_check.py` | Checks a mod folder before playing it: `mod.toml` and its `base`, archives, databases and XML that must read, texture files named after no texture (a misspelling replaces nothing in game) or in a format the game doesn't take; notes files that are new rather than replacing the game's, or the same as it; ends with what the mod changes in the databases (records, strings, looks values) against its base or the game. Its layer and texture index helpers serve `mod_player.py` and `mod_find.py` |
| `tools/mod_player.py` | One player across the three databases: `list` (players, team, looks key), `show` (his record, his looks and every texture he wears, who else shares them), `export` (his textures as PNGs named for a mod's `textures/`); `--mod` reads a mod through its layers |
| `tools/mod_find.py` | Finds a word in textures (by their `textures/` names, with size and archive), the attribute database's entries, `bounce.db`'s records, the game's text and its file paths; `--mod` reads a mod through its layers |
| `tools/mod_commentary.py` | Makes the commentary say a mod's names: a namesake (Anthony Davis, on Baron Davis's clips) gets a new `SpeechID` whose `graffitiruntime.xml` table holds only the takes that say the last name, and a team on another team's clips gets the city takes of one and the nickname takes of the other (the Charlotte Hornets: the Bobcats' "Charlotte", New Orleans' "Hornets"). `check MOD` says what changes, `write MOD` does it; `mod_import.py` runs it on each PS3 mod. What each clip says is in `tools/commentary_clips.tsv`. johnz1 had the idea |
| `tools/mod_pack.py` | Shares a mod: checks it (`mod_check.py`) and zips it as one folder, without files the same as the game's or its base's. `install()` adds such a zip (or any zip or folder holding a mod) to a mods folder safely; `mod_import.py`, and so the launcher's Add a mod, hands NBA Jam OFE+ mods to it and converts only PS3 ones |
| `tools/sync_mod_tools.ps1` | Copies the mod tools as committed (the game's release ships none: the launcher's Add a mod downloads that repository's latest release) into a checkout of [nbajam-ofe-plus-mod-tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools), which publishes them on their own for mod makers, with its README as the guide (`mods/README.md` here only says how to play mods), then runs `test_mod_tools.py` on the copies and stops if one fails; the script's header says how to cut a release there |
| `tools/test_mod_tools.py` | Tests the mod tools on your own game's files in a temporary player's folder (the tools, a link to the game, `mods`), running each as the launcher does: every archive and database writes back byte for byte, RefPack round trips, edits land and `diff` lists exactly them, textures export, and a mod goes through `mod_check`, `mod_pack` and Add a mod while unsafe zips are refused; `mod_player` and `mod_find` too. Under a minute; `--full` also imports the PS3 mods in `game/mod-downloads`, `--tools DIR` tests another copy, `-k NAME` one test |
| `tools/make_test_mod.py` | Makes a throwaway mod that changes what JAM NOW plays, from your extracted game: settings (`--onfire`: on fire after one basket; `--set GameClock_TimeLimit=2`) or another mode (`--mode fgm_rx_2v2`); `--roadtrip` changes every Road Trip challenge instead |
| `tools/button_prompts.py` | Lists the front-end movies the game patches for PlayStation prompts and what changes in each; `mod OUT_DIR` writes them as a mod folder for testing |
| `tools/make_release.ps1` | Assembles a release (launcher, build kit, README, licences) and refuses game files or recompiled code in it |
| `tools/make_icon.py` | Draws `launcher/launcher.ico` (needs Pillow) |
| `tools/make_discord_art.py` | Draws the Discord application's art in `docs/discord/`: the large logo and the online, Road Trip and mod badges, from the launcher icon's design (needs Pillow). What goes where: [docs/discord/README.md](discord/README.md) |
| `tools/make_discord_invite.py` | Draws `docs/discord/invite.png`, the 1024 x 576 banner on Discord invites (needs Pillow and NumPy) |
| `tools/buildtools_size.py` | What the launcher's Build Tools install costs (download and disk), resolved from Microsoft's package catalog without installing; `--add` compares one more component |
| `tools/ghidra/` | `make_project.cmd` and its scripts `SetupXexImage.java`, `ImportSymbols.java` |
