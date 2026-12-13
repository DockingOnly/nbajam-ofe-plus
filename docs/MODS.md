# Mod support: plan

Goal: play the community's NBA JAM: On Fire Edition mods in this port, keep each mod's progress
apart from the base game's, and make it easy to make new ones. The mods that exist today are
johnz1's **1990s**, **2020s** and **Legends** editions, made for the PlayStation 3 version and
published as PS3 `.pkg` packages.

Status (2026-12-02): **steps 1 and 2 done** (`src/nbajam_mods.cpp`, `tools/mod_import.py`, [mods/README.md](../mods/README.md)): the three published mods import and play. Steps 3-5 planned. Sizes as in the [roadmap](../ROADMAP.md): **S** days,
**M** weeks.

2026-12-08: a mod can go on another (`base`), each version of an imported PS3 mod keeps its own
saves (`saves`), and the mod's author is credited on the game's Credits page instead of in the
window title. See [Improving the published mods](#improving-the-published-mods) for what the
three mods can't do themselves and what this port could do about it.

---

## What we learned from openjam

[openjam](https://github.com/gtteancum/openjam) is an earlier port of this game on the same SDK
that runs those mods. It has no licence, so we take its findings (formats, addresses, what
transfers between consoles), not its code. Its approach:

- **Package:** decrypts the PS3 `.pkg` (AES-128-CTR) to get its `USRDIR` tree.
- **What transfers:** the PS3 `data/ps3/...` tree lines up with our `data/xenon/...`. Both consoles
  are big-endian PowerPC, so databases (`bounce.db`, `eng_us.db`) and XML work unchanged. In the
  `.ast` (EA `BGFA1.05`) archives, models, meshes, skeletons and animation are byte-identical
  between the two builds; **only textures differ**.
- **Textures:** a PS3 texture is a 128-byte EA header over a linear DXT1/3/5 mip chain. A 360
  texture is an `XPR2` resource whose fetch constant can also describe a *linear*, unswapped
  texture, so conversion is a new header over the same blocks (tiled off, endian 0, pitch rounded
  up to 128 texels, rows padded to it, base mip only).
- **Install:** each mod becomes a whole game folder of hard links to the base game, with the
  mod's files on top (`mods/<id>/`, about 700 MB each), and saves go to `saves/<id>/`.
- **In game:** loose `.dds` texture replacement at load (hook on `sub_823FC250`, which turns a
  loaded blob into a texture), stand-in art where a mod lacks some (`sub_823678B4`), a mod list
  in place of the JAMnet panel (front-end rewrite) and a chooser that restarts the game into the
  chosen mod.

## Our approach: the game's own update drive

The game already looks for replacement files on an `UPDATE:` drive before reading its own (the
title-update mechanism), and the SDK can mount any folder there (`update_data_root`). Tested
2026-12-02: a folder holding only `data/common/gamemode/fgm_std_2v2.xml` with the quarter length
changed from 3 to 2 made Jam Now's pre-game screen read **2 MIN**.

So a mod is **just a folder of the files it changes**, mounted as `update:`. No copy of the game,
no hard links, no code for data files, and removing a mod is deleting a folder.

What the game checks on `UPDATE:`: it opens the `UPDATE:` copy of every folder it reads, but
only takes files from it in the folders its executable lists: `data\common`, `data\xenon\bigs`,
`genbigs`, `config`, `fe` and `scrape`, plus `fe_big.ast`, `db_roster_update_big.ast` and
`rend_roster_update_big.ast` at the drive's root (EA's roster updates). The database
(`data/xenon/database/bounce.db`, the rosters), the strings (`loc/eng_us.db`) and the boot
screens are read from the game drive alone: found 2026-12-02 when the imported 1990s mod showed
its logos with the base game's rosters, and an empty `bounce.db` in the mod changed nothing.
(The first trace, which logged folder opens on `UPDATE:`, made it look like every folder.)

So the app also **lays the mod over the game drive** (`LayeredDevice` in
`src/nbajam_mods.cpp`, installed from `OnPostSetup`): the game drive becomes one tree of the
game's folders and files in which a file the mod also has points at the mod's copy. It has to be
a tree, not a path lookup, because the game opens folders and then files relative to the folder
entry. The runtime's catch-all null device on `\Device\Harddisk0` is re-registered after the
overlay, as the VFS takes the first device whose mount path matches.

Its folders are not the SDK's host path entries (2026-12-08). The VFS checks that a file opened
by full path is on disk next to its folder's host path, which only holds when the folder and the
file come from the same layer. Until then folders kept the first layer's host path, so a later
layer could only replace files that layer had, and `UPDATE:` (mod, then files made at startup)
dropped anything else. A folder that is an entry of our own, opened as a handle with no host file
behind it (like a disc image's), skips that check, so every layer can add files anywhere. That is
what lets one mod go on another (`base` in `mod.toml`): the game drive is the game, then each
mod from the lowest, then the files made at startup; `UPDATE:` is the same without the game.

One catch: path settings in `nbajam.toml` are read *after* the SDK fixes its paths, so only the
command line can set `update_data_root`. Our app sets it in `OnConfigurePaths`, loading
`nbajam.toml` there itself (`rex::cvar::LoadConfig`) to read its own `mod` setting.

---

## Layout

```
nbajam.exe, nbajam.toml
mods/
    1990s/
        mod.toml            name, version, author, made_from (e.g. "PS3 NPUB19910 01.10"),
                            saves (e.g. "1990s_v1.10"), base (the mod it goes on, if any)
        data/common/...     only the files this mod changes, in the game's own layout
        data/xenon/...
        textures/           optional: .png/.dds that replace textures by name (step 3)
Documents\nbajam\
    <xuid>\584111EC\...     base game saves, as now
    cache\                  shader cache, shared by all mods
    cache\mods\<id>\...     the Credits page with the mod's credit, when it needs one
    mods\<saves>\<xuid>\... each mod's own saves (its `saves`, else its base's, else its id)
```

Choosing: `mod = "1990s"` in `nbajam.toml`, or `--mod=1990s`. Empty plays the base game.

## Steps

### 1. Mod folders, choosing one, separate saves · S · done

Built in `src/nbajam_mods.cpp`, hooked from `src/nbajam_app.h`. Checked: `--mod=test` and
`mod = "test"` in `nbajam.toml` both mount the mod (the game-mode change shows), the window title
reads "nbajam - Test Mod v0.1", saves go to `Documents\nbajam\mods\test`, the base game keeps
`Documents\nbajam`, and a missing mod or a name like `../game` logs an error and plays the base
game.

- `src/nbajam_mods.cpp`: a `mod` setting; in `OnConfigurePaths` find `mods/<id>/` next to the exe
  (or in the repo, like `game/extracted`), set `update_data_root` to it, set `user_data_root` to
  `Documents\nbajam\mods\<id>` and keep `cache_root` shared. A missing or broken mod logs an
  error and plays the base game. Log which mod is running, and put its name in the window title.
- `mod.toml` read for name and version; nothing else required.
- Check that a replaced `.ast` loads, and which folders are reachable (both done, above).
- Write `mods/README.md` (players: where mods go, how to pick one; makers: the layout).

**Done when:** a test mod with an edited mode file and an edited archive plays, its progress is
kept apart from the base game's, and switching back to the base game shows the base game.

### 2. Importing PS3 mods · M · done

Tested 2026-12-02 with johnz1's 1990s v1.1, 2020s v6.0 and Legends v2.0.

**Getting the files.** The mods come as retail PS3 `.pkg` files: `Part_1` holds only the license
(`.edat`), `Part_2` the game (a full `USRDIR` of about 860 MB, not a delta). **Read directly since
2026-12-03** (`tools/ps3_pkg.py`, which carries the console's public package key): AES-128-CTR
over the item table, names and data, counter from the header's IV; Windows' CNG does the AES, so
900 MB unpacks in about 6 s with the standard library only. A big package is stored uncompressed in
the download's zip and is read in place. Its output matches RPCS3's install byte for byte (1990s
v1.1), and imports from the zips match the earlier RPCS3-based ones file for file.

**Two problems openjam lists, checked here (2026-12-03).** *1990s: missing effects and
commentary* — not here. The three mods ship the PS3 game's audio unchanged (identical across
them), so the 360's own banks play. In a 75 s scripted 1990s match (Rockets v Bulls) the game read
the commentary bank (`speech/samples/commentary/eng/samples.sbs`, counted from `--log_noisy`
traces) 72 times, spread over the whole match, against 52 in the base game's; screenshots show
the mod's court, boards, scoreboards and turbo trails. *Legends: Cleveland* — plays here. Legends
has two Cleveland teams on its first page (the default cursor is the "NEW!" one, James and Irving;
James and Ilgauskas at the end of row 1); a match of one against the other loaded and played, with
the Cavaliers court and a player going On Fire.

**`tools/bgfa.py`** reads and writes `BGFA1.05` archives; every archive of the 360 game and of the
mods rebuilds byte for byte (`bgfa.py check`). The format, little-endian: a 0x40 header (entry
count, table size, per-field byte widths, offset shift, type count, name length), a list of
4-byte type tags, fixed-size entries (flags, type, 64-bit id, offset, compressed size,
uncompressed minus compressed size, name), then zlib blobs, in an order of their own and with
the gaps EA's tool left. Front-end archives have no names; their ids are an archive hash (it
differs between consoles) and an index. The mods' tool writes the size fields loosely; zlib
doesn't mind.

**What differs between the consoles**, entry by entry over the three mods:

- the same on both: models, meshes, skeletons, animation, XML, DDS, the front end's Apt movies
  and geometry, the databases;
- in-game textures: GTF (a CellGtf header over linear DXT1/DXT5/A8R8G8B8 with every mip) against
  `XPR2` (tiled 32x32-block, 16-bit swapped DXT, mips from the fetch constant's mip address,
  the small ones packed into one tile; a texture whose shorter side is 16 or less is just that
  tail, with mip address 0). Converted with the SDK's tiling and packing maths
  (`tools/xenos_tex.py`), an unchanged texture comes out **byte-identical** to the 360 file:
  checked over every texture of `ge_player`, `ge_hud` and `ge_environment`;
- front-end textures: DDS on PS3, compressed separately from the 360's and often padded to a
  power of two. Unchanged ones decode to the same picture within compression noise: no more than
  0.3% of pixels off by more than 48 and none by more than 64, against at least 0.8% and about
  255 for edited ones, measured over all of them; padded ones match once cropped;
- the console's own: shaders, audio banks and streams, `options.viv`, boot and save icons.

**`tools/mod_import.py <the mod's .zip, .pkg files or RPCS3 game folder>`** writes `mods/<id>/`: changed loose files
(game modes, credits, intro videos, databases, strings, the converted loading screens), every
archive the mod changed rebuilt from the 360 one with only the mod's changes in it, the root
roster-update archive converted, `mod.toml` from `PARAM.SFO`, and `import_report.txt` listing
what was left out. About two minutes and 360-400 MB per mod.

Checked in game (1990s): title, menus and loading screens are the mod's, team select shows its
teams, logos, rosters and heads (Olajuwon and Drexler, Jordan and Pippen), and a Rockets-Bulls
match plays in its arena, uniforms and court.

### 3. Loose texture replacement · M · done

`mods/<id>/textures/<name>.png` (or `.dds`) replaces the texture of that name when the game loads
it, without touching an archive. Done 2026-12-08 in `src/nbajam_textures.cpp`; how to use it is in
[mods/README.md](../mods/README.md).

- **The hook:** `sub_823FC250(blob, size, index, 0)` turns an `XPR2` blob into a texture. It
  copies the 52-byte resource header (seven D3D dwords and the six-dword fetch constant), sizes
  the data with the game's layout code (`sub_823FC0C8`), allocates GPU memory and copies the data
  in; the blob is only read during the call. Its callers (`sub_823FC3B8`, `sub_82944CF0`) are in
  other generated files than it, so the override catches both (the COFF rule doesn't bite).
- **Names:** an in-game texture's `XPR2` resource is named after its archive entry, lowercased
  (`kobe_bryant_home_head_dif`; 5,488 names). Every front-end texture is named `strName`, so those
  go by the CRC-32 of the whole blob as eight hex digits (`50b60717`); the 1,421 are all
  different. `tools/xenos_tex.py export ARCHIVE` writes each texture under that name, and
  `--log_textures=true` logs each one as it loads.
- **The replacement:** a new `XPR2` blob, in guest memory for the call, with the original's
  header changed to a linear texture: tiled off, endian 0, the format of the file, its size, the
  pitch rounded up to 128 texels and the rows padded to it, swizzle XYZW, one level. Its data is
  at least what the game's layout code asks for at that size and format, so the copy never reads
  past it. PNG (stb_image) goes in as 8-bit RGBA; DDS as DXT1, DXT3, DXT5 or 32-bit RGBA/BGRA,
  base level only. Each file is read once, the first time its texture loads, and its size needn't
  match the original's.
- A mod with a `base` reads its base's `textures/` too; its own file wins where both name a
  texture.
- **Checked in game** (2026-12-08): the main menu's tip banner (front end, PNG, by CRC), and in a
  Jam Now match the Mavericks' away jersey (PNG, 512) and the Heat's home jersey (DXT1 DDS, 1024,
  twice the original's size); and a mod on top of that one replacing the banner again.
- **Not done:** mipmaps. A replacement has one level, so a big, fine pattern can shimmer where it
  is drawn small; HD packs would want them. That needs the GPU's layout for linear mips (the
  game's layout code sizes them; the offsets are the Xenos rules in the SDK's texture loader).
  Only colour textures have been tried: a normal map or other data texture should work if the
  file holds the same channels, untested.

### 4. Stand-in art · S · later

Only if imported mods turn out to miss art the base game has (openjam saw crashes from that):
where the game's resource lookup fails (`sub_823678B4` in openjam's notes), fall back to the
base game's resource and log what was missing.

### 5. Choosing a mod in the game · M · done

Done 2026-12-03 in the game's own Settings screen rather than an overlay: a **MODS** tab beside
VIDEO (`src/nbajam_video_settings.cpp`, the same `Bounce_Settings` hooks), shown when `mods/`
holds any. One row, MOD (RESTART): NONE or each mod's folder name in upper case (cut to 10
letters to fit), with the mod's full name from `mod.toml` in the tab's message. The choice is
saved as `mod = "<id>"` and plays from the next start; the game isn't restarted for the player.

