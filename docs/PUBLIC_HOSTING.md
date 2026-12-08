# Online play: the road to a public server

Online play comes back on a public server we run, and it goes out only when it's finished: no
online code reaches GitHub or a release before then. This document has two parts: what's left
before that point, and the plan for hosting the server. The phase history is in
POST_LAUNCH_ROADMAP.md section 7; testing steps are in docs/ONLINE_TESTING.md.

## Part 1: what's left

Status (2026-12-08): Online Arena 2v2 works end to end on one PC: login and lobby, quick match,
a full match in lockstep with desync checks, game reports, the week's record, medals, the
challenges and the Arena Noob achievement. Each install now has its own identity, proven to the
server (items 13 and 14), and the server is ready for strangers: limits on what any one player
can do, game reports that count only when they agree, bans and renames (items 15 to 17), with a
test suite (`python server/test_server.py`). Everything else below is still to do.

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
13. **XUID collisions:** done (2026-12-08). The XUID used to come from the PC's address (the
    tunnel's virtual one, new every run), so strangers could share one and nobody kept their
    record from one run to the next. Now each install makes a random XUID once and keeps it in
    `online_identity.toml` in the saves folder (`online_identity` names another file; two copies
    on one PC need different ones). Local player k signs in as that XUID with k in bits 32-33.
14. **Proving identity:** done (2026-12-08). The install's file also holds a random 32-byte
    secret. Every TCP connection the game makes to the server starts with an identity frame
    (`NJID`, XUID, secret), sent by our socket layer ahead of the game's own bytes; the server
    keeps the first secret's SHA-256 for an XUID and accepts an `xboxLogin` only for the XUID
    its connection's frame proves, refusing any other (`AUTH_ERR_INVALID_TOKEN`). Knowing
    someone's XUID (other players see it) isn't enough, and the proof belongs to the connection,
    not the address: a first try that only checked for a proof from the same address let an
    impostor on the same PC in, and would have done the same behind a shared home or carrier
    address. Tunnel hellos and keepalives (protocol v3) carry the identity too, so an impostor
    gets no virtual address (kDenied). A new sign-in closes an older session of the same player.
    The first player to use a gamertag owns it (ignoring case); another asking for it gets a
    number (`Name2`), and names keep letters, digits and single spaces, start with a letter and
    have at most 15 characters. Known limits: the secret travels unencrypted, like the rest of
    the game's traffic, so someone on the path between a player and the server could read it;
    deleting the file loses the player for good (no recovery); a refused sign-in drops the
    player back to the main menu without saying why (item 24). Offensive names wait for
    item 17.
