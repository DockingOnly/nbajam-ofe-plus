# Online play: the road to a public server

Online play comes back on a public server we run, and it goes out only when it's finished: no
online code reaches GitHub or a release before then. This document has two parts: what's left
before that point, and the plan for hosting the server. The phase history is in
POST_LAUNCH_ROADMAP.md section 7; testing steps are in docs/ONLINE_TESTING.md.

## Part 1: what's left

Status (2026-12-06): Online Arena 2v2 works end to end on one PC: login and lobby, quick match,
a full match in lockstep with desync checks, game reports, the week's record, medals, the
challenges and the Arena Noob achievement. Everything below is still to do.

### A. Prove it on real networks
1. **Two PCs at home** (the test in docs/ONLINE_TESTING.md). Also measure the traffic a match
   uses (`--trace-tunnel` on the server), which sizes the server's bandwidth.
2. **A player far away:** a friend over Tailscale, then over the open internet with the ports
   forwarded. Check input delay, desyncs and how a dropped connection ends.
3. **Two local players per PC** (the first release allows up to two per PC, so four players
   on two PCs).

### B. Finish the Arena
4. **Medal rewards are not paid.** The medal bar and NEXT REWARD are right, but winning a medal
   pays no JAM points. Find where the game pays them (leads in the roadmap), maybe with the
   debugger at a medal win.
5. **Friends lists** for the FRIENDS challenge (today it counts only your own totals). Either
   build friends lists (Blaze association lists) or decide the challenge stays solo at launch.
6. **"Jammers Online Now" reads 0.** Answer the census data request with the real count of
   players online: it's the first thing a player sees, and an empty-looking lobby puts people off.
   Not from `getRegionCounts` (its CNOU map is ignored by that counter; tried 2026-12-06).
7. **Arena Vet** (10 medals) is untested; it needs weeks of wins, or test data.

### C. Decide the launch scope
8. **Which modes go out first.** The plan's first release is Online Arena 2v2. The Online Arena
   menu also offers Remix 2v2, 21, Domination, Elimination and Smash; anything the menu offers
   must either work or be hidden at launch. Jam Party, four separate PCs and direct PC-to-PC
   links come after.

### D. Robustness (what strangers will hit)
9. **Leaving mid-match:** the host quitting ends the game for everyone (no host migration).
   Make sure every way out (quit, crash, cable pulled, PC asleep) ends cleanly for the other
   player, counts as a game not finished for the one who left, and returns them to the lobby.
10. **After a desync:** decide what happens (today a banner shows and the match plays on).
11. **Server restarts:** players in the lobby should get a clear message and be able to come
    back, not hang on "Please Wait".
12. **Outdated builds:** a new release changes the compat id, and old copies would quietly
    never find a match. The server should tell an old build to update.

### E. Identity and security (launch blockers)
13. **XUID collisions.** Without `online_xuid` the game makes its XUID from the PC's *local*
    IP, and the server identifies players by XUID. On the internet, thousands of players share
    local addresses like 192.168.1.10 behind their routers, so strangers would share one
    identity, record and gamertag. Fix: each install makes a random identity once and keeps it.
14. **Proving identity.** The login (`xboxLogin`: GTAG, MAIL, XUID) is taken on trust, and other
    players see your XUID in the game data, so the XUID can't be the secret. Plan: each install
    also makes a random secret, proves it to the server in our own tunnel registration (we
    control both ends of that protocol), and the server only accepts a login for an identity
    that has proved its secret from the same address. The first identity to use a gamertag owns
    it; another player asking for it gets a suffix, and names get length and character rules.
    This changes the game, so the build after it has a new compat id.
15. **Harden the Blaze server** (the tunnel already has NHL's limits: datagram size, packets per
    second per endpoint, registrations per second): connections per IP, idle and login
    timeouts, requests per second per connection, a cap on players and games, and a bad request
    must never crash the server or touch other players. Only players in the same game may reach
    each other through the tunnel. Done so far: an error in a request handler drops only that
    connection, still taking its player out of their game.
16. **Cheating:** the lockstep only carries inputs, so the match itself is fair. Results come
    from both copies' reports, which the server compares; reports that disagree should not
    count.
17. **Moderation basics:** a ban list (identity and address) and a way to rename an offensive
    gamertag.

