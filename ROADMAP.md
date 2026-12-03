# NBA JAM: On Fire Edition Recomp: Roadmap

Goal: a native Windows x64 build of NBA JAM: On Fire Edition (Xbox Live Arcade, 2011), made by static recompilation of the Xbox 360 executable, that plays the whole offline game at a locked 60 fps, renders sharper than the original, and has the PC features of our other ports: in-game video settings, achievements, controller-aware prompts, and a launcher that builds the game from the player's own copy.

Sizes are relative effort: **S** is days, **M** is weeks, **L** is one to two months, **XL** is several months. No dates.

**How this differs from switch-recomp.** On the Switch we had to write the lifter, the OS and the graphics layer ourselves (M1–M4 there are XL). Here the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) already gives us the PowerPC → C++ recompiler, the Xbox 360 kernel and XAM, and the Xenos GPU (Xenia-derived, D3D12/Vulkan), and the [3on3NHL-recomp](../3on3NHL-recomp) port already proved that pipeline on another EA XBLA game, with 14 SDK patches, online play and a launcher we can reuse. So the early milestones are S–M, and the real work is the game itself: its front end, its assets and what players want on PC.

---

## What the game is made of

Facts from the package as extracted into `game/extracted/` (`tools/stfs_extract.py`, `tools/xex_info.py`), and the first ReXGlue run.

| Piece | Size | What it means for us |
|---|---|---|
| `default.xex` | 4.7 MB file, 12.3 MB image (`0xC50000`) at `0x82000000`, entry `0x82246498` | The game. AES-encrypted, LZX-compressed (ReXGlue handles both). Linked 2011-08-16 as `nbajamzf.exe`. A third smaller than NHL's 18.4 MB image. |
| XDK and libraries | XDK **2.0.20500** | Much newer than NHL's 2.0.7776. Links `XAUDIO2` + `XAPOBA` + `XMCORE` (XMA), `D3D9` + `D3DX9` + `XGRAPHC`, `XNET`, `XONLINE`, `XPARTY`, `XHV2`, `XCAM`, `XMP`. |
| Imports | 627 (`xboxkrnl.exe` 391, `xam.xex` 236) | NHL had 573 (355 + 218). The difference (newer XAM, party, XHV2) is where ReXGlue may lack or stub exports. |
| `data/xenon/bigs`, `genbigs` | 212 `.ast` files, 429 MB | EA **`BGFA1.05`** bundles: players 178 MB, arenas 129 MB, front end 38 MB, HUD 18 MB, jersey font, attribute DB. Names are in the clear, entry data is compressed. **Not** NHL's BIG/RefPack, so NHL's `ea_big.py` does not carry over. |
| `data/xenon/fe/bounce` | ~150 files | The front end, built on EA's "Bounce" framework (screens for boot flow, play now, Road Trip, Jam Party, online, trial, extras), also in BGFA bundles. **Not** EA Apt like NHL, so NHL's ActionScript patcher (`ui_mod.py`) does not carry over. |
| `data/common/gamemode` | 174 XML mode files | Plain-text rules for every mode: Classic Campaign, Remix Tour (15, with boss battles), Road Trip challenges (121: 30 teams × bronze/silver/gold/platinum), 21, Domination, Smash, Elimination, tutorials, 17 online modes. Easy to read and to mod. |
| Audio | 69 mixer patches (`PTCH`), 29 `.mus` music banks, commentary sample banks, `aemsdata.ast` | EA's audio engine runs as recompiled game code on top of XAudio2 and XMA. |
| `data/common/fmv` | 4 `.vp6` videos, 8.9 MB | Only the EA SPORTS logo (HD, widescreen, PAL variants). VP6 is decoded in software by game code, so likely no host decoder needed (to confirm). |
| `data/xenon/boot` | `XPR2` textures | Loading screens at 1280x720 and 960x720. The game supports 16:9 and 4:3. |
| `ArcadeInfo.xml` | 12 achievements, 1 leaderboard | Same 12-achievement / 200G shape as NHL, so NHL's achievement system fits. |
| Trial mode | `screens/trial`, `fgm_std_2v2_trial.xml` | Needs the full-license mask at boot, as NHL does (`license_mask = 1`). |

**First ReXGlue run (2026-12-02):** `rexglue codegen` gets through Register, Scan, Discover, GapFill and Merge in 25 s and stops in Validate on **only 2 errors**, both a `b` into code that no function covers (`0x822AE5C8` from `0x822B2D74`, `0x825EE020` from `0x825EE0EC`). NHL needed about 60 hand-listed functions; we start far closer.

---

## Milestone overview

| # | Milestone | Size | Done when |
|---|---|---|---|
| M0 | Foundations | S | Toolchain, extraction, version lock, ReXGlue project. **Done.** |
| M1 | Recompiles and builds | S–M | Analysis passes, the generated C++ compiles and links into `nbajam.exe`. **Done.** |
| M2 | Boots | M | Reaches the EA SPORTS logo and the boot flow with no missing kernel/XAM export. **Done** (title screen). |
| M3 | Front end and rendering correct | M–L | Every menu renders and navigates, and a match renders correctly at 1x. **Done.** |
| M4 | Audio, video, input | M | Music, commentary, sound effects and the intro movie play; 4 controllers work. **Done.** |
| M5 | Fully playable offline | L | Every offline mode finishes, saves and unlocks persist, no known crash. **Done.** |
| M6 | Sharp and smooth | M–L | 2x–4x internal resolution, locked 60 fps, no shader stutter, light on CPU. |
| M7 | PC features | L | Settings in game, achievements, prompts, remapping, mods (list below). |
| M8 | Online play | M–L | Optional: online 2v2 and party modes through our own server. |
| M9 | Release | M | A launcher builds the game from the player's own package in a few clicks. |