Since 2026-12-13 it is the settings menu's **Edition** row instead (F1 or Back + Start, Dock UI's
settings sheet, `src/nbajam_settings.cpp`): Original or each mod by name, the running mod credited
in the row's help, and Restart now to switch at once. The MODS tab and its hooks are gone.

2026-12-08: **the game restarts into the pick.** The row is now EDITION, with ORIGINAL for the
base game. Picking another renames it EDITION (BACK OUT TO SWITCH) (the tab's message is read
only when Settings opens, so the row says it), and the next main menu, 1.5 s after it shows,
restarts the game into it. The game's own settings are saved on the way out of Settings, before
the main menu (seen in the log: the save's `XamContentClose` comes first). `RestartGame`
(`src/nbajam_mods.cpp`) starts a new copy with the same command line less any `--mod`, with
`NBAJAM_RESTART_AFTER=<pid>` in its environment, then closes this one as its close button does.
The new copy waits for the old one to end before it opens its log, settings, saves or shader
cache (`WaitForPreviousRun`, first in `OnConfigurePaths`; it gives up after 30 s with a message,
since two copies would share the saves). The runtime can't restart a title from inside, and
its close path ends the process with `_Exit(0)`, so nothing runs after it. Under the launcher's
`--play` (RecompLauncher) the new copy is in the launcher's job, so the launcher now waits for
any nbajam.exe left in the job before it exits (`GameJob.NextGame`); without that, closing the
job would have ended the new copy. Checked: ORIGINAL → 1990S → ORIGINAL with a changed
difficulty kept across both restarts (old run ended in about 0.25 s), and ORIGINAL → 2020S
through `--play`, where the launcher stayed up for the new copy and exited when it closed. Not
checked inside RecompLauncher itself: whether its achievements pipe (`RL_SESSION`) takes the new
copy's connection.

- Still to do: the M9 launcher gets a mod list and an "install mod" button calling
  `mod_import.py`.

## Improving the published mods

Looked at 2026-12-08. johnz1's release notes list what the three mods can't do. Most of it is
code, which this port can change and a PS3 mod can't:

- **Commentary**: he can't put audio back into the game. Teams are named for their old cities
  ("New Jersey Nets", "Charlotte Bobcats", "New Orleans Hornets", "Team EA"), and new players use
  the voice line of a player with the same last name ("Baron Davis" for Anthony Davis). He
  suggests splicing existing words ("Charlotte" + "Hornets"); a hook on the speech lookup could
  do that from a table in the mod.

  Done 2026-12-09, from his idea, though with no splicing: the bank's name lines say the last
  name alone, so picking takes is enough. `tools/mod_commentary.py` gives each namesake a new
  `SpeechID` whose table holds only the takes that say the last name, and each renamed team the
  city takes of one team and the nickname takes of another; `mod_import.py` runs it on every
  import. Players whose last name no clip says stay silent, as before.
  [POST_LAUNCH_ROADMAP.md, 8a](../POST_LAUNCH_ROADMAP.md#8a-commentary-says-modded-names) has
  the findings.
- **Limits**: 67 teams (a 68th crashes), 39 arenas, a fixed number of player model slots.

  On this port, test mods with 80 teams and 600 players boot and play (2026-12-08). A team
  numbered 67 or more wears the jersey names and numbers (font and colours) of its
  `RenderAssetID`, since the game has those only for teams 0–66 (`src/nbajam_jerseys.cpp`).
  Arenas, player looks and teams with art of their own are still planned:
  [POST_LAUNCH_ROADMAP.md, 8c](../POST_LAUNCH_ROADMAP.md#8c-more-teams-arenas-and-players).
- **ATTRIBDB** (`attribdb_big.ast`: uniform, body shape, shorts length per player) can't be
  edited. He reports it is the AttribSys format of Need for Speed and Burnout, which is known.

  Done 2026-12-08: `tools/attribdb.py`, below; [mods/README.md](../mods/README.md) shows mod
  makers how to use it.
- **Workarounds**: blank players on two-man teams so either can be played, 3PT and STL capped at
  8 for balance.

  Planned for the blank players: [POST_LAUNCH_ROADMAP.md, 8b](../POST_LAUNCH_ROADMAP.md#8b-two-man-teams-without-blank-players).
- **Saves**: each version is a new PS3 title and saves don't carry over. Done here: `saves`.
- **The online entry**: the mods' main menu shows "------" for ONLINE ARENA. That label is in
  the mod's strings database (`data/xenon/loc/eng_us.db`): without the mod's main menu change the
  label stays "------". The strings are stored compressed in EA's TDB format (field type 13; the
  table holds 4401 strings), the same format as `bounce.db`, so putting the label back needs a
  TDB reader and writer. The mods' one change to the main menu itself (`mainmenu.ast`, the same
  15 bytes of script in all three) sets `m_iVersionLevel` from `GameSetup.GetVersionLevel()` on
  the menu object when it starts.
- **Tools**: when this was written his `bounce.db` editor and modding guide weren't released.
  The guide has since gone public
  ([johnz1/nba-jam-on-fire-edition-modding-guide](https://github.com/johnz1/nba-jam-on-fire-edition-modding-guide),
  Apache-2.0, last changed 2026-08-07). He keeps his rosters in a SQLite database and rebuilds
  `bounce.db` with a script over TDBAccess, so there is no general editor. A TDB reader and
  writer here would serve `bounce.db` (rosters, ratings, Jam Store, Road Trip difficulty) and the
  strings alike.

  Done 2026-12-08: `tools/tdb.py`, below; [mods/README.md](../mods/README.md) shows mod makers
  how to use it. The online entry is fixed with it: the label is the string `TXT_ONLINE_ARENA`,
  which the mods set to `" ----- "`, and `mod_import.py` puts the 360 game's `ONLINE ARENA` back.
  It does the same for `LEADERBOARDS`, and for the strings still in the PS3's wording for its own
  system (below).
- **His "How to Help" list** (nba-jam.com, read 2026-12-08): the commentary, the size and position
  of jersey numbers and letters, shooting and dunk animations, more teams, and the colours of the
  team's accessories. The lettering and the accessory colours turned out to be in the attribute
  database, editable with `tools/attribdb.py` (below, and the mod tools guide). The animations
  are not looked at yet.

Editions of this project's own, rebuilt from scratch rather than from his files, are planned in
[EDITIONS.md](EDITIONS.md).

## EA's TDB databases (`tools/tdb.py`)

`data/xenon/database/bounce.db` (34 tables: teams, players, Jam Store, Road Trip, Remix,
unlocks, achievements, user profile) and `data/xenon/loc/eng_us.db` (one table, `LanguageStrings`:
`stringid`, `sourcetext`, `hashid`) are EA "t3db" databases, the family FIFA and NBA Live used.
`tools/tdb.py` reads and writes them (`dump`, `find`, `get`, `set`, `add`, `export` and `import`
as CSV, `check`, and `sort` for the strings); its docstring has the full layout. In short, all
big-endian:

- **Header**: `DB 00 08`, u32 1, file size, 0, table count, CRC; then each table's four-letter
  name and offset, and a CRC of that list.
- **Table**: flags (0x02, | 0x40 with compressed strings), record size in bytes and in bits - 1,
  string area size, record count and valid count (u16 each), 0x0000FFFF, field count; a CRC of
  those 32 bytes; 16-byte field descriptors (type, bit offset, name, bits); the records; the
  string area; zero padding to 4 bytes; a CRC from the descriptors to the padding.
- **Records** are bit strings: a field is `bits` bits at its bit offset, most significant bit
  first. Types: 0 text (NUL padded), 3 integer, 4 float, 13 and 14 compressed text. An integer
  is stored as its value minus the meta XML's `rangelow` (BirthYear 1981 with 1900 as 81, a
  rating of -1 as 0); without the meta XML that is the only thing a raw dump gets wrong.
- **Compressed text** (the strings database only): the field holds an offset into the string
  area, 0xFFFFFFFF for none (4 records have no `sourcetext`). The area starts with a Huffman
  tree: 2 bytes per child, `node, char`, node 0 meaning a leaf; node 0 is the root, node n's
  children are entries 2n (bit 0) and 2n + 1. Then each string: its length (u8 for type 13, u16
  for 14), then its codes, most significant bit first, in `bits / 8 + 1` bytes (EA's encoder
  writes a zero byte more when the codes fill whole bytes). Strings are in record order, never
  shared.
- **CRCs**: CRC-32/MPEG-2 (polynomial 0x04C11DB7, from 0xFFFFFFFF, not inverted).

`check` decodes every table and rebuilds the file: the game's two databases and the three mods'
copies come back byte for byte. EA's Huffman trees have no code longer than 12 bits; when a new
string needs a character the tree lacks, `tdb.py` builds a new tree for all the table's strings
the same way (package-merge, 12-bit limit). The mods' tree is not the 360 game's (it was built from
the PS3 strings) and the 360 game reads it, so the game takes any valid tree.

Findings about the strings:

- The mods' `eng_us.db` is the **PS3 game's**, with johnz1's changes: 4377 strings against the
  360's 4401. It lacks 69 the 360 code uses (`TXT_ACHIEVEMENTS`, `TXT_XBOX_LIVE`, storage
  device and Xbox LIVE party messages) and has 45 of the PS3's own. 350 to 390 differ from the
  360's (by mod). 40 of those, the same in each mod, are the PS3's words for its own system:
  PlayStation®Network and Online ID for Xbox LIVE and Gamertag, "Press the L2 button" for "Hold
  the left trigger", the HDD and the PS3™ system in the save messages, and johnz1's "DO NOT
  CONNECT TO PSN" on ONLINE ARENA and LEADERBOARDS; two save messages
  (`SL_SAVE_INSUFFICIENT_SPACE`, `SL_YouNeedToCreateALeadProfile`) use their `%1s` and `%2s` for
  other things than the 360 code fills in ("you need at least %2s KB"). The rest is the mod (How
  to Play tips, challenges, the welcome message), along with PS3 wording that names nothing of the
  PS3's ("Play Now" for Quick Match, "Sort By Headset").
- `mod_import.py` adds the 69 back; sets `TXT_ONLINE_ARENA` and `TXT_LEADERBOARDS` back when
  the mod blanked them (text with no letter or digit); and puts in the 360 game's text where a
  mod's string names the PS3 (PlayStation, PSN, PS3, XMB, Online ID, the L2 or square button,
  HDD, wireless controller) and the 360's doesn't, uses a placeholder (`%1s`, `<0>`) the 360's
  lacks, or is a save or online message (`SL_`, `OSDK_`) with other placeholders than the 360's.
  Each change is a line in `import_report.txt`; the other strings stay as the mod has them, PS3
  wording without a PS3 name included. Checked in game on the 2020s mod: the main menu's
  ONLINE ARENA and Leaderboards descriptions show the 360 game's text.
