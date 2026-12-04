# Mods

A mod is a folder in here holding only the game files it changes. The game reads them in place of
its own: it already checks for replacement files (the Xbox 360 title-update mechanism), and the
port points that at the chosen mod. Nothing in the game folder is copied or changed, and removing
a mod is deleting its folder.

## Playing a mod

Put the mod's folder here and choose it in the game: Help and Options > Settings > MODS (the
tab shows once this folder holds a mod). The choice plays from the next start. Or set it in
`nbajam.toml` next to `nbajam.exe`:

```toml
mod = "1990s"
```

or start the game with `--mod=1990s`. Leave it empty to play the base game. The window title shows
which mod is running.

Each mod keeps its own progress in `Documents\nbajam\mods\<name>`, apart from the base game's
(`Documents\nbajam`): unlocks from one mod would make no sense in another.

## Importing a PlayStation 3 mod

The published NBA JAM: On Fire Edition mods (johnz1's 1990s, 2020s and Legends editions) are PS3
packages. To use one:

1. Install both of its `.pkg` files with [RPCS3](https://rpcs3.net) (File > Install Packages,
   or `rpcs3.exe --installpkg <file>`). They land in `rpcs3/dev_hdd0/game/<title id>`.
2. Convert it, from the repository folder:

   ```
   python tools/mod_import.py <rpcs3>/dev_hdd0/game/NPUB19910 --id 1990s
   ```

   This writes `mods/1990s` with only what the mod changes, converted for this version
   (textures re-laid for the Xbox 360's GPU), and `mods/1990s/import_report.txt` saying what was
   left out (the PS3's own audio, shaders and icons).
3. Play it with `mod = "1990s"`.

## Making a mod

```
mods/
    my-mod/
        mod.toml
        data/
            common/...    files laid out exactly as in the game's own data/common
            xenon/...     and data/xenon
```

`mod.toml` is optional and only describes the mod:

```toml
name = "My Mod"
version = "1.0"
author = "you"
```

What can be replaced:

- **Any file of the game**, by putting a file of the same name at the same place under `data/`.
  Tested: game modes, front-end and in-game archives, the rosters database
  (`data/xenon/database/bounce.db`), the strings (`data/xenon/loc/eng_us.db`) and the boot
  screens.
- **New files** (ones the game doesn't have) only in `data/common`, `data/xenon/bigs`,
  `genbigs`, `config`, `fe` and `scrape`, and the roster-update archives
  (`rend_roster_update_big.ast`, `db_roster_update_big.ast`) at the top of the mod.
- The game reads the mod when it starts, so restart it after changing a mod.

Files are replaced whole: an `.ast` archive in a mod must be a complete archive for this build.
`tools/bgfa.py` lists, extracts and checks archives; `tools/xenos_tex.py` converts textures (see
[docs/MODS.md](../docs/MODS.md)).

Mods are never part of this repository: only this README is. Everything else in this folder is
ignored by git.