M1 → M2 → M3 are in order. After the main menu renders, M4–M7 can run in parallel; M8 needs M5.

---

## M0: Foundations · S · done

- [x] Project folder `E:\Dev\nbajam-recomp`, `.gitignore` that keeps game files, generated code and logs out
- [x] `tools/stfs_extract.py`: list or extract any STFS package (LIVE/PIRS/CON), ported from NHL's launcher (`StfsPackage.cs`). 536 files, 886 MB extracted into `game/extracted/`
- [x] `tools/xex_info.py`: XEX2 headers (format, addresses, execution info, XDK static libraries, import libraries)
- [x] **Version lock** in `game.lock.toml`: title `584111EC`, media `224E5B81`, package version 2, SHA-256 of the package and of `default.xex`
- [x] ReXGlue project created with `rexglue init` (v0.10.0, the same patched SDK as NHL at `E:\Dev\rexglue-sdk`): `nbajam_manifest.toml`, `CMakeLists.txt`, `CMakePresets.json`, `src/main.cpp`, `src/nbajam_app.h`
- [x] First `rexglue codegen` run: 2 analysis errors (above)
- [x] `git init` (nothing committed yet)
- [x] **Ghidra project** `out/ghidra/nbajam.gpr` (done in M1, see there), for reading the game while we debug
- [ ] Note which of NHL's 14 ReXGlue patches are generic (all of them look it: resolves, waits, present queue, MSAA, overlay scale) and keep building one patched SDK for both ports

## M1: Recompiles and builds · S–M · done

ReXGlue does the recompiling; our job is to feed it what its analysis misses, in `nbajam_functions.toml`, as NHL does.

**Status (2026-12-02):** analysis passes; 52,346 functions recompile into 319 files (166 MB of C++) in about 30 s.