- The game finds a string by `hashid`, a 32-bit hash of `stringid`. The hash is
  `sub_824CF908`, which `LocalizationInterface` calls with the id the screen asks for: CRC-32
  with the reflected polynomial 0xEDB88320 (the usual table, at 0x8209BB58), starting from 0 and
  not inverted, over the id's bytes with bit 0x20 cleared. So letters count without case, and
  `TXT_a` is `TXT_A` to the game. `hashid` holds the hash as its stored bits (the meta XML's
  range shows it less 2^31). It matches all 4401 ids in the 360 file and all 4446 in each
  imported mod. `tdb.string_hash` computes it; a string the game can't find shows as
  `(MISSING TXT: <hash>)`.
- The 360 game's records are in `hashid` order. The PS3 database has 14 records out of that
  order, the same in all three mods (all three by johnz1). The game finds them anyway: it
  doesn't binary-search the file. Tested 2026-12-08 with `TXT_ONLINE_ARENA` moved to the end of
  the 360 file; the main menu showed it. `mod_import.py` still puts the records in order, as
  the 360 file has them, and every write of the strings table with `tdb.py` keeps them so,
  setting each `hashid` from its `stringid`. What matters to the game is that each `hashid` is
  its `stringid`'s hash and that no two ids hash alike. So mods can add strings: `tdb.py add`
  (or a CSV row with a new `stringid`) puts a new one where its `hashid` goes.

