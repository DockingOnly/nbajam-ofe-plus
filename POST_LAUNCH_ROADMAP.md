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
| 7 | [Online play (M8)](#7-online-play-m8) | Highest overall | 6–8 weeks | Big bet |
| 8a | [Commentary says modded names](#8a-commentary-says-modded-names) | High: the complaint repeated most across the three mods | 2–3 weeks | Do first |
| 8b | [Two-man teams without blank players](#8b-two-man-teams-without-blank-players) | Medium: removes a workaround players can see | 1–2 weeks | Fill-in |
| 8c | [More teams, arenas and players](#8c-more-teams-arenas-and-players) | Highest for mod makers: nothing else lifts it | 2–3 weeks (teams, players and jerseys done) | Big bet |

### Suggested order

1. **Linux first look**, because a few days decide whether the Deck is a promise or a "no".
2. **HD texture hook**, since it's short, visible, and gets mod makers working while we do the rest.
3. **Online-only modes** as the headline of the next big release.
4. **Ultrawide look** and **smaller Clang** fit into gaps between the big items.
5. **Online play** after that. It touches separate code (network layer, our own server), so it can
   run alongside the others in its own session.
6. **The Linux build**, if the first look says yes.
7. ~~**120 fps**~~: done, the headline of 1.0.
8. **The mods' limits** (8a–8c): the clip catalog and the team and player repros first (a few days
   each, they size the rest; the team and player repros are done), then commentary names, then
   two-man teams, then jerseys for new teams, arenas and player looks. Order and reasons under [8](#8-past-the-ps3-mods-limits).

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
| 1 | **Clip catalog.** Get every clip out as WAV and list, per `SpeechID`, what each name clip says: a last name, or a full name. For teams, list per kind of line whether it says the city or the nickname. Also check what `playerID` 9999 is. Use vgmstream if it reads EA's `.sbr`/`.sbs` with XMA; that's a download, so ask first. Otherwise, add a debug flag that plays one clip by id in the game, and record it with `audio_meter.ps1 -Game -Wav`. | A table that says, for every name and team line, what's spoken | 2–3 days |
| 2 | **The hook.** In Ghidra, find where a phrase's tags become a clip (the graffiti lookup) and how a sentence plays its phrases in order. A `SpeechID` in the mod's table plays as two or more clips back to back, as if the sentence had one more phrase. Measure the gap between them and tune it against the silence at the clips' ends. In `src/nbajam_speech.cpp`. | "Anthony" + "Davis" plays in a match, in every bank, with a natural gap | 1 week |
| 3 | **The mod's table.** A `speech.toml` in the mod, for example `[players] 400 = [26, 49]` (Carmelo Anthony's clip, then Baron Davis's) and the same for teams, by kind of line. A tool suggests the splices from the mod's roster (last-name matches, first names that are someone's last name), gives each spliced player an unused `SpeechID` in `bounce.db`, and writes the table. Players with no match stay as they are. | Legends' names that the catalog can cover are in the table | 2–3 days |
| 4 | **Clip trimming, only if step 1 finds full names.** Play part of a clip, from one time to another, so "Davis" can come out of "Baron Davis". Stopping early is easy. Starting late needs the XMA decoder to skip ahead, so look at the SDK's XMA path first. | A trimmed part sounds clean at both ends | 1 week |
| 5 | **Checks.** Scripted Legends matches with spliced and unspliced players. Record the game's audio only and listen; the base game's commentary is unchanged. | Every bank says the spliced names; nothing else changes | 2 days |

**Open questions the catalog answers:** which bank to use for each part. `PS_ATT_HERES` has
"Here's" in front, so "Here's Anthony" + "Here's Davis" would be wrong; the second part may need a
neutral bank. And whether a player with no clips should get generic lines (9999) instead of
silence.

**Tools:** the Ghidra MCP for the speech module, vgmstream or the game itself for the
catalog, `audio_meter.ps1 -Game -Wav` for the checks, and `tools/tdb.py` for `SpeechID`.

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
