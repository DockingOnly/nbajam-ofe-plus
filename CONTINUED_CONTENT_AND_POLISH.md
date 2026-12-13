# Continued Content and Polish

This is the long-term plan for NBA Jam OFE+ after 1.1.0. It covers the work we started and haven't
finished, the fixes, the polish, new content, and the road to public online servers. It was drawn
up on 2026-12-08 after a pass over the whole project: the sources, the server, the launcher, the
mod tools, the docs, GitHub's issues and the side checkouts.

**How it fits with the other plans.** This file is the one ordered list of what's next and where
each item stands. The detail stays where it already is:

- [ROADMAP.md](ROADMAP.md) is the port's history (M0–M9), with the findings behind each step. It
  stays the record of what was done.
- [POST_LAUNCH_ROADMAP.md](POST_LAUNCH_ROADMAP.md) holds the research for each feature: Linux,
  HD textures, the online-only modes, online phases 0–4 and the mods' limits. This plan points
  into it instead of repeating it, and replaces its "Suggested order".
- [docs/PUBLIC_HOSTING.md](docs/PUBLIC_HOSTING.md) is online play's checklist before launch
  (items 1–27) and the hosting plan. Track 4 puts those items in order and keeps their numbers.
- `LINUX_ROADMAP.md` (in the `E:\Dev\nbajam-recomp-linux` checkout) has the Linux and Steam
  Deck milestones L0–L7.

**Sizes** follow ROADMAP.md: **S** is days, **M** is weeks, **L** is one to two months. No dates.
**Status:** ⬜ not started, 🔶 in progress, ⏸ waiting on a decision or a reason, ✅ done (with
its date). When an item is done, mark it here and write its findings into ROADMAP.md or
POST_LAUNCH_ROADMAP.md as usual.

> **Keep this file local until online play ships.** It describes online work that isn't
> released, so release cuts leave it out, as they do the online commits.

---

## 1. Where things stand (2026-12-08)

**Released: 1.2.0** (2026-12-09). The whole offline game, up to 4K, 60 to 240 fps, VIDEO and MODS
tabs in the game's Settings, achievements (in RecompLauncher too), PlayStation prompts, remapping,
Discord status, PS3 mods added straight from their download, textures replaced by name, a mod
built on another mod, and since 1.2.0 the EDITION picker that restarts into a mod, your name in
the game, lettered jerseys for a mod's teams 67 and up, mods shared as one zip, and every frame
on G-SYNC. Mod tools 1.6.0 are out from their own repository, with the commentary names.

**On local main but not on GitHub** (everything after 1.2.0 is online play or this plan):

- **Online play**, phases 0–4 and the server's hardening. Online Arena 2v2 plays end to end on
  one PC, with per-install identity, limits for strangers, game reports that must agree, bans and
  renames. It stays local until online play is complete.
- **Ready to ship, not online:** jerseys for teams numbered 67 and up (`src/nbajam_jerseys.cpp`),
  sharing a mod as one zip, and Add a mod taking NBA Jam OFE+ mods (launcher). The mod tools'
  newer work is already out, up to tools 1.6.0 (2026-12-09) with the commentary saying a mod's
  names (CT-1). The launcher's name button is ready too, but the
  `player_name` setting it writes lives in `src/nbajam_net.cpp`, which isn't on GitHub. That
  setting has to move to a file that is on GitHub before the button can ship (QL-5).

**Work under way in other sessions:**

- A temporary diagnostic for the online error text (`src/nbajam_online_text.cpp`), toward
  PUBLIC_HOSTING item 24.
- The Linux plan sits in a checkout last moved at 1.0.2, so main doesn't have it (PL-1).

**Open bugs:** one in ROADMAP.md M6: presses are missed on the halftime screen at 240 fps.
(Frames dropped above about 138 fps on a 144 Hz display were a driver frame cap, which Display
now follows: FX-3. The Match Rewards panel's "garbage" was another program's window in the
screenshots: FX-1.) GitHub issue #1 is still open, though everything in it is fixed: the crash
(1.0.4), the camera shake (1.0.5) and the throw-in (1.1.0).

**Project health:** there's no CI, the launcher isn't code-signed, and the release README's Known
issues list only names SmartScreen.

---

## 2. How we work

