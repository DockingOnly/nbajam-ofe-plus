# Mods

A mod is a folder in here holding only the game files it changes. The game reads them in place of
its own: it already checks for replacement files (the Xbox 360 title-update mechanism), and the
port points that at the chosen mod. Nothing in the game folder is copied or changed, and removing
a mod is deleting its folder.

## Playing a mod

Add a mod's `.zip` in the launcher (Mods > Add a mod, or drop it on the window): it goes in this
folder and is chosen for the next start. Or unzip it here yourself, and choose it in the game: Help and Options > Settings > MODS (the
tab shows once this folder holds a mod). The choice plays from the next start. Or set it in
`nbajam.toml` next to `nbajam.exe`:

```toml
mod = "1990s"
```

or start the game with `--mod=1990s`. Leave it empty to play the base game. The window title shows
which mod is running, and the game's Credits page (Help and Options > Credits) credits its author.

Each mod keeps its own progress in `Documents\nbajam\mods\<name>`, apart from the base game's
(`Documents\nbajam`): unlocks from one mod would make no sense in another. A PS3 mod imported
from now on keeps each version's progress apart too (`2020s_v6.00`), as on the PS3, where each
version is a game of its own and its saves don't carry over. Importing the version you already
have again keeps its progress.

## Importing a PlayStation 3 mod

