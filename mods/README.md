# Mods

A mod is a folder in here holding only the game files it changes. The game reads them in place of
its own: it already checks for replacement files (the Xbox 360 title-update mechanism), and the
port points that at the chosen mod. Nothing in the game folder is copied or changed, and removing
a mod is deleting its folder.

## Playing a mod

Add a mod's `.zip` in the launcher (Mods > Add a mod, or drop it on the window): it goes in this
folder and is chosen for the next start. Or unzip it here yourself, and choose it in the game:
Help and Options > Settings > MODS > EDITION (the tab shows once this folder holds a mod;
ORIGINAL is the base game). Back out to the main menu and the game restarts into it. Or set it
in `nbajam.toml` next to `nbajam.exe`:

```toml
mod = "1990s"
```

or start the game with `--mod=1990s`. Leave it empty to play the base game. The window title shows
which mod is running, and the game's Credits page (Help and Options > Credits) credits its author.

Each mod keeps its own progress in `Documents\nbajam\mods\<name>`, apart from the base game's
(`Documents\nbajam`): unlocks from one mod would make no sense in another. An imported PS3 mod
keeps each version's progress apart too (`2020s_v6.00`), as on the PS3, where each version is a
game of its own and its saves don't carry over. Importing the version you already have again
keeps its progress.

## Importing a PlayStation 3 mod

The published NBA JAM: On Fire Edition mods (johnz1's 1990s, 2020s and Legends editions) are PS3
packages. Add the download's `.zip` in the launcher the same way: it downloads the
[mod tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools)' latest release and Python
the first time, and converts the mod for this version. From the repository folder it is:

```
python tools/mod_import.py NBA_JAM_1990s_On_Fire_Edition_v1.1_by_johnz1.zip
```

That writes `mods/1990s` with only what the mod changes, and `mods/1990s/import_report.txt`
saying what was left out (the PS3's own audio, shaders and icons) or put back (the ONLINE ARENA
and LEADERBOARDS labels the PS3 mods blank out, and the PS3's words for its own system).

It also makes the commentary say the mod's names where the game's clips can
(`tools/mod_commentary.py`, johnz1's idea): Anthony Davis is "Davis" and never "Baron Davis
with", and the Charlotte Hornets are "Charlotte" and "Hornets", never the Bobcats. A mod added
before this has its names fixed with `python tools/mod_commentary.py write legends` (the mod's
folder name).

## Making a mod

The guide is the [NBA Jam OFE+ Mod Tools README](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools#readme):
the folder's layout and `mod.toml`, finding what to change, rosters and ratings, the game's text,
how players look, textures, checking a mod and sharing it as one zip.

The tools are developed here, in [`tools/`](../tools), and released from that repository:
`tools/sync_mod_tools.ps1` copies them over and runs `tools/test_mod_tools.py` on the copies
([docs/DEVELOPING.md](../docs/DEVELOPING.md)). The guide is written for a player's folder, where
the game is in `game`; here it is in `game/extracted`. The tools find either, so the guide's
commands work from the repository folder with `game/data/...` read as `game/extracted/data/...`.
Change the guide in that repository, not here.

Mods are never part of this repository: only this README is. Everything else in this folder is
ignored by git.
