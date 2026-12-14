# Discord Rich Presence

The game shows what the player is doing on their Discord profile (`src/nbajam_discord.cpp`). It
talks to the Discord app on the same PC through its local pipe, as the application
**NBA Jam OFE+** (Application ID `1581822550818685011`, in the code as `kClientId`). The player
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

All are 1024 x 1024, the size Discord recommends. `logo.png` is hand-made art, not drawn by a
script: `python tools/make_discord_art.py` draws the three badges again from the launcher icon's
design (`tools/make_icon.py`), but it also writes its own `logo.png` over this one, so put the
logo back from git after running it.

**Rich Presence Invite Image** (the same page, top): [invite.png](invite.png), the banner on chat
invites: the logo over an arena and court. The portal takes exactly 1024 x 576 (16:9), PNG, JPG
or WEBP, under 10 MB; this one is a PNG of about 0.9 MB. `python tools/make_discord_invite.py`
draws it again from `logo.png` (seeded, so the same image every time).

## The application's details

What we wrote for the portal's General Information page, in case it needs setting up again:

- **Name:** NBA Jam OFE+
- **App Icon:** [logo.png](logo.png)
- **Description** (400 characters at most): An unofficial fan port of NBA JAM: On Fire Edition
  (Xbox Live Arcade, 2011), recompiled to run natively on Windows. Up to 4K, 120, 144 or 240 fps,
  all 12 achievements, any controller for up to four players, and the community's mods. Bring
  your own copy: the launcher builds the PC version from it. Not affiliated with EA, the NBA or
  Microsoft. github.com/DockingOnly/nbajam-ofe-plus
- **Tags** (5 at most): basketball, arcade, sports, retro, pc port

## What it shows

The first line is what the player is doing: "In the menus", "JAM NOW: choosing teams",
"JAM NOW: in a match", "Road Trip: paused", "JAM NOW: halftime", "JAM NOW: match over",
"How to Play: in a lesson", and with online play "Online Arena: in the lobby". The second line is a
running mod with its author. The time counts from the start of the match, or of the session
outside matches. Other people also see a **Get NBA Jam OFE+** button linking to this repository.

It follows the front end's screens: a match is the screen staying empty for 2 seconds after a
loading screen; the mode is the screens before it (Road Trip's hub, JAM NOW's side select, How
to Play). Changes go out at most every 4 seconds; the log has a `discord:` line for each.