## EA's attribute database (`tools/attribdb.py`)

`data/xenon/bigs/attribdb_big.ast` holds two entries, `ATTRIBDB_VLT` and `ATTRIBDB_BIN`, the only
ones in the game's archives compressed with EA's RefPack instead of zlib (archive flags 0x12;
`tools/refpack.py` does both ways, and `tools/bgfa.py` now uses it). Together they are an EA
AttribSys vault, the format of Need for Speed: Most Wanted and Carbon, here big-endian with 32-bit
keys. It says what each player's model is made of and what much of the rest of the game's look
is: 124 classes (`ge_gen3player`, `ge_mesh`, `ge_texture`, materials, arenas, the HUD, lighting,
camera effects) and 23,757 collections, one per thing. `tools/attribdb.py` reads and edits it
(`classes`, `fields`, `list`, `get` with `--follow`, `set`, `export` and `import` as CSV, `check`,
`hash`); its docstring has the full layout. In short:

- **`attribdb.vlt`** is chunks (`Vers`, `StrN`, `DepN`, `DatN`, `ExpN`, `PtrN`): `ExpN` lists the
  exports in `DatN` (one `DatabaseLoadData`, a `ClassLoadData` per class, a `CollectionLoadData`
  per collection, typed by the hash of those names); `PtrN` lists every pointer, in either file,
  as a file offset, and the pointer's own bytes are 0 in the file.