15. **Harden the Blaze server:** done (2026-12-08). The tunnel already had NHL's limits
    (datagram size, packets per second per endpoint, registrations per second); now it also
    carries a datagram only between two players in one game, and a player's tunnel address
    counts only if the tunnel has it registered to that player's own identity. On the Blaze side:
    - **Connections:** at most 2,000 in all (`--max-connections`) and 16 from one address
      (`--max-per-ip`: a home, or many strangers behind a carrier's shared address), and new
      ones at 2 a second per address (bursts of 20).
    - **Timeouts:** sign in within 60 seconds (the game takes about one); closed after 180
      seconds without a request (the game pings every 15; the longest quiet spell seen in a
      match was 43 seconds, while it loads). The redirector allows 30 seconds.
    - **Requests:** past 20 a second per connection (bursts of 100: signing in sends about 40 at
      once) they are slowed down, and 30 seconds of that closes the connection. A connection
      that doesn't read what the server sends it (1 MB waiting) is closed.
    - **Players and games:** at most 1,000 players signed in (`--max-players`), and 10 new
      identities an hour per address. A player is in one game and one search at a time, so
      connections cap games and searches too.
    - **Games:** a command on a game is taken only from a player in it, and the ones that change
      it (its state, settings, attributes and session, destroying it, removing someone else)
      only from its host. Joining a game by its id is refused: Online Arena never does it, and
      game ids are easy to guess. Values the server passes on to other players are checked when
      they arrive, so a malformed request fails its own sender, never a game someone else is
      in.
    - **Bad requests:** the decoder fails anything malformed, and only that connection. Before,
      a list claiming 2^40 empty structs made it loop for ever and took the whole server down,
      and deep nesting crashed the connection's handler. Anything sent before signing in other
      than the sign-in itself gets an empty reply. A player keeps at most 32 user settings of
      up to 4 KB, a game 64 attributes.
    The numbers are first guesses; the load test (item 20) should settle them.
16. **Cheating:** done (2026-12-08). The lockstep only carries inputs, so the match itself is
    fair, and both copies' reports agree on everything the server keeps (who won, the time
    played, who played to the end and the challenge stats; seven test matches agreed on all of
    it). Now a match counts only when its reports agree: if they differ, it counts for nobody,
    and the server logs both players (`the reports of A, B disagree`). It is decided once every
    player has reported or gone offline, or 60 seconds after the first report with the reports
    there are, so the one report of a player whose opponent quit or dropped counts. Leaving the
    game doesn't excuse a report: when a host leaves, its game ends for everyone, and a host
    who sent a made-up report and left would otherwise have it decided alone. Known limits: a
    player who always sends a wrong report keeps their losses off the record (and their
    opponents' wins with them; the log names them, for item 17); when one player quits, the one
    who stayed decides the match alone. The status line counts disputed matches.
17. **Moderation basics:** done (2026-12-08): `server/admin.py`, run on the server's database
    while the server runs (its doc string and `server/deploy/README.md` have the commands).
    - **Bans** of an identity (every local player of the install) or of an address or network,
      for good or for some days. The server reloads them every 10 seconds and closes a banned
      player's connections then. A new install is a new identity, so a ban can also take the
      address the player connects from (`ban --address`): the server keeps nobody's address, so
      it takes it the next time it sees them. An address ban covers everyone behind it.
    - **Renames:** an admin gives a player a gamertag ("Player" and a number by default) and
      locks it, so the name they ask for no longer counts. A renamed player online is closed at
      their next lobby visit (never in a match) and comes back with the new name.
    - **Blocked words:** a gamertag containing one (ignoring case and spaces) becomes "Player"
      and a number from the player's next sign-in; blocking lists the names already using it.
    A banned player's sign-in is refused like an impostor's, back to the main menu without
    saying why (item 24).

### F. The server as a service
18. **Production settings:** done on the command line: `--host`, `--db`, `--log-level warning`
    (warnings, errors and the status line only; requests the game sends that an empty reply
    serves don't warn). A config file can come later if the options grow.
19. **A status line:** done: players online, games (in a match), searches, matches reported
    (and disputed), tunnel players, desyncs, and connections and game commands refused, every
    5 minutes (`--status-every`). A small status page later.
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

### Provider and location
Two sites are in the running, picked in the closed beta (Rollout, step 2) by where the players
turn out to be:

- **Chicago:** the middle of the US, near Indiana. Best if most players are in the US, West
  Coast included.
- **New Jersey / New York:** the closest US site to the UK (London to New York is about 70 ms
  per round trip, to Chicago about 91). Best if UK players are a real share of the player base.
  Washington, Montreal and Toronto are all further from London than New York (75, 77 and
  81 ms), so they don't help.

Every match passes through the server's relay, so a match's round trip is both players' round
trips to the server added together, and the lockstep turns about that into input delay. In ms,
datacenter to datacenter, from WonderNetwork's hourly pings (2026-11-24 to 12-08); home
connections add some:

| Match | Chicago | New York / NJ | Washington / N. Virginia |
|---|---|---|---|
| UK and UK | 182 | 140 | 151 |
| UK and New York | 109 | ~72 | ~82 |
| UK and Indiana | 98 | 93 | 100 |
| UK and Los Angeles | 145 | 136 | 133 |
| Indiana and Indiana | 14 | 46 | 50 |
| Indiana and Los Angeles | 61 | 89 | 83 |
| Los Angeles and Los Angeles | 108 | 132 | 116 |
| Los Angeles and Seattle | 99 | 127 | 133 |
| Dallas and Los Angeles | 77 | 103 | 95 |

So the East Coast helps UK players against each other and against the US East Coast. UK against
the Midwest or the West costs about the same from either site, since both are on the way. Midwest,
Texas and West Coast players lose 25 to 35 ms against each other. Even from New York two UK
players are about 140 ms apart; only a relay in London fixes that (Risks). From the dev PC in
Indiana (2026-12-08): Chicago 24 ms, Toronto 35, New Jersey 42, OVHcloud Vint Hill 42, Hetzner
Ashburn 57, London 112.

**Recommended: Vultr,** on the smallest plan: $5 a month for 1 vCPU, 1 GB and 1 TB of traffic
($6 for 2 TB; $0.01 per GB over). It has Chicago, New Jersey and London, bills by the hour, so a
week on each site costs very little, and takes PayPal as well as cards. Linode (Akamai) has
Chicago and Newark at the same price ($5 for 1 GB and 1 TB, $12 for 2 GB), though Akamai prices
some regions differently.

- **If attacks start:** a public game server can be flooded to knock players off. Either add
  Vultr's DDoS protection ($10 a month, 10 Gbps, every location) or move to OVHcloud's VPS in
  Vint Hill, Virginia: from $4.54 a month for 2 cores, 4 GB and unlimited traffic, with DDoS
  protection and daily backups included (check the commitment terms when ordering; OVHcloud's
  US and Canadian accounts are separate). Vint Hill is about 5 ms further from London than New
  York. OVHcloud's DDoS protection tuned for game traffic comes only with its dedicated game
  servers (about $340 a month). With players connecting by host name, moving is a DNS change,
  not a game update.
- **Cheapest fallback:** Hetzner (Ashburn, Virginia, from €5.49 a month), at the cost of fewer
  US sites, less traffic included on US plans, and the slowest East Coast site from Indiana.
- **Not:** Oracle Cloud (card refused), web platforms without UDP, DigitalOcean (New York and
  Toronto, $6 a month for 1 GB: nothing it does better).

Prices as of 2026-12-08; they change, so check the providers' pricing pages when buying.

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
2. **Closed beta:** 10 to 20 invited players on the release candidate for a week or two, UK
   players included: a week with the server in Chicago and a week in New Jersey, then keep the
   site that suits where the players are (Provider and location). Exit: no crash or stuck lobby
   in the logs, delay acceptable across the US and to the UK, backups and alerts proven.
3. **Public launch:** the release (README, launcher settings, default server), announced. Watch
   the server closely for the first days, with the rollback ready.

### Costs
About $10 to $15 a month: the VPS ($5 to $12), backups or snapshots (a dollar or two) and the
domain (about $1 a month). $10 more for Vultr's DDoS protection if attacks start.

### Risks
- **Attacks:** DDoS (above), floods of logins or bad packets (item 15).
- **One machine, one point of failure:** restart on failure, alerts, backups, and a tested
  rebuild of the machine from scratch (a written list of steps, or the Docker image).
- **Players overseas:** London to Chicago is about 91 ms per round trip, to New York about 70;
  Amsterdam and Frankfurt are 10 to 15 ms further. Through any North American server two UK
  players are at least 140 ms apart. Two ways out, both bigger changes for later: direct
  PC-to-PC links (planned after launch) take the server off the path for players who can
  connect directly, and a second relay in London, picked per match, keeps one lobby, so the
  player pool doesn't split. Today the game sends match traffic to the `online_server` address,
  so the server would have to hand each match a relay address. A separate European server would
  split the pool, so wait until there are players to split.
- **Identity mistakes** are hard to undo after launch, which is why items 13 and 14 come first.

### Decisions for later
- Location: Chicago or New Jersey, picked in the closed beta (recommended provider: Vultr).
- Domain name.
- Launch scope (item 8) and friends lists (item 5).
- The gamertag rules (item 14) and house rules (item 25).
