# Discord Rich Presence

The game shows what the player is doing on their Discord profile (`src/nbajam_discord.cpp`). It
talks to the Discord app on the same PC through its local pipe, as the application
**NBA Jam OFE+** (Application ID `1579921350276022374`, in the code as `kClientId`). The player
turns it off with `discord_presence = false`.

## The application's art

Upload these in the Developer Portal under Rich Presence > Art Assets, with these names (the code
uses the names):

| Asset | File | Shown |
|---|---|---|
| `logo` | [logo.png](logo.png) | The large image, always. Also the application's App Icon |
| `online` | [online.png](online.png) | Small badge in an Online Arena lobby or match |
| `roadtrip` | [roadtrip.png](roadtrip.png) | Small badge in Road Trip |
| `mod` | [mod.png](mod.png) | Small badge while a mod runs (not online or Road Trip) |

All are 1024 x 1024, the size Discord recommends, and the project's own art (none of the
game's). `python tools/make_discord_art.py` draws them again from the launcher icon's design
(`tools/make_icon.py`).

## What it shows

The first line is what the player is doing: "In the menus", "JAM NOW: choosing teams",
"JAM NOW: in a match", "Road Trip: paused", "JAM NOW: halftime", "JAM NOW: match over",
"How to Play: in a lesson", and with online play "Online Arena: in the lobby". The second line is a
running mod with its author. The time counts from the start of the match, or of the session
outside matches. Other people also see a **Get NBA Jam OFE+** button linking to this repository.

It follows the front end's screens: a match is the screen staying empty for 2 seconds after a
loading screen; the mode is the screens before it (Road Trip's hub, JAM NOW's side select, How
to Play). Changes go out at most every 4 seconds; the log has a `discord:` line for each.