- **`attribdb.bin`** is a `StrE` chunk of strings, then the data the pointers reach.
- **A class** has fields: key, type (the hash of its type's name), offset, size, count, flags
  (array, in the layout, static) and alignment. **A collection** has a parent, a layout (a struct
  with the class's layout fields, at their offsets) and entries for its other fields, each inline
  or a pointer to its value. A collection without an entry takes the field from its parent.
- **Names** are 32-bit hashes: Bob Jenkins' lookup2 from 0xABCDEF00, with case. The vault keeps
  its class names (124 of 124) but not field or collection names. The tool knows 236 of the 492
  field names (the rest show as hex) and finds 20,944 of the 23,757 collection names in the
  game's own files (the vault's strings, `bounce.db`, and the archives' entry names) and in the
  patterns the game's code builds names from (`font_%d_%d`, `team_remap_%d_%d`).

`check` decodes every value (61,609) and pointer (47,784), rebuilds both files and compares them
with the originals; an `export` and `import` of every class changes nothing. Edits are made in
place: every collection's layout and entry data are its own, so changing one changes nothing else.
So `set` can't add a collection or make an array longer than the room it has; new text goes at
the end of `attribdb.bin`, with a pointer entry for it.

Findings:

- The file in the three mods is the game's own, and the PS3 game's is the same byte for byte.
  johnz1's new players borrow an existing player's looks through `bounce.db`'s `AttribKey`, which
  names the player's `ge_gen3player` collection (`ReflectionKey`, the same name with `_r`, is the
  reflection's).
- **`ge_gen3player`** (779 collections) has `TexturePackCollection`, `Shoes`, `Jersey`, `Head`,
  `Body` (each a RefSpec: class and collection), `PlayerName`, `PlayerId`, an Int32 always 0, and
  `HeadScale`. Bodies are `ge_mesh` collections: `average_body_mesh`, `thin_`, `ripped_`, `fem_`,
  and the specials' (`roswell_`, `hulk_`, `ironman_`, `stickman_`, `mascot_`). Jerseys come in
  each body's cut and neck (`average_jersey_vneck_mesh`, `_tneck`, `_uneck`, `_vtab`) and a
  `legend` cut.
- **Uniforms**: the texture pack collection has a label set (`[away; home]`) and one
  `ge_gen3texturepack` per label: `Shoes`, `Jersey`, `Head_Rim`, `Head`, `Body`, each a
  `ge_texture` (`lal_current_home_cm`, `kobe_bryant_home_head_dif`) whose `FileRef` names the
  texture.
- Checked in game with a test mod: `HeadScale` 1.3 on Kidd, Nowitzki, James and Wade gave them
  big heads, `Body=thin_body_mesh` made James thin, and Wade's texture packs pointed at
  `dal_current_*_cm` put him in the Mavericks' uniform. Not yet checked in game: a changed Text
  value (new text) and the legend jersey cut on a player who has another.
- **Accessory colours** (`render_recolouring`, checked in game 2026-12-08). The game's code builds
  `team_remap_<team>_<kit>` (string at `0x820094EC`, in `sub_82260108`); kit 0 is away, 1 home.
  Its three Vector4 fields, named by guessing words against their keys, are the shader's
  `colourRemapR/G/B`: `Colour_Remap_Red` colours the arm sleeves, `Colour_Remap_Green` the knee
  bands and `Colour_Remap_Blue` the socks (red, green, blue, alpha from 0 to 1). The regions come
  from the uniform's colour mask texture. Collections named like a player's look (`lebron_james`,
  51 named and 4 not, parent `player`, white) override the team's colours for players with that
  `AttribKey`, in every kit. Changing every other collection (three unnamed ones under each
  team, 37 more under `team`, 4 under `0xeba03dde`) recoloured the crowd; which ones it reads
  wasn't narrowed down. This is what johnz1 couldn't find ("custom colors for away
  accessories", Memphis and Utah).
- **Jersey lettering** (`render_font_placement`, checked in game 2026-12-08): `font_<team>_<n>`
  (string at `0x820094CC`, built in `sub_82260088`; most teams have `n` 0 to 3, seven up to 9),
  under a team default (`dallas_5`) and a `jersey` root. Positions are UVs on the jersey texture.
  `0xd9aec148` is the front number (u, v with bigger lower, then width and height where bigger is
  narrower and shorter; Golden State's u is 5, past the texture's edge). `0xd6ed1d9a` is the back
  number (u, v with bigger higher, then negative width and height: the back is mirrored).
  `0xa2ce67e0` is the name (u, v with bigger higher, then letter spacing round the arch and the
  arch's radius; 1.5 times the radius flipped the name upside down). `Is_Name_Curved` arches it
  and `Name_Arc_Center` is the arch's centre (a bigger v, a tighter arch). The three hex names
  weren't found by guessing up to four words. The keys of both classes sit in tables at
  `0x82B24E3C` and `0x82B27BA0`, after each class's own key. johnz1 lists "the size and position
  of jersey numbers and letters" as something he can't change.

## Rules

- We ship code only: no EA files, no mods, no converted art, no PS3 keys.
- Mods are installed by the player from their own downloads, into their own copy.
- Each mod's saves stay apart: a save from one mod can unlock players that don't exist in another.

## What's needed to start

- Step 1 needs nothing new.
- Step 2 needed the mods' packages (in `game/mod-downloads`, never committed).
