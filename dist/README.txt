NBA Jam OFE+
============

NBA Jam OFE+ is a native PC port of NBA JAM: On Fire Edition (Xbox 360, Xbox Live
Arcade, 2011). It contains no game code or data: you need your own copy of the
game's Xbox Live Arcade package. The launcher builds the PC version from your copy,
on your PC. Nothing is uploaded.

This release plays the whole offline game: JAM NOW, Road Trip and JAM Central, for
up to four players, with video settings in the game, achievements, PlayStation
button prompts, button remapping, mods and Discord status. Online play isn't in
it: the game's Xbox LIVE and EA servers are gone. To play with friends over the
internet anyway, stream the game with Parsec (parsec.app, free): each friend's
controller joins your game as a local player. Steam Remote Play Together doesn't
work, since Steam doesn't offer it for non-Steam games.

If you find a bug, click "Report a problem" at the top of the launcher: it saves one
zip with the game's logs, your settings and your PC's details to attach to a report.

Setup
-----
1. Unzip this folder somewhere you can write to (not Program Files), such as
   Documents or another drive.
   Tip: before unzipping, right-click the downloaded zip, choose Properties, tick
   "Unblock" and click OK. Then Windows SmartScreen doesn't warn about the launcher.
   (Otherwise click "More info", then "Run anyway": the launcher isn't code-signed.)
2. Run "NBA Jam OFE+ Launcher.exe".
3. Drop your game onto the launcher window, or use "Browse for file" / "Choose
   folder". Any of these works:
     - the whole "584111EC" folder,
     - the package file inside 584111EC\000D0000\ (its name is a long string of
       letters and digits),
     - an already unpacked copy (a folder with default.xex in it).
   A package next to the launcher is found on its own. The launcher checks that
   it's the version the port was made for (title 584111EC, package version 2).
4. Click "Build game". The launcher unpacks your copy into a "game" folder,
   recompiles it and builds nbajam.exe. This takes about 5-30 minutes, once, and
   you can keep using your PC meanwhile.
   The game is compiled with Microsoft's free C++ Build Tools. If they aren't
   installed, the launcher installs them first: Windows asks for permission and
   Microsoft's installer shows its progress (about 3 GB to download, about 8 GB on
   disk). The build also needs about 4 GB free on your system drive while it runs.
5. Click Tip Off. Afterwards you can also start nbajam.exe directly.

If the build stops, the launcher shows why. "Try again" picks up where it stopped;
the full log is logs\build.log.

Keep the "buildkit" folder: the launcher needs it to rebuild the game, for example
after an update.

Updates
-------
The launcher asks GitHub for a new release when it opens (at most twice a day) and
shows "Version X is out" when there is one; "Check for updates" at the top asks
right away. "Update now" downloads the release, checks it against the checksum
GitHub lists, installs it in this folder and restarts the launcher, which then
offers to rebuild the game (5-30 minutes). Your game folder, nbajam.toml, mods and
saves stay as they are, and the game you built keeps working until you rebuild.
To stop the automatic check, set "CheckForUpdates": false in launcher.json.
Updating by hand works too: unzip the new release over this folder and click
Update now on the launcher's main screen to rebuild.

RecompLauncher
--------------
The release also works in RecompLauncher (recomplauncher.com). Its Easy Setup asks
for your package, offers to install Microsoft's Build Tools (tick them; Windows asks
for permission), builds the game and then starts it with Play. Video settings show on
the game's page there, and your saves, achievements and settings stay in the game's
folder (recompdata), where RecompLauncher backs them up.

Controls
--------
Xbox and PlayStation controllers work, up to four, also while Steam is running.
The keyboard plays as controller 1 alongside the first pad: Return = START,
Space = A, Backspace = B, L = X, P = Y, WASD = left stick (keybind_* settings in
nbajam.toml change them).

DS4Windows, DSX, reWASD and Steam Input can make Windows show one controller
twice: the pad and a virtual copy. The game notices after a few button presses
and plays both as one player (the log says "copies every press of"), instead of
your pad playing as two. input_merge_mirrored_pads = false in nbajam.toml turns
this off.

To remap a controller's buttons, set remap_pad1 .. remap_pad4 in nbajam.toml, for
example remap_pad1 = "a=b, b=a" swaps A and B on controller 1.

Settings
--------
Press F1 in the game, or Back + Start together on a controller, for the settings
menu. Display: Window, VSync, Picture shape and Frame rate. Graphics: a quality
preset, Resolution, Anti-aliasing and Texture filtering. Game: the Edition (when
there are mods), the Intro, Button prompts and Discord status. Mouse, keyboard or
controller work it (LB / RB switch tabs, B closes). Changes are saved to nbajam.toml
next to nbajam.exe at once ("Settings file" in the launcher opens it). Settings
marked Next start apply when the game starts again; Restart now (under Game) does
that at once.