### F. The server as a service
18. **Production settings:** done on the command line: `--host`, `--db`, `--log-level warning`
    (warnings, errors and the status line only; requests the game sends that an empty reply
    serves don't warn). A config file can come later if the options grow.
19. **A status line:** done: players online, games (in a match), searches, matches reported,
    tunnel players and desyncs, every 5 minutes (`--status-every`). A small status page later.
20. **A load test:** many simulated players against a test server, to know how many one machine
    holds before it matters.

### G. The game and the launcher
21. **The public server as the default** `online_server` (by name; the game already accepts a
    host name), with self-hosting still possible.
22. **Launcher settings:** online on/off, gamertag, server. Ask for a gamertag the first time.
23. **A self-test** like NHL's: can this PC reach the server and the tunnel.
24. **Clear errors:** server down, update required, name taken.

### H. Words and release
25. **README section:** how to play online, how to self-host, what the server stores (gamertag,
    match stats, the address while connected), house rules.
26. **Self-host scripts** for a PC, a VPS and Docker. The VPS part is in `server/deploy/`: a
    systemd service, a nightly database backup (tested) and step-by-step setup notes.
27. **The release** through the usual process, with the online commits, once A to G are done.

## Part 2: hosting plan

### What the server needs
One program, `server/nbajam_server.py` (Python 3, standard library only, SQLite), on one machine
with a public IPv4 address and three open ports: TCP 42124 (redirector), TCP 10041 (Blaze
lobby) and UDP 3670 (the tunnel). All match traffic passes through the tunnel, so the server's
location adds to every player's delay. That rules out web hosting platforms (HTTP only, no raw
UDP) and points to a VPS in the middle of the player base.

### Provider
**Recommended: Vultr or Linode (Akamai) in Chicago,** on the smallest plan with 1 to 2 GB of
memory (about $5 to $12 a month). Chicago is near Indiana and about even to both US coasts; both
providers bill by the hour, so trial runs cost very little, and both have many US sites if a
second region is ever needed. Pick between them on price and the location's network on the day.

- **If attacks start:** a public game server can be flooded to knock players off. Move to a
  host with DDoS protection made for game traffic, such as OVHcloud (Virginia or Oregon). With
  players connecting by host name, moving is a DNS change, not a game update.
- **Cheapest fallback:** Hetzner (Virginia or Oregon), at the cost of fewer US sites and less
  traffic included on US plans.
- **Not:** Oracle Cloud (card refused), web platforms without UDP.

Prices change; check the providers' pricing pages when buying.

### Domain and DNS
- A cheap domain (about $10 to $15 a year), for example `play.<name>.com`, with an A record
  pointing at the VPS and a short TTL (5 minutes) so a move takes effect quickly.
- DNS can sit at the registrar or Cloudflare, but **DNS only**: Cloudflare's proxy doesn't carry
  raw game ports on its free plan.

### The machine
Step by step in `server/deploy/README.md`.

- **OS:** Ubuntu LTS or Debian stable, with automatic security updates.
- **Access:** SSH keys only, no root or password login, fail2ban.
- **Firewall:** only SSH and the three game ports open.
- **The service:** a `nbajam` user with no admin rights, the server under systemd (restart on
  failure and at boot), logs in the system journal with a size limit. Docker is fine instead,
  if moving the server between hosts should be one command.
- **Deploying:** the server folder copied from this PC (rsync), since the online code stays off
  GitHub until release; later, from a release tag. Keep the previous version on the machine so
  a bad update can be rolled back in a minute.

### Data and backups
- The database (`server/data/nbajam.db`: players, settings, match results) lives outside the
  code folder.
- A nightly copy taken with SQLite's own backup (safe while the server runs), kept for 14 days
  and sent off the machine (provider object storage, or pulled to a home PC).
- Restoring from a backup is tested before launch.
- Provider snapshots before every update.

### Monitoring
- A free uptime monitor (for example UptimeRobot or Better Stack) checking TCP 10041 and
  42124, alerting by email or phone.
- The status line from item 19, so a glance at the log shows players and matches.
- Watch the provider's traffic graph in the first weeks against the per-match figure from
  test A.1.

### Staging
A second copy of the server on other ports (on the same VPS, or on this PC) where each new
server version runs a full match first, with `online_arena_full.txt` driving two copies.

### Rollout
1. **Private test:** the VPS with you and one or two friends outside your home network, on a
   test build. Exit: matches end cleanly, no desyncs, the identity scheme holds.
2. **Closed beta:** 10 to 20 invited players on the release candidate for a week or two. Exit:
   no crash or stuck lobby in the logs, delay acceptable across the US, backups and alerts
   proven.
3. **Public launch:** the release (README, launcher settings, default server), announced. Watch
   the server closely for the first days, with the rollback ready.

### Costs
About $10 to $15 a month: the VPS ($5 to $12), backups or snapshots (a dollar or two) and the
domain (about $1 a month).

### Risks
- **Attacks:** DDoS (above), floods of logins or bad packets (item 15).
- **One machine, one point of failure:** restart on failure, alerts, backups, and a tested
  rebuild of the machine from scratch (a written list of steps, or the Docker image).
- **Players overseas:** Europe to Chicago adds about 100 ms per round trip. A second region
  splits the player pool, so wait until there are players to split.
- **Identity mistakes** are hard to undo after launch, which is why items 13 and 14 come first.

### Decisions for later
- Provider and location (recommended: Vultr or Linode, Chicago).
- Domain name.
- Launch scope (item 8) and friends lists (item 5).
- The gamertag rules (item 14) and house rules (item 25).
