# Testing online play

How to try Online Arena between two copies of the game, on one PC or two, with the server in
`server/` (online play, POST_LAUNCH_ROADMAP.md section 7). The server needs a recent Python 3,
standard library only.

## On one PC

```
python server/nbajam_server.py
```

Then start two copies, each with its own gamertag and identity file:

```
nbajam.exe --online=true --online_gamertag=PlayerA --online_identity=identity_a.toml
nbajam.exe --online=true --online_gamertag=PlayerB --online_identity=identity_b.toml
```

**The identity:** the first time a copy goes online it makes a random XUID and a secret and keeps
them in `online_identity.toml` in the saves folder (`Documents\nbajam`, or RecompLauncher's data
folder; the same whichever mod runs). The secret proves to the server that the XUID, and the
gamertag and records that go with it, belong to this install: each copy sends it at the start of
its connections to the server (the log has `[net] identity ... sent`), and the server keeps the
first secret it sees for an XUID and refuses a sign-in from any copy that can't show it. Two
copies sharing one file are one player, and the second to sign in closes the first one's session,
so copies on one PC each need their own `--online_identity` (a file name in the saves folder, or
a full path). Copy the file to another PC to play as the same player there.

**Limits on one PC:** the server takes at most 16 connections and 10 new identities an hour
from one address, so a session trying many fresh identity files from one PC can hit
`too many new players from this address`; restarting the server resets it. The server's own
tests run without the game: `python server/test_server.py`.

The input scripts in `tests/input/` drive them: `--input_script=<path>` with
`online_arena_play.txt` on both plays a match.

To try internet conditions on one PC, the server can hold or drop the datagrams between players:
`--sim-latency 50` (milliseconds one way, so half the round trip), `--sim-jitter 15` (up to that
much more, at random) and `--sim-loss 1` (percent dropped).

## On two PCs

**The server** runs on one of them. It must be started with the address the other PC reaches it
at, since it tells every copy where its Blaze server is:

```
python server/nbajam_server.py --host 10.0.0.224
```

Use the PC's LAN address for two PCs at home, or its Tailscale address (100.x.y.z) for a player
elsewhere on the same tailnet. Over the open internet, forward TCP 42124 (redirector), TCP 10041
(Blaze) and UDP 3670 (tunnel) to it and use the public address. On the first run Windows asks
whether Python may use the network: allow it (private networks are enough at home). If the
other PC's copy was told to reach Blaze at 127.0.0.1, the server log says so.

**Both PCs need the same build and mod set:** quick match only pairs copies with the same compat
id (each copy's log has `[net] compat id XXXXXXXX (sources ..., mod ...)`; the server log shows
it for each search). Two builds from the same sources match, whether built here or by the
launcher; copying the game folder over works too (`nbajam.exe`, the `.dll` files and a `game`
folder holding the game files next to them).

**Each copy** points at the server, either on the command line or in its `nbajam.toml`:

```
online = true
online_server = "10.0.0.224"
online_gamertag = "PlayerB"
```

The PC running the server can use `127.0.0.1` or its own address.

## A match

1. Choose ONLINE ARENA on the main menu on both. The lobby makes its own game first (a "Please
   Wait" box) and then shows the player card.
2. Press A (Advance), then A again (Start Search) on both, within about 20 seconds of each other.
   A search that finds nobody in 20 s starts again on its own.
3. Matched: Choose Teams. Advance on both until the match loads.

What to look for:
- **In step:** both screens show the same clock, score and positions.
- **No desync:** each copy's log (`logs/` next to the exe) has `[lockstep] match 1 started` and,
  every 10 seconds, `[lockstep] match 1 frame N hash ...`, with the same hashes on both PCs. A
  difference shows "Out of sync with the other player" across the top of both screens for a few
  seconds and logs `[lockstep] DESYNC` on both copies and `game N: DESYNC at lockstep frame N` on
  the server.
- **Sign-in:** the server log has `signed in as PlayerA` for each copy, with the gamertag the
  server gave it (another player who already owns a name gets a number added, `PlayerA2`; names
  keep letters, digits and single spaces, at most 15 characters). Each copy's log has
  `[net] online identity ...` (or `new online identity ...` the first time). A refused sign-in
  is a `sign-in as ... refused: <why>` warning on the server (also for a banned player, a full
  server, or too many new identities from one address), and the game goes back to the main
  menu.
- **The link:** if a copy drops, the server log says which player left and why; `--trace-tunnel`
  on the server logs the datagrams between the players every second.
- **Input delay:** how the controls feel at your distance; the game's own lockstep adds about a
  round trip of delay.
- **The end:** after the final buzzer both copies go through the rewards and stats screens back
  to the lobby, whose Arena panel then shows the match (SESSION RECORD 1-0 for the winner, 0-1
  for the loser; the medal bar counts the week's wins towards the next medal, BRONZE 1/5 after a
  first win, and five wins in a week earn a bronze medal and the Arena Noob achievement). The
  server log has `game N report: ... won, ... lost` once both copies' reports agree (or
  `the reports of A, B disagree; the match doesn't count`). Records are kept in
  `server/data/nbajam.db`.
- **Discord status** (not checked online yet): with the Discord app running, the profile reads
  "Online Arena: in the lobby", then "Online Arena: in a match" with the online badge. Each change
  is a `discord:` line in the log.

Keep both copies' logs and the server's output for anything that goes wrong.