The published NBA JAM: On Fire Edition mods (johnz1's 1990s, 2020s and Legends editions) are PS3
packages. Players add one in the launcher (Mods > Add a mod, or drop the files on the window), which
downloads the [mod tools](https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools)' latest release
and Python the first time. From the repository folder it is:

```
python tools/mod_import.py NBA_JAM_1990s_On_Fire_Edition_v1.1_by_johnz1.zip
```

The download's `.zip` as it is, its two `.pkg` files, or a folder holding them: `tools/ps3_pkg.py`
reads the packages directly (no RPCS3; an installed RPCS3 game folder still works too). This
writes `mods/1990s` with only what the mod changes, converted for this version (textures re-laid
for the Xbox 360's GPU), and `mods/1990s/import_report.txt` saying what was left out (the PS3's
own audio, shaders and icons). The mod's text stays its own, except the ONLINE ARENA and
LEADERBOARDS labels the PS3 mods blank out and the PS3's words for its own system
(PlayStation®Network, Online ID, "Press the L2 button"), which read as in the base game; the
report lists each one. The folder name, title, version and author come from the package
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
        textures/         pictures that replace the game's textures by name (optional)
```

`mod.toml` is optional and describes the mod:

```toml
name = "My Mod"
version = "1.0"
author = "you"
```

While the mod runs, its name and version show in the window title ("My Mod v1.0"), and its name
and author on the player's Discord status. The game's Credits page gets a section on top for it
("My Mod", "Created by you") unless the mod's own `data/common/config/credits.txt` already names
its author, as the PS3 mods' do.

Two more settings, both optional:

```toml
base = "2020s"          # this mod goes on top of mods/2020s
saves = "my-mod-v2"     # its progress goes in Documents\nbajam\mods\my-mod-v2
```

- **`base`**: a mod made of fixes or extras for another one holds only its own files and names
  the mod it goes on. Choosing it plays the base mod with its files on top; a file both have comes
  from this one. A base can have a base of its own (four deep at most).
- **`saves`**: the folder its progress goes in. Without it a mod keeps its base's progress, or
  for a mod with no base, uses its folder name. Change it in a new version whose saves wouldn't
  work with the last one's.

What can be replaced:

- **Any file of the game**, by putting a file of the same name at the same place under `data/`.
  Tested: game modes, front-end and in-game archives, the rosters database
  (`data/xenon/database/bounce.db`), the strings (`data/xenon/loc/eng_us.db`) and the boot
  screens.
- **New files** (ones the game doesn't have) only in `data/common`, `data/xenon/bigs`,
  `genbigs`, `config`, `fe` and `scrape`, and the roster-update archives
  (`rend_roster_update_big.ast`, `db_roster_update_big.ast`) at the top of the mod.
- **Any texture**, by a `.png` or `.dds` in `textures/` named after it (below).
- The game reads the mod when it starts, so restart it after changing a mod.

Files are replaced whole: an `.ast` archive in a mod must be a complete archive for this build.

### Finding what to change

```
python tools/mod_find.py kobe
python tools/mod_player.py show "Kobe Bryant"
```

`mod_find.py` looks for a word everywhere at once: textures (by the name `textures/` replaces
them by, with their size and archive), the attribute database's entries, `bounce.db`'s records
(players, teams, the Jam Store, Road Trip), the game's text and its file paths. `--only text`
(or `textures`, `looks`, `records`, `files`) narrows it.

`mod_player.py` puts one player together from the three places he's kept: his record in
`bounce.db` (team, number, height, ratings), his looks in `attribdb_big.ast` (body, head, jersey
cut, head size) and the textures his uniforms name (face, skin, jersey, shoes). `show` also says
who else wears each texture or shares his looks (the PS3 mods' new players borrow an existing
player's looks, so changing those changes both), and `export` writes his textures as PNGs named
for `textures/`:

```
python tools/mod_player.py export "Kobe Bryant" -o work
python tools/mod_player.py list --team LAL
```

A player is named as "First Last", part of it, his looks key (`kobe_bryant`) or his record
number. A face texture is a sheet of photos of the face (expressions and angles) that the game
switches between: edit every one. With `--mod 2020s` all three read a mod as the game does (its files over
its base's over the game's, and its `textures/`): `mod_player.py show "Luka Doncic" --mod 2020s`
shows the 2020s mod's Luka wearing Chris Kaman's looks, with the mod's face in them.

### Changing a texture

From the repository folder, with Python 3 (nothing else to install). Export the textures of the
archive that has it, as pictures named the way the game asks for them:

```
python tools/xenos_tex.py export game/extracted/data/xenon/fe/bounce/screens/menus/mainmenu.ast -o work
```

That writes `work/50b60717.png`, the main menu's tip banner. Edit it in any image editor and save
it in the mod's `textures/` folder under the same name:

```
mods/my-mod/textures/50b60717.png
```

The next time the game starts with the mod, it uses that picture in place of its own (the
folder is read once, at the first texture). In-game textures go by their names
(`data/xenon/bigs/ge_player_big.ast` holds `kobe_bryant_home_head_dif` and `dal_current_home_cm`);
front-end ones (`data/xenon/fe/...`) have none, so they go by eight hex digits that `export`
works out. `python tools/xenos_tex.py info ARCHIVE` lists an archive's
textures with their names and sizes, and `--only NAME` exports just one.

- **Size:** any, up to 8192 a side; it needn't match the original. A texture drawn across a
  shape (a jersey, a face) has to keep the original's layout, so scale it up rather than redraw
  it in another arrangement.
- **PNG** is stored uncompressed, 4 bytes a texel: fine for a few. For many or big textures,
  **DDS** (DXT1, DXT3 or DXT5) takes a quarter to an eighth of the memory:
  `python tools/xenos_tex.py dds work/50b60717.png -o mods/my-mod/textures/50b60717.dds` makes
  one (DXT5 when the picture has transparency, else DXT1). Paint.NET, GIMP and Photoshop's
  plug-ins write them too.
- **Only the full-size picture is used**: smaller versions in a DDS (mipmaps) are skipped, so a
  big, fine pattern can shimmer where the game draws it small.
- **Subfolders** are fine (`textures/jerseys/dal_current_home_cm.png`); a name must be in the
  folder once.
- **Finding a texture's name in game:** `nbajam.exe --log_textures=true` writes each texture's
  name and size to the log as the game loads it, and each one a mod replaces.
- A mod with a `base` gets its base's textures too; its own wins where both have one.

#### Inside an archive

If a texture doesn't change through `textures/` (`--log_textures=true` doesn't list it), or for
a mod that must also play in older versions of the port, change it inside its archive and put the
archive in the mod:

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

### Changing rosters, ratings, the Jam Store and Road Trip

Teams, players, ratings, the Jam Store, Road Trip and Remix are tables in
`data/xenon/database/bounce.db`; the game's text is in `data/xenon/loc/eng_us.db`. Both are EA
TDB databases, which `tools/tdb.py` reads and writes (Python 3.11+, nothing to install). Start
from a copy in your mod: the game's own, or the mod's you build on.

```
mkdir mods\my-mod\data\xenon\database
copy game\extracted\data\xenon\database\bounce.db mods\my-mod\data\xenon\database\
python tools/tdb.py dump mods/my-mod/data/xenon/database/bounce.db
python tools/tdb.py dump mods/my-mod/data/xenon/database/bounce.db --table player --limit 5
```

`dump` lists the tables and their fields with each number's range; with `--table` it prints the
records too. Table and field names come from the game's `bounce-meta.xml` (found in
`game/extracted` by itself); the four-letter short names (`mCJj`, `drTv`) work as well. Then
change what you want:

```
python tools/tdb.py find mods/my-mod/data/xenon/database/bounce.db "Bibby"
python tools/tdb.py set mods/my-mod/data/xenon/database/bounce.db player LastName=Bibby Rating_Speed=9 Rating_3PT_Shooting=10
python tools/tdb.py set mods/my-mod/data/xenon/database/bounce.db team Abbreviation=CHA Name=Hornets
```

The record is a number (`player 2`) or the first one with a field's value (`LastName=Bibby`).
For many changes, `export` a table to a CSV file, edit it in a spreadsheet, and `import` it:

```
python tools/tdb.py export mods/my-mod/data/xenon/database/bounce.db player -o players.csv
python tools/tdb.py import mods/my-mod/data/xenon/database/bounce.db player players.csv
```

Only the cells you changed are written. `python tools/tdb.py diff GAME_FILE MOD_FILE` lists what a
mod changed, record by record (strings by id). Useful tables:

- **`team`**: `City`, `Name`, `Abbreviation`, `PrimaryColour` and `SecondaryColour` (0xRRGGBB as
  a number), `Overall`, `Unlocked`.
- **`player`**: `FirstName`, `LastName`, `TeamId`, `JerseyNum`, `Height` (inches), `Weight`,
  birth date, the `Rating_*` fields, `Tendency_*`, `Unlocked`. `AssetID`, `AttribKey` and
  `SpeechID` point at the player's art, attributes and commentary in the game's archives, so a
  new face or voice takes more than this file.
- **`storeitems`**: the Jam Store's items, with `Cost`, `Unlocked` and `Purchased`.
- **`roadtripgames`**: each Road Trip game's opponent (`CPUTeamID`), `Skill` (0 to 3) and
  `Tier`; `classicschedule` has `Difficulty` for the classic campaign.

Each number must be within the range `dump` shows (the game's own limits, from the meta XML);
`--ignore-range` lets a value outside it through as long as it fits the field's bits. Records can
be added with `add` (`--copy ROW` starts from an existing one), but the game has fixed limits of
its own: 67 teams, for one.

Text works the same way. A string is found by its `stringid`:

```
python tools/tdb.py set mods/my-mod/data/xenon/loc/eng_us.db LanguageStrings stringid=TXT_ONLINE_ARENA "sourcetext=ONLINE ARENA"
```

New strings can be added too, for your own screens to use:

```
python tools/tdb.py add mods/my-mod/data/xenon/loc/eng_us.db LanguageStrings stringid=TXT_MY_MOD_TITLE "sourcetext=My Mod"
```

The game finds a string by `hashid`, a hash of `stringid` that `tdb.py` works out for you, so
`hashid` is never set by hand, and the records are kept in `hashid` order as the game's own
file is (so record numbers can change when you add or rename a string). Ids are matched without
case: `TXT_My_Line` and `TXT_MY_LINE` are the same string to the game, and `tdb.py` refuses a
second one. The strings' CSV `import` matches rows by `stringid`, so a row with a new id adds a
string. A character the database's compression table lacks (an accented letter, say) gets a new
table built for all the strings. `python tools/tdb.py check FILE` tells whether a file reads and
writes back intact, and notes a `hashid` that isn't its `stringid`'s hash (the game wouldn't find
that string); `python tools/tdb.py sort FILE` puts it right.

### Changing how players look

What each player's model is made of (body, head, jersey cut, shoes, head size) and which uniform
textures they wear are in `data/xenon/bigs/attribdb_big.ast`, EA's attribute database.
`tools/attribdb.py` reads and edits it (Python 3, nothing to install). Start from a copy in your
mod:

```
mkdir mods\my-mod\data\xenon\bigs
copy game\extracted\data\xenon\bigs\attribdb_big.ast mods\my-mod\data\xenon\bigs\
```

A player's entry is named by `AttribKey` in `bounce.db`'s `player` table (`dwayne_wade`; the one
ending in `_r` is his reflection on the floor). `list` finds names, `get` shows a player, and
`--follow` shows what the values point to, here his two uniforms (away, then home):

```
python tools/attribdb.py list mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player wade
python tools/attribdb.py get mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player dwayne_wade
python tools/attribdb.py get mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player dwayne_wade TexturePackCollection --follow 2
```

Then change what you want. A bigger head and a thinner body, then the Mavericks' uniforms on
the two texture packs `--follow` showed:

```
python tools/attribdb.py set mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player dwayne_wade HeadScale=1.3 Body=thin_body_mesh
python tools/attribdb.py set mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3texturepack 0x225fe9ba Jersey=dal_current_away_cm
python tools/attribdb.py set mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3texturepack 0x4c9a4007 Jersey=dal_current_home_cm
```

- **`Body`**: `average_body_mesh`, `thin_body_mesh`, `ripped_body_mesh`, `fem_body_mesh`, and the
  specials' (`roswell_`, `hulk_`, `ironman_`, `stickman_`, `mascot_`).
- **`Jersey`**: the cut and neck, to go with the body: `average_jersey_vneck_mesh`, `_tneck`,
  `_uneck`, `_vtab`, `average_legend_jersey_mesh`, and the same for `thin_` and `ripped_`.
- **`Head`**, **`Shoes`**: meshes too (`list FILE ge_mesh shoe` shows the shoes).
- **`HeadScale`**: the head's size, about 0.65 for most players.
- **The uniform** (`ge_gen3texturepack`): `Jersey` (a team's `<team>_current_away_cm` and
  `_home_cm`), `Shoes`, and the player's `Head` and `Body` skin textures.

`python tools/attribdb.py list FILE ge_mesh jersey` (or any word) shows what there is to choose
from, and `fields FILE CLASS` shows a class's fields. For many players, `export` the class to a
CSV file, edit it in a spreadsheet and `import` it; only the values you changed are written:

```
python tools/attribdb.py export mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player -o players.csv
python tools/attribdb.py import mods/my-mod/data/xenon/bigs/attribdb_big.ast ge_gen3player players.csv
```

Entries are changed in place: new ones can't be added, so a player your mod adds borrows an
existing entry through his `AttribKey` (change that entry if no one else in your mod uses it).
Names the tool doesn't know show as hex (`0x225fe9ba`) and are given that way.
`python tools/attribdb.py diff GAME_FILE MOD_FILE` lists every value a mod changed (add class
names to see only those), and `python tools/attribdb.py check FILE` tells whether a file reads
and writes back intact. The textures themselves (`kobe_bryant_home_head_dif`,
`dal_current_home_cm`) are changed as in "Changing a texture" above.

### Checking a mod

```
python tools/mod_check.py mods/my-mod
```

Lists what would stop the mod working before you play it: a `mod.toml` that doesn't read or
names a `base` that isn't there; an archive, database or XML file the game can't read; a texture
whose name no texture has (a misspelling replaces nothing, without a word in game), or a DDS in a
format the game doesn't take. It notes the files that are new rather than replacing one of the
game's, and ones the same as the game's, and ends with what the mod changes in the databases
(how many players, teams and strings, which looks), against its base or the game. It reads the game from `game/extracted` (or `game/` in a release folder); `--game DIR`
names another.

### Sharing a mod

```
python tools/mod_pack.py mods/my-mod
```

Checks the mod as above, then writes `my-mod-1.0.zip` (the version from `mod.toml`; `-o DIR` puts
it elsewhere): one folder, `my-mod`, with `mod.toml`, `data/`, `textures/` and any notes (`.txt`,
`.md`) at its top. Files the same as the game's (or as the base mod's) are left out, and so is
what the game doesn't read (a `.psd` next to the textures). Players add the zip with the
launcher's Add a mod, which copies it into `mods/my-mod` as it is and chooses it, or unzip it
into their `mods` folder; from a command line `python tools/mod_import.py my-mod-1.0.zip` does
the same.

Add a mod takes any zip with a mod in it: a folder holding `mod.toml`, `data/` or `textures/`,
at the zip's top (the mod is then named after the zip) or up to three folders down (a GitHub
"Download ZIP" of a repository with `mods/my-mod`). A zip may hold several mods, a mod and its
base say; a mod whose `base` is neither in the zip nor in the player's `mods` folder isn't added,
and the player is told to add the base first. File names that would land outside the mod's
folder stop it, with nothing written. A mod imported from a PS3 mod is that mod's author's work:
`mod_pack.py` says so, and sharing it is their call.

Mods are never part of this repository: only this README is. Everything else in this folder is
ignored by git.
