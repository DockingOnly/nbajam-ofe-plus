# Mods

A mod is a folder in here holding only the game files it changes. The game reads them in place of
its own: it already checks for replacement files (the Xbox 360 title-update mechanism), and the
port points that at the chosen mod. Nothing in the game folder is copied or changed, and removing
a mod is deleting its folder.

## Playing a mod

Put the mod's folder here and choose it in `nbajam.toml` next to `nbajam.exe`:

```toml
mod = "1990s"
```

or start the game with `--mod=1990s`. Leave it empty to play the base game. The window title shows
which mod is running.

Each mod keeps its own progress in `Documents\nbajam\mods\<name>`, apart from the base game's
(`Documents\nbajam`): unlocks from one mod would make no sense in another.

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

- **Any file in any folder of `data/common` and `data/xenon`**, by putting a file of the same
  name at the same place. Tested: a game-mode file (`data/common/gamemode/fgm_std_2v2.xml`)
  changes the game, and front-end archives (`data/xenon/fe/bounce/parts/logo/*.ast`) are read
  from the mod.
- **Not** `data/xenon/audio/aems_streams` (streamed audio): the game never checks that folder.
- The game looks for replacements when it starts, so restart it after changing a mod.

Files are replaced whole: an `.ast` archive in a mod must be a complete archive for this build.
Importing the PlayStation 3 mods and tools for editing archives are the next steps (see
[docs/MODS.md](../docs/MODS.md)).

Mods are never part of this repository: only this README is. Everything else in this folder is
ignored by git.
