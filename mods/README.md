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
packages. Players add one in the launcher (Mods > Add a mod, or drop the files on the window). From
the repository folder it is:

```
python tools/mod_import.py NBA_JAM_1990s_On_Fire_Edition_v1.1_by_johnz1.zip
```

The download's `.zip` as it is, its two `.pkg` files, or a folder holding them: `tools/ps3_pkg.py`
reads the packages directly (no RPCS3; an installed RPCS3 game folder still works too). This
writes `mods/1990s` with only what the mod changes, converted for this version (textures re-laid
for the Xbox 360's GPU), and `mods/1990s/import_report.txt` saying what was left out (the PS3's
own audio, shaders and icons). The folder name, title, version and author come from the package
(`--id`, `--name`, `--author` to choose them); `--force` replaces a mod already there. Play it with
`mod = "1990s"`.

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

While the mod runs, its name, version and author show in the window title ("My Mod v1.0 - a mod
by you"), and its name and author on the player's Discord status.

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

### Changing a texture

From the repository folder, with Python 3 (nothing else to install). For example the main menu's
tip banner, the only texture of `fe/bounce/screens/menus/mainmenu.ast`:

```
python tools/bgfa.py extract game/extracted/data/xenon/fe/bounce/screens/menus/mainmenu.ast -o work
python tools/xenos_tex.py export work/id_00000007.xpr
```

Edit `work/id_00000007.png` in any image editor (keep its size, save as an 8-bit PNG), then:

```
python tools/xenos_tex.py import work/id_00000007.png --like work/id_00000007.xpr -o work/id_00000007.xpr
python tools/bgfa.py rebuild game/extracted/data/xenon/fe/bounce/screens/menus/mainmenu.ast work -o mods/my-mod/data/xenon/fe/bounce/screens/menus/mainmenu.ast
```

`import` keeps the original's format, mip count and settings (`--format argb8` stores it
uncompressed, `--resize` scales a PNG of another size); `rebuild` takes the archive and puts in
the entries the folder has changed, so the folder may hold only those. In-game archives
(`data/xenon/bigs/*.ast`) name their textures (`work/CITYSCAPE_DIF.xpr`); front-end ones
number them. `python tools/bgfa.py list ARCHIVE` shows what an archive holds. Converting textures
takes a few seconds for big ones: the tools are plain Python.

Mods are never part of this repository: only this README is. Everything else in this folder is
ignored by git.
