# Mod support: plan

Goal: play the community's NBA JAM: On Fire Edition mods in this port, keep each mod's progress
apart from the base game's, and make it easy to make new ones. The mods that exist today are
johnz1's **1990s**, **2020s** and **Legends** editions, made for the PlayStation 3 version and
published as PS3 `.pkg` packages.

Status (2026-12-02): **step 1 done** (`src/nbajam_mods.cpp`, [mods/README.md](../mods/README.md)); steps 2-5 planned. Sizes as in the [roadmap](../ROADMAP.md): **S** days,
**M** weeks.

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

What the game checks on `UPDATE:`: every folder it reads from the base game, except
`data/xenon/audio/aems_streams` (streamed audio). Measured with a mod holding an empty copy of all
88 game folders, traced from start-up into a match. It also looks for `fe_big.ast`,
`db_roster_update_big.ast` and `rend_roster_update_big.ast` at the drive's root (the last two look
like what EA's roster updates used). Files are opened relative to their folder, so the log names
folders, not files. Archives are read from the mod too: copies of the title-logo archives in a
mod were loaded (frame copies under the other frames' names crashed it right there, an identical
copy did not).

One catch: path settings in `nbajam.toml` are read *after* the SDK fixes its paths, so only the
command line can set `update_data_root`. Our app sets it in `OnConfigurePaths`, loading
`nbajam.toml` there itself (`rex::cvar::LoadConfig`) to read its own `mod` setting.

---

## Layout

```
nbajam.exe, nbajam.toml
mods/
    1990s/
        mod.toml            name, version, author, description, made_from (e.g. "PS3 v2.0")
        data/common/...     only the files this mod changes, in the game's own layout
        data/xenon/...
        textures/           optional: loose .dds replacements (step 3)
Documents\nbajam\
    <xuid>\584111EC\...     base game saves, as now
    cache\                  shader cache, shared by all mods
    mods\1990s\<xuid>\...   each mod's own saves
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

### 2. Importing PS3 mods · M

- `tools/bgfa.py`: list, extract and rebuild `BGFA1.05` archives (header, entry table, names,
  compression). Also needed for M7's asset tools, so built as a general tool.
- `tools/mod_import.py <USRDIR> --id 1990s`:
  - map `data/ps3/...` to `data/xenon/...`;
  - copy only files that differ from the base game (by hash), so a mod folder holds what the mod
    changes and nothing else;
  - copy databases and XML unchanged;
  - convert each `.ast` that differs: copy non-texture entries, rewrite texture entries from the
    PS3 header to a linear `XPR2` header (base mip only at first), rebuild the archive;
  - leave out PS3-only files (`.gtf` boot textures, PS3 save icons) and report them;
  - write `mod.toml`.
- **Input is an already extracted `USRDIR`.** We don't put the PS3 package key in this repo: the
  player extracts the `.pkg` with a PS3 package tool or RPCS3's installer. (Revisit if that is
  too much to ask; it is a legal question, not a technical one.)
- Texture details to settle against real files: which XPR2 formats the game accepts for linear
  DXT, pitch padding, whether mips can be kept later.

**Done when:** each of the three published mods imports and its title screen, menus, team select
and a match look right.

### 3. Loose texture replacement · M

For making mods without rebuilding archives: `mods/<id>/textures/<name>.dds` replaces the texture
of that name when the game loads it.

- Wrap `sub_823FC250` (weak-symbol override, as the game logger does): before the game reads the
  blob, if the mod has a `.dds` for it, build a linear `XPR2` blob from it. Needs the texture's
  name at that point (from the caller or the archive entry) and memory for a larger blob; work
  both out in the disassembly.
- Watch for the COFF rule found in M3: callers in the same generated file as the function skip
  the override. If that bites, use the codegen's mid-function hooks instead.
- `tools/bgfa.py export` writes `.dds` from the base game for people to edit.

**Done when:** a `.dds` dropped into a mod's `textures/` shows in game without touching an archive.

### 4. Stand-in art · S

Only if imported mods turn out to miss art the base game has (openjam saw crashes from that):
where the game's resource lookup fails (`sub_823678B4` in openjam's notes), fall back to the
base game's resource and log what was missing.

### 5. Choosing a mod in the game · M

- An overlay list (the SDK's ImGui, in the game's own fonts) opened with a controller combination
  and a key, showing the installed mods; choosing one saves the choice and restarts the game into
  it. Simpler than rewriting the front end, and doesn't change EA's screens.
- Later, if wanted: the list in the JAMnet panel, which needs the Apt front-end tools (M7).
- The M9 launcher gets a mod list and an "install mod" button calling `mod_import.py`.

## Rules

- We ship code only: no EA files, no mods, no converted art, no PS3 keys.
- Mods are installed by the player from their own downloads, into their own copy.
- Each mod's saves stay apart: a save from one mod can unlock players that don't exist in another.

## What's needed to start

- Step 1 needs nothing new.
- Step 2 needs at least one mod's package or extracted `USRDIR` to test against.