- **Small, frequent releases.** Each is cut from origin/main without the online commits, using
  the same recipe as 1.0.6, 1.1.0 and 1.2.0 (now in docs/DEVELOPING.md).
- **Online ships once, complete.** Track 4 ends in a single release that pushes the online commits
  and the server.
- **Fewer, bigger game releases after online launches.** Each game release changes the compat id,
  and online only pairs identical builds, so every release splits the players until they update.
  Batch game changes once online is live. Fixes to the server alone need no game release.
- **One game running at a time** when testing, since other sessions run timing tests.
- **Nothing of EA's ships.** Tools go out from the mod tools repository. Mod authors are credited
  on the Credits page, and nothing carries our branding.
- **Every item ends with its "Done when"**, checked in the game.

---

## 3. The tracks

### Track 1: Fixes (what players see go wrong)

| ID | Item | Done when | Size | Status |
|---|---|---|---|---|
| FX-1 | **Match Rewards panel shows garbage** in about one match in three. The panel's inner box goes white, then shows pieces of other programs' pictures. Anyone who finishes enough matches sees it, so it comes first. It's likely a texture or render target that the host never writes. Start with a RenderDoc capture of a bad frame. **Not a bug:** the probe grabbed the whole desktop, and the "garbage" was another recompilation's window opening over the game (see ROADMAP.md M6). | 20 matches with screenshots after the buzzer, none with garbage | S–M | ✅ 2026-12-08, not a bug; the 20 matches skipped by decision |
| FX-2 | **Presses missed at halftime at 240 fps.** Then check the other screens at 120, 144 and 240 for the same problem: the screen probably reads "just pressed" on only some of the game's frames. | A single press on Half Time Stats is taken at once at 240, and the other screens pass a timed-press check | S–M | ⬜ |
| FX-3 | **Frames dropped above about 138 fps on a 144 Hz display.** Measure with the screen on, then either present each game frame once or cap the game at what the display shows. **Re-measured 2026-12-09** (after SDK patch 0029): every frame is presented up to 136 fps, and above that `Present` is held to 138 a second outside the game, covered or not, VSync on or off: it's the user's Max Frame Rate cap in the NVIDIA settings (with G-SYNC and V-Sync, the usual G-SYNC setup). Fixed 2026-12-09: `frame_rate = 0` (Display) notices a cap from the frames that never reach the screen and aims 1% under it, and the guest vblank moves with it (SDK patch 0030). Under the 138 cap: 136.5 fps, every frame presented, worst frame 8.2 ms. A fixed 144 or 240 still runs over a cap. Details in ROADMAP.md M6. | 144 fps on a 144 Hz display gives 144 even presents a second, or, where the driver caps lower, the game runs at the cap and skips no frame | S–M | ✅ 2026-12-09, for Display |
| FX-4 | **Retro teams' jersey lettering.** Teams numbered under 67 that wear another team's uniforms (the 1990s' Team USA 1992 is ID 30 with `RenderAssetID` 28) may get the wrong jersey font and colours. Check, and if they do, let a table in the mod drive the remap that `nbajam_jerseys.cpp` already does for 67 and up. | The 1990s' retro teams have names and numbers that match their uniforms | S | ⬜ |
| FX-5 | **Discord status paths never tried:** Road Trip, running without Discord, and `discord_presence = false`. | All three checked | S | 🔶 2026-12-09: `discord_presence = false` checked in the 1.2 regression run (no connection, nothing logged); Road Trip and running without Discord still untried |
| FX-6 | **Digits in a last name** come out as junk glyphs, because the name font has none. Make `mod_check.py` warn about them. | The check names the player | S | ✅ 2026-12-09, a note naming the player and team; it reaches mod makers with the next tools release |
| FX-7 | **Housekeeping.** Close issue #1 with a note about 1.1.0 (the reporter confirms first). List FX-2 in `dist/README.txt` under Known issues until it's fixed, and drop the Match Rewards line the release notes have carried since 1.0.1 (FX-1 was no bug). | Issue closed; README lists the bugs | S | 🔶 2026-12-09: `dist/README.txt` and the 1.2.0 notes list FX-2 and a fixed rate over a driver's cap; the Match Rewards line is gone. Left: close issue #1 once its reporter confirms |

### Track 2: PC polish and quality of life

| ID | Item | Done when | Size | Status |
|---|---|---|---|---|
| QL-1 | **A PC settings menu**: Dock UI's settings sheet on F1 (or Back + Start) replaces the game's VIDEO and MODS tabs, and adds Discord status, button prompts and skip intro, with Restart now for the rows marked Next start (`src/nbajam_settings.cpp`, `src/nbajam_settings_menu.cpp`). Focus behaviour (QL-2) gets a row when it's built; nothing online is in it. | Each row changes its setting and keeps it after a restart | M | 🔶 2026-12-13: written, not yet built or played |
| QL-2 | **Mute or pause when the window loses focus**, as a setting: off, mute or pause. Pause applies only in menus and offline matches, never online. | Alt-Tab mutes the game, and coming back restores the sound | S | ⬜ |
| QL-3 | **Ultrawide, first look** (POST_LAUNCH 4). Run at 21:9 and see what stretches, using RenderDoc for the HUD's anchoring. Build it only if the HUD anchors to the screen edges. | A go or no-go with captures; if go, 21:9 and 32:9 play with a correct HUD | S, then M | ⬜ |
| QL-4 | **Controls page in the launcher** for `remap_pad1`–`remap_pad4` and the keyboard binds, so nobody has to edit `nbajam.toml`. | A remap set on the page works in the game | S–M | ⬜ |
| QL-5 | **Ship the name button offline.** Move `player_name` out of `nbajam_net.cpp` into a file that's on GitHub. | In the next release: player 1's name shows in the game | S | ✅ 2026-12-09, in 1.2.0: `src/nbajam_player_name.cpp`; with online built in (`NBAJAM_ONLINE`), `nbajam_net.cpp` answers the name calls. Checked in the 1.2 regression run (`--player_name=Tester`) |

### Track 3: Content and mods

There are three themes here: mods past the PS3's limits, the five modes that went dark with EA's
servers, and HD art.

| ID | Item | Done when | Size | Status |
|---|---|---|---|---|
| CT-1 | **Commentary says modded names** (POST_LAUNCH 8a). Step 2: take tables as data, so a player on a new `SpeechID` hears only last-name takes. Step 3: the mod tool writes `graffitiruntime.xml` and the new `SpeechID`s from the roster. Step 5: the checks. The docs credit johnz1 for the idea. | Legends' namesakes and renamed teams are named right, and the base game is unchanged | M | ✅ 2026-12-09, `tools/mod_commentary.py`, which `mod_import.py` runs on every import; the findings are in POST_LAUNCH 8a. Out in mod tools 1.6.0 the same day |
| CT-2 | **Two-man teams without blank players** (8b). | Teams 46 and 56 and Legends' two-man teams let you pick either player | M | ⬜ |
| CT-3 | **More arenas** (8c step 4). | A match plays in arena 44 | M | ⬜ |
| CT-4 | **New player looks** (8c step 5): `attribdb.py` adds a `ge_gen3player` collection. | A new player with a look of his own plays a match | M | ⬜ |
| CT-5 | **New teams with art of their own**, meaning `AssetID` and `RenderAssetID` past 66: logos, uniforms and jersey sets. Research comes first: find where the logos come from. If one front-end texture holds all 67 logos, the art has to come from mod makers. | A team numbered 70 plays with its own logo and uniform | M–L | ⬜ |
| CT-6 | **The online-only modes, offline** (POST_LAUNCH 3): Remix 2v2, 21, Domination, Elimination and Smash. Each gets a real menu choice, CPU opponents and 2 to 4 local players. Fix the null read in Domination and the boss game (`sub_8264C7E0`), and 21's team select with one-player teams, which shares code with CT-2. This is the headline content item, and it also feeds ON-2. | Each mode plays from the menu to its end with 1 to 4 players | L | ⬜ |
| CT-7 | **HD texture packs.** First, mipmaps for replacement textures (days). Then a script that upscales the player's own textures on their PC. Check the upscaler's licence; nothing of EA's ships. | A 2x pack made by the script plays without shimmer | S, then M | ⬜ |
| CT-8 | **Mod tools keep up with the game.** CT-1 to CT-5 each get a command and a guide section in the tools repository, then a tools release. | A tools release after each one | Ongoing | — |
| CT-9 | **Research: shooting and dunk animations**, from johnz1's "How to Help" list. | A note on whether animations can be edited | S | ⬜ |
| CT-10 | **Stand-in art** (MODS.md step 4), only if a mod needs it. | — | S | ⏸ |
| CT-11 | **Current rosters** stay with mod makers, since the 2020s mod already does this. We supply the tools, not a roster of our own. Revisit if mod makers stop. | — | — | ⏸ |

### Track 4: Online play, to a public launch

The stages run in order, and each ends at a gate. Numbers in brackets are PUBLIC_HOSTING.md's
items. In all, it's about 6 to 10 weeks, including two to three weeks of beta.

**O1. Finish the client and the server** (M)

- [24] **Clear errors:** server down, update required, name taken and banned. Today the player is
  dropped back to the main menu without a word. ⬜ A diagnostic for it was tried on 2026-12-08
  and dropped without a commit, so this starts over.
- [12] **Outdated builds** are told to update (this needs 24's messages).
- [9] **Leaving mid-match.** Every way out (quit, crash, cable pulled, PC asleep) ends the match
  cleanly for the other player, and counts as not finished for the one who left.
- [10] **After a desync,** end the match as a no contest with no stats for either player,
  rather than playing on (recommended).
- [11] **Server restarts** give a clear message and a way back to the lobby, not "Please Wait".
- [6] **Jammers Online Now** shows the real count.
- [4] **Medal rewards** are paid. First find where the game pays them; it may be when the week
  ends.
- [5] **Friends:** decide. Recommended: the FRIENDS challenge stays solo at launch, and friends
  lists come after (ON-3).
- **New: challenge and response for the identity proof.** Today the 32-byte secret crosses the
  wire in the clear on every connection (item 14's known limit). With the server sending a
  random value and the game answering with an HMAC of it, the secret is never sent again after
  the first sign-in. Identity mistakes are hard to undo after launch, so this goes in before it.
  S–M.
- **New: identity backup.** Deleting `online_identity.toml` loses the player for good. Add a
  launcher button that saves and restores it, or at least a line in the README. S.
- [20] **A load test.** S–M.

*Gate:* the server's tests pass, and a one-PC match ends cleanly for each way of leaving.

**O2. Prove it on real networks** (S–M, and it needs people)

- [1] Two PCs at home, measuring the traffic a match uses.
- [2] A player far away: over Tailscale first, then over the open internet.
- [3] Two local players on each PC.

*Gate:* matches end cleanly with no desyncs, and the delay is acceptable.

**O3. Launch scope and the game's menus** (S)

- [8] **Online Arena 2v2 only at launch.** Every other entry the online menus offer (Remix 2v2,
  21, Domination, Elimination, Smash, Jam Party, and Leaderboards if it's empty) either works or
  is hidden. Recommended: hide them until each works. CT-6 builds the modes, and their online
  versions come after launch.
- [7] Arena Vet, tried with test data.

*Gate:* every choice in the online menus works or is gone.

**O4. The launcher and the words** (S–M)

- [21] The public server becomes the default `online_server`, by host name.
- [22] The launcher gets online on/off and a server setting (the name button is already done).
- [23] A self-test: can this PC reach the server and the tunnel?
- [25] A README section: how to play online, how to self-host, what the server stores and the
  house rules. A short privacy note goes with it, which code signing needs too (PH-2): online
  play contacts the server, so the README's "Code signing policy" privacy list must name it.
- [26] Self-host scripts for a PC (a `.cmd`) and Docker. The VPS part is done.

*Gate:* a stranger could play from the README alone.

**O5. The public server** (S of work; the purchases are your call)

- A domain (about $10 to $15 a year), with DNS only and a short TTL.
- A Vultr VPS, Chicago first, set up from `server/deploy/README.md`. Prove the backups by
  restoring one, add an uptime monitor, and run a staging copy on other ports.

*Gate:* staging plays `online_arena_full.txt` against the VPS, and a restore from backup works.

**O6. Private test, then a closed beta** (2 to 3 weeks)

- Private: you and one or two friends outside your home network, on a test build.
- Closed beta: 10 to 20 invited players, UK players included. Run a week in Chicago and a week in
  New Jersey, then keep the site that suits the players.

*Gate:* the exits in PUBLIC_HOSTING's Rollout section are met.

**O7. Launch: 2.0** (S)

- [27] Push the online commits and the server, release with the online README, and announce it.
  Watch the server closely for the first days, with a rollback ready.

**After launch**

| ID | Item | Size | Status |
|---|---|---|---|
| ON-1 | A status page: players online and matches today | S | ⬜ |
| ON-2 | Online Arena's other modes (Remix 2v2, 21, Domination, Elimination, Smash). Mostly mode lists once CT-6 plays them offline | M | ⬜ |
| ON-3 | Friends lists (Blaze association lists) for the FRIENDS challenge | M | ⬜ |
| ON-4 | Leaderboards on the main menu, from the server's stats | M | ⬜ |
| ON-5 | Jam Party, and four separate PCs | M–L | ⬜ |
| ON-6 | Direct PC-to-PC links, with the tunnel as the fallback, to cut delay | M–L | ⬜ |
| ON-7 | A London relay picked per match, keeping one lobby. Only once UK players are a real share | M | ⏸ |
| ON-8 | Server news in the main menu's JAMnet panel: news and the online count, beside the patch notes | S–M | ⬜ |
| ON-9 | Discord: Online Arena status with invites to join a match | M | ⬜ |
| ON-10 | DDoS protection: Vultr's, or a move to OVHcloud Vint Hill, if attacks start | — | ⏸ |

### Track 5: Platforms and setup

| ID | Item | Done when | Size | Status |
|---|---|---|---|---|
| PL-1 | **Linux and Steam Deck.** ⏸ Last, after the releases, if at all (decided 2026-12-13: there is no Linux PC or Deck to test on). Bring `LINUX_ROADMAP.md` onto main, since its checkout stopped at 1.0.2. Start with L1, Vulkan on Windows: it needs no Linux hardware and tests rendering, scaling and pacing with RenderDoc. Then L2 (compile in WSL2), L3 (run, first on Linux booted from USB on this PC, then on testers' machines), L4 (parity), L5 (the Deck), L6 (building on Linux without a terminal) and L7 (release). | L1: a full match on Vulkan that matches D3D12 | L overall; L1 is M | ⬜ |
| PL-2 | **A smaller Clang.** Compare LLVM's own Windows release, keeping only clang, clang++, lld-link and the headers, against Microsoft's 4.4 GB component. The trade-off: the launcher then has to check a pinned version itself, without Microsoft's signed installer. | A measured go or no-go; if go, the first setup is several GB smaller | S, then M | ⬜ |
| PL-3 | **ReXGlue SDK upgrade.** 0.13.0 is out (a binary copy is in `E:\Dev\rexglue-sdk-0.13`), and the game is on a patched 0.10.0. List what 0.11 to 0.13 change (Vulkan, Linux, speed, anything that replaces one of our patches 0016–0028), then decide. An SDK change alters the compat id, so do it either before the closed beta, so that online launches on it, or well after launch in a batched release. It helps to know before PL-1 leans on Vulkan. | A go or no-go list; if go, the patches rebased and a full regression pass | S, then M | ⬜ |

### Track 6: Project health

| ID | Item | Done when | Size | Status |
|---|---|---|---|---|
| PH-1 | **CI on GitHub Actions.** Build the launcher, run the Python tools' checks, and run `server/test_server.py` once online is public. It needs no game files, and code signing requires it. | Every push to main builds the launcher | S | ✅ 2026-12-09, `.github/workflows/launcher.yml` and `tools.yml`; they first run once they're on GitHub |
| PH-2 | **Code-sign the launcher** through the SignPath Foundation, which is free for open source. NHL already has this planned: its `docs/SIGNING.md` has form answers to adapt. The application asks for your own name and email, so you fill it in. Apply early, because approval takes time. Prepared 2026-12-09: `docs/SIGNING.md` has the steps and the form answers; the README has its "Code signing policy" section; `LICENSE` is plain MIT, so GitHub reads it as MIT, not "Other". All of it, with the CI workflow from PH-1, went to GitHub on 2026-12-09 (GitHub now shows "MIT License"), and the application was sent the same day. Waiting on SignPath. After approval: `docs/SIGNING.md` sections 3 and 4. | The release's launcher is signed, and SmartScreen stops warning | S, plus the wait | 🔶 |
| PH-3 | **A pre-release check in one command:** scripted matches at 60 and 240 fps (base game and one mod), the launcher smoke test and the mod tools test. | `tools/release_check.ps1` passes before each release | S | ⬜ |
| PH-4 | **Issue templates:** a bug template (version, frame rate, mod, problem report attached), a mod request and a hardware report. Also a pinned call for reports from older PCs, since the minimum spec column hasn't been tried. | The templates are live | S | ✅ 2026-12-09, the three templates in `.github/ISSUE_TEMPLATE/`; the pinned call for older PCs is issue #2 (2026-12-09) |
| PH-5 | **Docs upkeep.** POST_LAUNCH_ROADMAP's Suggested order points here. The README's Progress row for online changes at 2.0. DEVELOPING.md gains the release recipe (worktree at origin/main, cherry-pick, smoke test, tag, `gh release create --verify-tag`). | Done with each release | S | 🔶 ongoing: 1.2.0 added the release recipe to DEVELOPING.md |

---

## 4. Release train

The version numbers are suggestions. Point releases (1.x.y) still go out whenever a bug players
hit is fixed. 1.2 to 1.4 can ship while Track 4 runs, because they touch separate code.

| Release | Theme | What's in it |
|---|---|---|
| **1.2** ✅ | Mods past the PS3's limits | Jerseys for teams 67 and up, mod zips and Add a mod for OFE+ mods, the name button (QL-5), commentary names (CT-1), Display following a driver's frame cap (FX-3, done), FX-4 to FX-7. It ships once CT-1 is done (decided 2026-12-08). **Released 2026-12-09** as 1.2.0, without FX-4 and FX-5, which move to 1.3 |
| **1.3** | PC polish | FX-4 and FX-5 (from 1.2), the PC tab (QL-1), mute on focus loss (QL-2), the signed launcher (PH-2), FX-2, two-man teams (CT-2), HD mipmaps (CT-7, first part), ultrawide if it's a go |
| **1.4** | More to play offline | The online-only modes, offline (CT-6), arenas (CT-3) and player looks (CT-4) |
| **2.0** | Online | Online Arena 2v2 on the public server (Track 4, O1 to O7) |
| **2.x** | Online grows | ON-1 to ON-9, batched (section 2) |
| **Linux** | Linux and Steam Deck | When PL-1 reaches L7 |

---

## 5. Suggested order

Sessions can run in parallel where the code is separate, but only one runs the game at a time.

1. ~~**CT-1**~~ (done 2026-12-09, out in mod tools 1.6.0; FX-1 is done), then ~~**1.2**~~
   (released 2026-12-09; FX-4 and FX-5 move to 1.3).
2. **O1** in its own session, alongside: online is separate code.
3. **PH-1**, and apply for **PH-2** early, since approval takes time.
4. **O2** as soon as a friend can test. It needs people, so book it.
5. **O5** (domain and VPS) once O1 is mostly done, so staging runs on the real host.
6. **QL-1, QL-2, FX-2** and **CT-2**, then **1.3**.
7. **CT-6**, the big one, then **1.4**. It also opens the way to ON-2.
8. **O3, O4, O6**, then **2.0**.
9. **PL-3**'s decision.
10. **PL-1** last, after the releases, if at all: there is no Linux PC or Deck to test on
    (decided 2026-12-13).

---

## 6. Decisions for you

- **Launch scope:** Online Arena 2v2 only, with the rest hidden (recommended).
- **Friends lists:** at launch, or after (recommended: after).
- **After a desync:** end the match with no result (recommended), or play on.
- **The domain name,** and when to buy the VPS.
- **Whether to apply to SignPath** now.
- **SDK upgrade timing:** before the closed beta, or well after launch.
- ~~**Whether 1.2 waits for CT-1,** or the ready work ships first.~~ Decided 2026-12-08: 1.2
  waits for the commentary names (CT-1).

---

## 7. Ideas, not planned yet

- A roster editor with a window, in the mod tools.
- A mod browser in the launcher (careful: that means hosting other people's work).
- Saving instant replays to a file.
- Keyboard button prompts (they need art).
- Watching other players' online matches.