Resolution 1440p renders at 2560x1440 instead of 1280x720, and 2160p at 3840x2160.
Frame rate runs the game at 60 (the console's), 120, 144 or your display's refresh
rate, at the game's normal speed: a match lasts as long at 144 fps as at 60.
Match display follows a frame cap set in your graphics driver when that's lower than
the refresh rate (G-SYNC setups often cap a few fps under it), so every frame
reaches the screen.
Press F3 in-game to show the frame rate.
VSync On (the default) never tears: each frame waits for the display. Off shows
frames the moment they're ready, which can tear on a display without G-Sync or
FreeSync.
On a display without G-Sync or FreeSync, display_frame_sync = true in nbajam.toml
also starts each frame on the display's own refresh, for the evenest motion.

If a video setting stops the game from starting: if the game doesn't reach its main
menu after you change a restart setting, the next start goes back to the previous
values on its own. To put every video setting back to its default, hold Shift (or
LB + RB on a controller) while the game starts, or click "Reset video settings" in
the launcher.

skip_intro = true in nbajam.toml skips the EA SPORTS movie and the logo screens.
button_prompts = "playstation" or "xbox" picks the button prompts; "auto", the
default, shows PlayStation buttons when a PlayStation controller is connected as
the game starts.

Discord: while the Discord app runs on your PC, your Discord profile shows that
you're playing NBA Jam OFE+, what you're doing (the menus, a JAM NOW or Road Trip
match, paused, halftime), a running mod with its author, and for how long.
discord_presence = false in nbajam.toml turns it off.

Your name: the name button beside the mod button in the launcher sets player 1's
name in the game, from the next start (player_name in nbajam.toml). Letters,
digits and single spaces, up to 15 characters; without one the game says "User".

Performance
-----------
Press F9 to see how the game runs: a frame counter, then a window with
frame times, pacing and input latency, then nothing. Settings > Display
has the same choice, and keeps it for the next start.

Achievements
------------
Press F7 in the game, or choose the Achievements icon in its menus, to see them.
Unlocks pop up as they happen and are saved in Documents\nbajam.

Started from RecompLauncher, the game also reports them to its Recomp Achievements:
the launcher shows the unlock popup (instead of the game's own) and counts them
toward Mastered and your profile there. Achievements you had before are sent as
earlier unlocks. While a mod is running, unlocks count as Casual there, since a mod
can change the rules.

Mods
----
A mod is a folder in the "mods" folder next to nbajam.exe, holding only the game
files it changes. Choose one in the launcher (the button under Tip Off), where it
plays from the next start, or in the game's settings menu (F1 > Game > Edition,
then Restart now). Original is the game as it shipped. Each mod keeps its own saves, in
Documents\nbajam\mods. Removing a mod is deleting its folder; your game files are
never changed. A mod's author is credited on the game's Credits page (Help and
Options > Credits).

The published NBA JAM: On Fire Edition mods (johnz1's 1990s, 2020s and Legends
editions) are PlayStation 3 packages. To add one, open Mods in the launcher and
click Add a mod, then pick the .zip you downloaded (or both of its .pkg files).
You can also drop them on the launcher window. The first time, the launcher
downloads the mod tools and Python (about 11 MB, into the tools and python
folders); after that it only checks for newer tools. Adding a mod takes about two
minutes, and the new mod is chosen for the next start. The launcher reads the
packages itself, so RPCS3 isn't needed, and it writes mods\<name> with only what
the mod changes, converted for this version, plus import_report.txt saying what it
left out. Adding a mod again replaces it. Each version of a mod keeps its own
saves, as on the PS3, so a newer version starts fresh and the older one's progress
stays where it was. From a command line, after the first Add a mod:
     python\python.exe tools\mod_import.py <the mod's .zip or .pkg files>
Mods are made from your own downloads, in your own copy: none come with the port.

A mod made for NBA Jam OFE+ (a .zip with a mod.toml, data or textures folder in it)
is added the same way: Add a mod, or a drop on the launcher. It is copied as it is,
in a moment. A mod that goes on top of another needs that one added first.

Making your own mods: the mod tools (textures, archives, rosters, how players look,
and a checker) are released on their own, with a guide:
     https://github.com/DockingOnly/nbajam-ofe-plus-mod-tools

Known issues
------------
- At 240 fps the halftime screen can miss a single button press. Press again if
  it doesn't move on.
- A fixed Frame Rate above a frame cap set in your graphics driver (144 under a
  138 cap) can't show every frame. Pick Display there: it follows the cap.
- The launcher isn't code-signed, so SmartScreen may warn about it. See the Unblock
  tip in Setup step 1. The game itself is built on your PC and never gets the
  warning.

Licenses are in the licenses folder.

Legal
-----
This is an unofficial fan project. It is not affiliated with or endorsed by
Electronic Arts, EA Sports, the NBA or Microsoft. NBA JAM: On Fire Edition and all
of its assets belong to Electronic Arts; NBA and team names and logos are
trademarks of NBA Properties, Inc. No game files are included.