- [x] **The decrypted image** for analysis: `tools/xex_dump` (C++, built by `tools/xex_dump/build.cmd`) writes `out/default.pe`, the XEX's 12.9 MB memory image, using the ReXGlue runtime's own AES and LZX code so it decodes exactly as the recompiler does. 11 sections: `.rdata`, `.pdata` (34,629 entries), `.text` (9.6 MB at `0x82200000`), `.data`, `.tls`, `.XBMOVIE`, `.XEXID`, `.edata` (title images, not exports: no symbols), `.idata`, `.XBLD`, `.reloc`. No `.embsec_` sections, so NHL's overrun VMX routine has no counterpart here.
- [x] `tools/ppc_dis.py`: Capstone disassembly of the image with `.pdata` ownership (`--func` for a whole function). VMX128 shows as `.long`.
- [x] **Fixed the two unresolved branches** (`nbajam_functions.toml`): both are leaf functions with no `.pdata` entry, reached only by a tail branch from a this-adjusting thunk (`addi r3,r3,-N; b target`): a 0x30-byte array iterator at `0x822AE5C8` and a 0x14-byte tail call at `0x825EE020`. The same pattern NHL hit.
- [x] **Functions analysis merged without erroring** (they don't fail codegen, they crash at run time when called through a pointer): `tools/find_missed_funcs.py` lists code pointers in `.rdata`/`.data` that land inside a recompiled function, right after a `blr`/`b`/`bctr`, outside jump tables, with no branch in the function crossing them. 173 on the first pass, 1 more on the second (a thunk the jump-table filter hid), 0 after: **175 functions** listed, mostly 8-byte thunks and small leaf getters in vtables, the largest 0x168 bytes. Each is sized to the next known start and ends on a terminator.
- [x] **Ghidra** (12.1.4, from gc-tools; stock, no XEX loader needed): `tools/ghidra/make_project.cmd` loads `out/default.pe` raw at `0x82000000` as `PowerPC:BE:64:A2ALT-32addr`. Its pre-scripts split the image into the PE's sections with their permissions (`SetupXexImage.java`), then create every function the recompiler knows and name the import thunks (`ImportSymbols.java`, from `out/symbols.txt`). Ghidra's PE loader rejects the Xbox 360 machine type (`0x1F2`), hence the raw load. `tools/make_symbols.py` writes `out/symbols.txt` from the generated code: 52,479 function starts plus 301 import thunks named from their call sites (`__imp__XamGetExecutionId` and so on). Extra names go in `tools/names.txt`. VMX128 isn't decoded (stock Ghidra lacks it); those words stay undefined.
- [x] **`nbajam.exe` builds and links** (2026-12-02, Visual Studio 18 Build Tools, Clang 22.1.3, `build.cmd`): Release at `-O2` as NHL does, 164 steps in **132 s** at 10 jobs (16 threads, 32 GB, with Ghidra analysing alongside). `nbajam.exe` is 53 MB, next to `rexruntime.dll` and `rexgpu-xenos.dll`. The only link errors were two Xbox Live Vision camera exports the SDK doesn't build, `XUsbcamGetState` and `XUsbcamSetConfig`, the same two NHL stubs; `src/kernel_stubs.cpp` reports no camera. Every other one of the 627 imports resolves to something in the runtime, but resolving doesn't mean implemented: M2 checks which are stubs.
- [x] Recorded: 52,346 functions, 319 generated files (166 MB of C++), codegen about 30 s, build 132 s
- [ ] `-O3` vs `-O2`: compare once the game renders (NHL's scoreboard broke at `-O3`)

**Done when:** analysis has no errors and `nbajam.exe` links. **Reached 2026-12-02.**

## M2: Boots · M · done

**Status (2026-12-02):** the game boots to its title screen ("Press START") and renders it correctly at 3840x2160. Three runs: two crashes on calls into code the analysis had merged into other functions, then the title screen.

- [x] Runtime settings in `nbajam.toml`: `license_mask = 1`, `async_shader_compilation = false`, `gpu_allow_invalid_fetch_constants = true`. `readback_resolve` and `execute_unclipped_draw_vs_on_cpu` wait until M3 shows we need them
- [x] **Imports** (`tools/import_audit.py`; `--md` writes a table): the 627 import records are **307 functions** (two records each) and 13 variables. **260 implemented, 45 stubs, 2 ours, 0 missing.** The stubs are networking (`NetDll_XNet*`, `XnpLogonGetStatus`), system UI (`XamShow*UI`, including `XamShowAchievementsUI`, which NHL replaced), `Io*` device calls, SHA-384/512, `ObReferenceObject`, `RtlUpcaseUnicodeChar`. The XPARTY exports the game looks up by ordinal at run time all resolve. Booting to the title hit only `XeKeysConsolePrivateKeySign`, `IoDismountVolumeByFileHandle` and `XFileFsDeviceInformation`, all harmless
- [x] **More missed functions** (`nbajam_functions.toml`, now 392 entries), from an improved `tools/find_missed_funcs.py`:
  - Crash 1, `0x82B083E0`: a C++ static initializer called from the CRT's initializer list. The scan had taken the list for a switch table because several of its pointers land in one merged function. A run of pointers holding a known function start is now a table of functions: **165** more (static initializers, and forwarders to global objects: `lwz this; lwz vtable; bctr`)
  - Crash 2, `0x8248DBF8`: an allocator callback whose address is built in code (`lis`+`addi`), not stored in data. The scan now also reads `lis`+`addi`/`ori` pairs in `.text` that point into another function: **51** more
  - Sizes: M1's sizing stopped at any known start, but the analysis splits functions at branch targets, so 13 entries were cut short (the cause of the 4 "unresolved branch" warnings codegen had printed since M1). Sizes now grow over the function's own branches up to a `.pdata` start or a listed function; `--check` re-sizes the listed ones. Codegen has **no warnings** now; 52,806 functions
- [x] Game paths: `game/extracted` is found from the exe folder (`OnConfigurePaths`, as NHL); user data and the shader cache go to `Documents\nbajam`. The game first probes `UPDATE:` (title-update overrides) and a `cache:` utility drive; neither exists and both fail cleanly. `D:\databigs\xenon\boot.ast` is a path in the game that the retail package doesn't ship
- [x] **Game log** (`src/nbajam_guest_log.cpp`, `--guest_log=true`): the same EA logger as NHL, compiled to a bare `blr` at `sub_829B90A0` (1,358 call sites), restored with NHL's `guest_log`. It shows EA's online facades starting and **`AptTrace`**: the Bounce front end runs on EA's **Apt**, so NHL's Apt tools may carry over after all (M3)
- [x] Save data (`XContent`) and a signed-in profile: done in M3 (saves needed SDK patch 0016, see there)
- [ ] Crash workflow: debug and RelWithDebInfo presets, WinDbg on the recompiled functions, guest addresses in crash logs. The runtime's "call to unregistered function at 0x…" message has been enough so far; since SDK patch [0019](patches/rexglue/README.md) an unhandled guest access violation also logs the guest `lr`, and `tools/ppc_dis.py <lr>` shows the faulting code (how the Domination crash in M3 was found)
- [x] The EA SPORTS intro movie: plays (checked in M4). `--log_noisy=true --log_level=trace` logs every file open

**Done when:** the EA SPORTS logo shows and the boot flow reaches its first Bounce screen. **Title screen reached 2026-12-02**; the movie confirmed in M4.

## M3: Front end and rendering correct · M–L · done

Graphics run on ReXGlue's Xenos GPU (from Xenia), so this is about the game's use of it, not about writing a GPU layer.

**Status (2026-12-02):** first pass done by driving the game with the keyboard (`mnk_mode = true`, now on by default): everything tried renders and responds at 1x, and saves now carry over between sessions. A full match now plays to the end, driven by scripted input (below). Every menu reachable offline has been walked, and 4:3 works. The close look at in-game effects (On Fire) and the GPU-side checks came last.

**Done (2026-12-02).** Every offline menu renders and responds, a full match renders right at 1x (On Fire included), and the GPU-side checks found nothing to fix at 1x. Two things move on: the pause menu's Achievements to M7, and a D3D12 device removal at 2x and 3x (found while checking EDRAM costs) to M6

- [x] **Scripted input** (`src/nbajam_input_script.cpp`): an input driver of our own, added to the runtime's input system at setup, that drives up to 4 controllers from text commands (`press a`, `hold rb`, `stick left 1 0`, `trigger right 1`, `wait 500`, `player 2`, `repeat 3 press down`). `--input_script=<file>` runs a file at boot; `--input_inbox=true` runs commands written to `input_inbox.txt` next to the exe, which `tools/input.ps1` does and then waits until they've run. The window doesn't need focus. A press is held until the game has read the pad at least twice (and 100 ms), so presses aren't lost while the game is loading. Like a real pad, the driver also sends button events (VK_PAD key down/up), which `XamInputGetKeystrokeEx` hands to the front end. A scripted controller appears only once a command uses it, and idles for 0.5 s first: a button already down when a pad appears reads as held, not pressed. `tests/input/jam_now_setup.txt` goes from launch to the start of a JAM NOW match. **Waits for screens** (2026-12-02, `src/nbajam_screens.cpp`): the front end's script tells the game each screen it shows (`NotifyScreenChange`, `sub_8299EA00`, with the screen's number and path); a hook logs it (`screen: GameSetup/SideSelect (10)`) and `waitscreen <name>` / `until <name> <command>` wait on it, so the scripts no longer depend on load times. The title screen still takes a few seconds after it shows before START counts, hence `until menus/mainmenu press start a`. The match itself doesn't announce itself; its loading screen (`Loading/Loading`) and the pause menu (`Menus/PauseMenu`) do. `jam_now_setup.txt` now reaches Privileges in about 35 s (was about 50), and `four_players.txt` sets up a 4-player match

- [x] Boot flow, press start, profile sign-in, main menu, Play Now, team select, settings: each renders and responds. Seen working: legal screens, Press START, the autosave notice (shown at every start, with the autosave icon), main menu with the JAMnet panel ("needs a connection to the EA Servers"), Select Sides (a connected DualSense shows as Player 2), Choose Teams (logos, player photos, ratings), Privileges, Help and Options, Settings (Audio, Gameplay), Road Trip (map, divisions, opponent division, quit prompt), How to Play, the pause menu, JAM Central's challenge list, Exit Game back to Select Sides
- [x] **The rest of the main menu** (2026-12-02, scripted, captured from the game window): Online Arena, Xbox LIVE Party Session, Leaderboards, Share the Shove (X) and My Jam Online's Terms and Conditions and My Online Profile each show "You must be signed in to Xbox LIVE and the EA servers" and go back; Help and Options: Controls (three tabs), Jam Trax (track list, X previews a track and it plays), Profile Management (User on Dummy HDD; Change Device asks to confirm, then picks the only device), Credits (scrolls, with the team's photo-head players); Hit the Showers (Exit Game) quits cleanly. Achievements (an icon) and Downloadable Content (Y) do nothing: they open system UI the SDK stubs (`XamShowAchievementsUI`, `XamShowMarketplaceUI`), for M7. **Fixed on the way:** Online Arena then Party Session brought up "Disc Read Error" and OK quit the game: SDK patch [0017](patches/rexglue/README.md) (an enumerator taken for an event released a file the menu was reading). **Road Trip** (2026-12-02): hub, division map, opponent division, each team's medal row (bronze Classic 2v2 open, the rest "Challenge Locked", X shows the challenge), the quit prompt
- [x] **Remix modes: not reachable offline in this game.** JAM NOW has no mode choice, the Road Trip hub's tabs are only Road Trip and Online Arena, and all 121 Road Trip challenges (`rc_*`) are Classic 2v2 with changed scoring. Domination, Smash, 21, Elimination and Remix 2v2 have online modes (`fgm_online_*`, `onl_*`), and the Remix Campaign and boss modes look like leftovers from NBA JAM (2010): their data and strings are there but no screen leads to them. To look at them anyway, a throwaway mod can lay a Remix mode file over `fgm_std_2v2.xml` so that JAM NOW starts it (`python tools/make_test_mod.py remix --mode fgm_rx_2v2`) (2026-12-02): **Remix 2v2** plays (power-ups seen: a player tinted cyan with a smoke trail, another all white; to compare with the real game) and **Backboard Smash** plays; **Domination 2v2** and **a Boss game** (both court type 1) stop at the start with a null read in the scene-graph code that links a model's nodes to its influences (`sub_8264C7E0`: it looks each node up in a list that is empty here, with no bounds check); **21** stops earlier, at team select, which can't lay out 1-player teams. Not taken further: JAM NOW isn't how these modes start, so the crashes may be the shortcut's, not the port's. SDK patch [0019](patches/rexglue/README.md) now logs the guest `lr` with such crashes, which is how this one was found
- [x] **Saves carry over** (SDK patch [0016](patches/rexglue/README.md)): every start used to show a new game and write a fresh `PROGRESS <timestamp>` / `REAL_AI <timestamp>` pair. The game finds its saves with `XamContentAggregateCreateEnumerator(xuid, …)`, resolved by ordinal at run time (`sub_8254C488`: ordinals 624 delete, 625 create, 633 aggregate enumerate, all `*Internal`) and called from `sub_8254C8E8`, then reads them through `XMsgInProcessCall` to XAM app 0xFE, message 0x2000E (`sub_8254CBB0`). The SDK read every system-call argument as the low 32 bits of its register, so the XUID `B13EBABEBABEBABE` arrived as `BABEBABE` and no saves were found. The patch reads 64-bit arguments whole and keeps 32-bit ones (pointers included) to the low word. Checked: difficulty changed to Medium survives a restart. Leads from [openjam](https://github.com/gtteancum/openjam), an earlier port of this game on the same SDK (no licence: read for findings only, no code taken)
- [x] JAM Central (the pause menu's JAM Challenge Progress, screen `JamProfile/JamProfile`): the challenge icons are plain black circles because that is the game's own art for a medal not yet earned. The screen's archive (`fe/bounce/screens/jamprofile/jamprofile.ast`, decoded with `tools/bgfa.py` and `tools/xenos_tex.py`) has it as a 60x60 black disc with a soft shadow, next to the bronze, silver, gold, platinum and diamond medals; the header's small medals draw right. Same with `readback_resolve = full`, so not a missing readback
- [x] End of the 1st quarter: the 5 s of black seen earlier didn't come back. In the scripted match (captured at 1 s) the quarter ends at 0:00, a two-second Mavericks/Heat wipe plays, and the 2nd quarter starts. Not seen again since
- [x] Achievements in the pause menu does nothing: it opens the system UI (`XamShowAchievementsUI`, a stub). Moved to M7, whose achievements list replaces it
- [x] Bounce front end: find how it draws text (NHL's text, scoreboard and team colours were GPU resolves read back by the CPU, which is what `readback_resolve = "full"` and patches 0008/0011/0014 are for). **Not through the CPU here:** everything has run with the SDK's default `readback_resolve = none`, so the CPU never gets a resolve's result, and all text renders: menus, the HUD's name plates, the scoreboard and shot clocks, stats, JAM Central. `full` changes nothing seen. Whether the game reads any resolve back at all (the SDK doesn't log it) matters for upscaling, so it is checked in M6
- [x] In-game: courts, crowd, players (photo heads on 3D bodies), ball trails, the On Fire effects, HUD, replays. Seen right so far (Heat v Mavericks, through halftime into the 3rd): court and reflections, crowd, photo heads, HUD name plates and scoreboard, arena video boards and shot clocks, score banner, mascot and cheerleaders, halftime stats with replays, substitutions. 60 fps, GPU 10% busy at 1x. **A full match to the final buzzer** (2026-12-02, scripted: Mavericks v Heat, 4 x 2 min, player 1 idle, the CPU playing the other three): every quarter, halftime stats and substitutions, the final buzzer, Match Rewards (participation award, coins, level progress), final stats, Game Completed, and Continue back to Select Sides, with no warnings in the log beyond the empty `UPDATE:` drive. **On Fire seen** in a second scripted match (2026-12-02, 4 x 3 min): a player went On Fire, seen on screen by hand. **On Fire looked at closely** (2026-12-02) with a test mod that sets fire after one basket (`python tools/make_test_mod.py onfire --onfire`, then `--mod=test_onfire`), captured every second through a first quarter: James caught fire with the Heat's first basket and everything renders: his HUD name plate burns, flames on his hands and feet, burning footprints and puffs of flame on the floor, the net burning after his basket, the ball and his dunks trailing fire. The announcer's call is in the clips for M4's listening check
- [x] EDRAM and MSAA switches (NHL needed `execute_unclipped_draw_vs_on_cpu` to stop whole-EDRAM copies). **Not needed at 1x** (2026-12-02, the same scripted match, `[perf]` lines over 30 s of play): 10% GPU busy and 1.7 ms of GPU time a frame with it off or on, 60 fps either way. At 2x and 3x it can't be measured yet: **the D3D12 device is removed** (`0x887A0001 INVALID_CALL`, the game closes) about a second into the match's loading screen, with or without it. Menus run at 2x and 3x (3-5% GPU). For M6
- [x] RenderDoc captures and ReXGlue's GPU traces for every wrong-looking screen: none needed, nothing looks wrong at 1x. The 2x/3x device removal is M6's
- [x] **4:3** (2026-12-02): `--video_mode_width=1024 --video_mode_height=768` (or 640x480). The game was always told the screen is widescreen, 4:3 included, until SDK patch [0018](patches/rexglue/README.md). Now it plays the 4:3 intro movie (`EASbrand_eng_HD.vp6`), renders at 960x720, pillarboxed in the window, and its 4:3 layouts are right: legal screen, title, main menu, Select Sides, Choose Teams, Privileges, the match-up loading screen and the in-game HUD. The boot loading screen stays the 1280x720 one in 4:3 too, which is the game's own doing: the function that names it (`0x822A6BE0`) returns that name every time

**Done when:** every menu renders and a full 2v2 match renders correctly at 1x.

## M4: Audio, video, input · M · done

**Status (2026-12-02): done.** The intro movie plays clean with its sound, a match's music, crowd, effects and commentary sound right and in time, and four controllers play, with rumble and hot-plug. Two tools for checking what can't be caught by hand: `tools/screen_capture.ps1` (the game's window to PNGs every N ms, nothing else on the screen) and `tools/audio_meter.ps1` (peak level and clipped samples per 200 ms; `-Game` hears only nbajam.exe through process loopback, `-Wav` saves it). Scripts now wait for the game's own screens (`waitscreen`, `until`; the front end announces each one, logged as `screen: Menus/MainMenu`), and `tools/make_test_mod.py` makes throwaway mods that change what JAM NOW plays. Four players, real-pad hot-plug and rumble, and the On Fire look are done; what's left is listening to the commentary.

- [x] XAudio2 and XMA through ReXGlue (FFmpeg); NHL used the older XAudio, so check XAudio2's voices, submixes and the `XAPOBA` effects the game links. So far: the game registers one render client with the runtime at boot (callback `sub_8257FF90`, 8 queued frames), output goes to the default device at 48 kHz stereo, and the title screen music plays from about 6 s after launch, steady at about −15 dBFS. **Through a whole match** (`tools/audio_meter.ps1` at 1 s, 2026-12-02) there is sound every second, with no gaps: first half peaks −6 to −9 dBFS, halftime stats music a steady −13.7. **No clipping:** the full-scale (−0.1 dBFS) peaks seen from the 2nd half on were other audio on the PC, which the first meter heard too; with the game closed it read the same. Measured again with `-Game` (the game's audio only) through a whole match and the start of the next (2026-12-02): not one sample at full scale, loudest seconds −0.5 to −4.5 dBFS, medians −7 to −12, the 2nd half like the 1st. The SDK folds the game's 5.1 mix to stereo as (L + 0.707·C + 0.707·Ls) × 0.586 and clamps to ±1, so a clamp would show up as full-scale samples; none did. Checked by ear since (see the next item)
- [x] EA audio: mixer patches, music banks, crowd, and **commentary** (Tim Kitzrow), which is the game's personality and must line up with play. **Measured** (2026-12-02, the On Fire match's first quarter, game audio only): sound in every one of 141 seconds, peaks −0.6 to −13.6 dBFS, no clipped samples, no dropouts. **Checked by ear** (2026-12-02): commentary, crowd, effects and the On Fire call all sound right and in time with play. Recorded with `tools/audio_meter.ps1 -Game -Wav`; clips of the whole quarter, James catching fire and his flaming dunks were listened to
- [x] **The VP6 intro movie plays**, clean, with its sound. About 0.5 s after launch the game shows its boot loading screen for a moment, then opens `D:\data\common\fmv\EASbrand_eng_HD_W.vp6` (the HD widescreen one of the four; an EA `MVhd` container: 1280x720, 109 frames at 30 fps = 3.6 s, VP6 video in `MV0K`/`MV0F` chunks, audio in `SCHl`/`SCDl`). It reads it in 64 KB blocks over 3.9 s, i.e. real time, and the whole EA SPORTS logo animation shows at 100 ms captures with no green blocks and sharp edges: the game's own decoder, no host decoder. openjam's macroblock-row corruption doesn't happen here, most likely because our SDK carries NHL's patch 0002 (`vpkuwus`/`vpkuhus` aliasing). The movie's sound plays for 2.6 s from 1.5 s after launch with the same level pattern on every run (decoded, not noise). Not checked by ear yet
- [x] Up to 4 local controllers (XInput and SDL gamepads), hot-plug, vibration. **Four players** (2026-12-02, `tests/input/four_players.txt`, four scripted pads): all four join Select Sides (P1 to P4), pick teams and players, play with their own HUD colours and rings, and the game asks each pad for rumble (233 requests in a minute, 0x9999 pulses for shoves and dunks). The SDK passes rumble to every real pad on that player (SDL `SDL_RumbleGamepad`, XInput) and handles SDL pads coming and going. **A real pad** (2026-12-02, DualSense over SDL, by hand): rumble in play, pulled out and back in twice mid-match, and control and rumble came back each time. **Disconnects:** unplugging player 2 (the script's `unplug`) pauses the match with "Please Reconnect Controller 2", plugging it back clears it, and Resume Game carries on. Player 1 never shows that: the keyboard (`mnk_mode`) is always part of controller 1, so pulling player 1's pad leaves it connected. **An Xbox pad** (2026-12-02, an Xbox One controller, by hand): with `--input_backend=xinput` it is player 1 (XInput slot 0), moves and plays (stick, turbo, shoot, pass, START and the pause menu), rumbles in play (the game's first request, `FFFF FFFF`, came 33 s after the match began loading), and comes back after being unplugged mid-match; with the default SDL backend SDL finds it ("Xbox One Controller", connection order 0) and it plays and rumbles the same
- [x] Keyboard for player 1: `mnk_mode = true` in `nbajam.toml` (Return START, Space A, Backspace B, L X, P Y, WASD stick); it shares controller 1 with the first pad

**Done when:** a full match with 4 controllers has music, commentary and sound effects, and the intro movie plays.

## M5: Fully playable offline · L · done

On Fire Edition's offline game is JAM NOW (2v2), Road Trip and JAM Central. Classic Campaign, Remix Tour (and its boss battles), 1v1 and the Remix modes have data files but no screen offline (see M3); the Remix modes and Jam Party (`jp_gameinfo`, `jp_gamesettings`: the Xbox LIVE Party Session's screens) are online play, M8.

- [x] JAM NOW 2v2, with the CPU or up to four local players: see M3 and M4
- [x] **Road Trip** (2026-12-02): all 30 bronze challenges, one per CPU team in all six divisions, played to the end with no crash (a test mod with one 1-minute period, `make_test_mod.py rt --roadtrip ...`; 30 different opponents and arenas, 11 won, 19 lost). A win gives the medal, opens that team's silver ("NEW") and moves the division (Pacific 3/5) and Road Trip (9%) totals; coins and levels add up from match to match; all of it survives a restart. Silver, gold and platinum run the same engine with different numbers in their `rc_*.xml`, so they aren't played one by one; the final (`rc_stickman`) needs the tiers above.
- [x] Tutorials: this edition's are How to Play's 33 pages (all render, paging wraps); the `fgm_tutorial_*` modes have no screen
- [x] Extras and credits: see M3. **JAM Central** (2026-12-02): profile, JAM Challenges (17 of 25 bronze badges earned by the Road Trip run, each with its progress) and JAM Store
- [x] **Saves and unlocks** (2026-12-02): settings (difficulty, Tag mode), Road Trip medals, coins, levels and badges survive a restart. Players unlock by buying them in the JAM Store with coins: buying Dominique Wilkins (1000) marks him Owned, takes the coins (9675 → 8675) and raises Unlocked Players (34% → 36%), and he is still owned after a restart
- [x] **Soak test** (2026-12-02, window minimized, where the game keeps 60 fps): 14 full-length Road Trip matches back to back (4 × 2 minutes with halftime, about 7 minutes each, 100 minutes), then 30 minutes on the title screen, with no crash. Private memory rises over the first five matches (1,294 → 1,990 MB) and then stays flat (1,985–1,991 MB through match 14); idle holds 1,278 MB. Handles creep about 2 a match (1,302 → 1,336), small enough to leave. The title screen plays no attract demo: it stays on the title. Most matches have 80–170 ms stalls (about 58.4 fps over a 5-second window; the title holds 60): see M6, shader cache.

**Done when:** every offline mode this edition has plays through to its end and nothing known crashes.

Not checked, none blocking: silver, gold, platinum and the final (`rc_stickman`, after the tiers above) played through; whether the match-up screen takes button codes (the JAM Store is how this edition unlocks players); the `highscores`, `highlights` and trial sell screens, never reached; `fgm_std_beastieboys` and `fgm_std_2v2_unlimited`, with no menu entry found; whether the handle creep levels off over a longer run.

## M6: Sharp and smooth · M–L

Most of this is NHL's SDK work, applied and then checked against this game.

- [x] Internal resolution 2x and 3x (patches 0004, 0008–0010), with correct text and HUD. **Device removal fixed** (2026-12-02, SDK patch [0020](patches/rexglue/README.md)): at 2x and 3x the D3D12 device was removed (`0x887A0001 INVALID_CALL`) about a second into a match's loading screen. The debug layer (`--d3d12_debug=true`, needs Windows' optional Graphics Tools feature) named the call: loading a resolution-scaled texture's mips copied a 2-row mip into a 1-row one (`CopyTextureRegion` past the subresource's edge), which fails the command list's `Close`. Now a scripted match plays at both (75 s of play, then the pause menu), 60 fps throughout: **2x** 18% GPU busy, 2.9-3.0 ms a frame; **3x** 31%, 5.1 ms (`[perf]`, RTX 4080, `execute_unclipped_draw_vs_on_cpu` at its default). The 1x match was 10%, 1.7 ms. **Checked by eye** (2026-12-02): the same path (title, main menu, team select, Privileges, loading, two points in a match, pause) captured at full window size (3840x2160, `tools/screen_capture.ps1 -FullSize`) at 1x, 2x and 3x. Static menus differ from 1x only at edges (mean difference under 3 levels of 255 after scaling down), nothing is missing, moved or clipped, and the HUD (score bug, name bars, prompts) has no seams or offsets. The 3D scene sharpens with scale as it should (edge strength in the crowd 3.6 / 5.2 / 7.2); 2D art (HUD, menus, fonts) is texture-limited, so it looks the same at every scale. Sharper UI needs higher-resolution textures, which is mod work (M7). Not yet looked at closely at 2x/3x: On Fire effects and the other modes' screens; those come up in M5's play-through
- [x] Find whether the game reads any resolve back on the CPU (M3: nothing needs it at 1x); if not, `readback_resolve = none` stays and NHL's readback patches don't matter here. **It doesn't** (2026-12-02, SDK patch [0021](patches/rexglue/README.md), `--log_resolve_reads=true`): with `readback_resolve = full` every resolve result stays inaccessible to the CPU until first touched (0011's on-demand readback), and the patch logs each one something on the CPU reads or writes. Scripted runs: menus and 75 s of a match at 1x and at 3x (36,000 resolves each), then at 3x a whole 2 x 2-minute match with On Fire after one basket (`--mod=test_rbfull`: halftime, Match Rewards, Game Stats, the end-of-game menu) and a second whole match: over 320,000 resolves, about 13 a frame, **none touched by the CPU** and none had to be copied at once. So `none` stays: the CPU never needs a resolve's result here, and upscaling has no readback to keep right. `full` only costs GPU time for nothing (3x: 36% busy and 6.1 ms a frame, against 31% and 5.1 ms with `none`)
- [x] Resolves read back only when the game reads them (0011, 0014): not needed, since nothing is read back (they stay applied for NHL; they are what made the check above possible)
- [ ] GPU waits sleep instead of spin (0005, 0010, NHL's `gpu_wait.cpp`)
- [ ] Present queue (0007), stencil fix (0009), texture-watch race (0006), MSAA choice (0015)
- [ ] Shader cache: measure first-run hitches, warm the cache where it helps. The M5 soak still has 80–170 ms stalls in most matches after many identical matches, so not all of them are first-run shaders: find what they are
- [ ] Frame pacing at 60 Hz on 120/144 Hz displays; a frame-time overlay (NHL's F3)
- [ ] Above 60 fps: only if the game's logic step allows it; otherwise interpolation is a later, separate project

**Done when:** a match holds 60 fps at 3x on a mid-range GPU with no hitches after the first run.

## M7: PC features · L

- [ ] **Video settings in the game's own menu** (resolution, AA, fullscreen, vsync, upscaling, presets), saved to `nbajam.toml`. NHL patched its Apt screens; here we need a way into Bounce screens or a code hook into the options menu. Fallback: an ImGui overlay
- [ ] **Achievements**: the 12 from the game's own data, toasts, an F7 list, saved between sessions (from NHL's `achievements.cpp`)
- [ ] **Controller-aware prompts**: PlayStation art when a PlayStation pad is connected (NHL's `button_prompts.py` approach, on this game's textures)
- [ ] Remapping per player, Steam Input friendly
- [ ] Skip intro option, quick boot into the main menu
- [ ] **Asset tools**: `tools/bgfa.py` to list, extract and rebuild `BGFA1.05` bundles (compression first), `XPR2` texture decode/encode (reuse NHL's `xenos_texture.py` tiling code)
- [ ] **Mods**: plan in [docs/MODS.md](docs/MODS.md). Steps 1-2 done: `mods/<name>/`, chosen with `mod = "<name>"` or `--mod=<name>`, separate saves ([mods/README.md](mods/README.md)). A mod is a folder of the files it changes, mounted as the game's own `update:` drive and laid over the game drive; johnz1's PS3 mods (1990s, 2020s, Legends) import with `tools/mod_import.py` and play. Next: loose texture replacement, stand-in art, an in-game mod chooser. Never shipping EA's files or mods
- [ ] Rosters: the game's 2010-11 rosters are in its attribute DB; a current-roster edition like NHL's is a candidate, with the same rule that only player-made data is shipped

## M8: Online play · M–L · optional

On Fire Edition's online modes (17 `onl_*`/`fgm_online_*` modes: 2v2, 21, Domination, Elimination, Smash, Remix) used Xbox LIVE and EA servers that are gone.

- [ ] Signed-in profile and XNet emulation (NHL's `net.cpp`)
- [ ] Find what EA service the game talks to (Blaze, as NHL, or something else) and what it needs to start a match
- [ ] Matchmaking and relay through our own server (NHL's server, tunnel and lockstep relay), over Tailscale
- [ ] Party features (`XPARTY`) and voice (`XHV2`) stubbed cleanly, or bridged later

**Done when:** a 2v2 online match between two PCs plays to the end.

## M9: Release · M

- [ ] Launcher: fork NHL's WPF launcher. Verify title `584111EC` and the XEX hash from `game.lock.toml`, unpack, install build tools, run `rexglue codegen` and build, keep it updated
- [ ] Build kit and `tools/make_release.ps1`: ship sources plus the patched SDK, never game code or data; the script refuses to package `.xex`, `.ast` or generated code
- [ ] README with the same clear notice as NHL: no game files included, not affiliated with EA, the NBA or Microsoft
- [ ] Player README, licences, third-party notices

---

## Main risks

- **Newer XDK imports.** 2.0.20500 is three years newer than anything NHL needed. Missing or wrongly stubbed XAM/kernel exports are the most likely boot blockers. Mitigation: list all 627 in M2 before chasing crashes. **M2: none missing; 45 stubs, none blocked the boot.**
- **XAudio2 + XMA.** NHL used the older audio stack; ReXGlue's XAudio2 path is less proven. Commentary timing is the visible symptom.
- **Bounce front end.** Our NHL tricks (Apt patching for menus and settings) may not apply (M2: the game logs `AptTrace`, so Apt sits under Bounce; check in M3). A settings menu inside the game may need code hooks instead of data patches.
- **CPU readbacks of GPU output.** If Bounce or the HUD read rendered images back, upscaling needs the same care as NHL's text did. **Ruled out in M6:** the CPU touches no resolve result.
- **Online.** Depends on what server protocol the game expects; may be much larger than NHL if it isn't Blaze.
- **Versions.** Only the locked package is supported; any other dump must match `game.lock.toml`.

## Next steps

1. M6: GPU waits that sleep instead of spin, then the rest of NHL's patches (present queue, stencil, texture watch, MSAA)
2. M6: the match stalls the M5 soak found (80–170 ms, most matches), then the shader cache
