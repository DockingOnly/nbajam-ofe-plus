# Our own editions: plan and scope

Planned 2026-12-08. Goal: era editions of NBA JAM (rosters, looks, uniforms, commentary) that are
this project's own work, built into the game and better than a PS3 mod can be, because this port
can change code a PS3 mod can't.

**Where this comes from.** johnz1's 1990s, 2020s and Legends mods showed what players want: the
game with other eras' rosters. This port already plays them ([MODS.md](MODS.md)), and since
2026-12-08 the game switches between them in its own menu (the settings menu's Edition row since
2026-12-13), restarting itself. But
those mods are his work on EA's files: we can't ship them, rebrand them, or build on his files
and call the result ours. So "our own" means **a rebuild from scratch**: our rosters, our
ratings, our art, made with our tools, built on each player's PC from their own copy of the
game. His mods stay his, and stay playable next to ours.

**How it fits with the other plans.** Current rosters stay with mod makers, who get the tools;
these editions are the eras. The port work they need is planned in
[POST_LAUNCH_ROADMAP.md](../POST_LAUNCH_ROADMAP.md), section 8: CT-1 (commentary names, 8a),
CT-2 (two-man teams, 8b), CT-3 to CT-5 (arenas, new looks, new teams' art, 8c). The CT numbers
are items on the project's own work list. This plan adds the editions themselves and points into
those items instead of repeating them.

**Sizes** as in ROADMAP.md: **S** is days, **M** is weeks, **L** is one to two months.
**Status:** ⬜ not started, 🔶 in progress, ✅ done.

---

## 1. Ground rules

These decide whether the editions are really ours, so they come first.

### Clean room

| We use | We don't use |
|---|---|
| Public facts: who played for which team in which season, heights, weights, birth dates, jersey numbers, box-score stats | johnz1's `bounce.db`, rosters, ratings or team picks, in any form (no `tdb.py diff` against his files to seed ours) |
| Our own team picks, by a rule we write down (section 4, E2) | His player heads, uniforms, courts, loading-screen photos, crowd signs, tips, Road Trip campaigns |
| Our own ratings, from a formula over the stats | Art traced or painted over his |
| Photos whose licence allows reuse, with the licence recorded (E4) | Photos from Getty, the NBA, team sites, or anywhere without a reuse licence |
| The formats and findings in MODS.md, our tools, the base game's files on the player's PC | AI-generated faces of real people (see decisions) |
| The idea of decade editions (an idea isn't anyone's) | His edition names ("NBA JAM: 1990's On Fire Edition" and so on) |

What we learned from his work (the formats he reported, the commentary splice idea) is credited
as it already is. The Credits page of each of our editions says it was inspired by his.

### What ships

The rule in MODS.md holds: **we ship code only, no EA files.** An edition is a **recipe**: our
own data and our own art, plus a script that applies them to the player's own game files and
writes an ordinary mod folder (`mods/<id>/`). Nothing derived from EA's pixels or databases is in
the release: where an edition needs a changed EA file (`bounce.db`, a recoloured uniform), the
script makes it on the player's PC. Art drawn from scratch to fit a texture's layout is ours and
ships.

### Licences

Code stays MIT. The editions' data and art get a licence of their own (decision below); CC BY-SA
4.0 fits, because it is the licence of most Wikimedia Commons photos, and a head made from a
CC BY-SA photo has to carry it. Each photo's author and licence are listed on the Credits page.

### Names and logos

The original game was licensed by the NBA. Real player names, likenesses and team logos in an
unofficial edition are the same grey area johnz1's mods are in: kept non-commercial, never sold,
and taken down if asked. Where a franchise still exists, its logo comes from the player's own
copy of the game. New logo art for teams that moved or folded (the SuperSonics, the Vancouver
Grizzlies, the Bullets) is a decision below.

---

## 2. What players get

- **Editions in the game out of the box.** The launcher builds them during setup, from the
  player's copy, in seconds. They show in the settings menu's Edition row next to Original and any
  mods, and the game restarts into the one picked. No download, no PS3 package, no conversion.
- **Updates with the game.** A new edition version arrives with a release and is rebuilt on the
  next start. Each version keeps its own saves where they wouldn't carry over (as `saves` does
  for the PS3 mods).
- **Everything a PS3 mod can't do**, from work already done or planned:

| Improvement | Where | Status |
|---|---|---|
| Switch editions in the game, which restarts itself | MODS.md step 5 | ✅ 2026-12-08 |
| Jersey names and numbers for teams numbered 67 and up | `src/nbajam_jerseys.cpp` | ✅ 2026-12-08 |
| Accessory colours and jersey lettering per team | `tools/attribdb.py` | ✅ 2026-12-08 |
| Textures replaced by name, at any size, no archives to rebuild | `src/nbajam_textures.cpp` | ✅ 2026-12-08 |
| More teams and players than 67 and 509 (80 and 600 tested) | POST_LAUNCH 8c | ✅ counts; art ⬜ |
| Commentary says the edition's names | CT-1 (8a), `tools/mod_commentary.py` | ✅ 2026-12-09 |
| Two-man teams with no blank player | CT-2 (8b) | ⬜ |
| More than 39 arenas | CT-3 | ⬜ |
| A look of his own for every player | CT-4 | ⬜ |
| New teams with their own logos and uniforms | CT-5 | ⬜ |
| HD art (heads and uniforms made at 2x) | CT-7 | ⬜ |
| Online play in an edition (both players on the same version) | online play (POST_LAUNCH 7) | ⬜ |
| Era rules where the game allows (no 3-point line before 1979–80, an ABA ball) | E8 below | ⬜ research |

---

## 3. How an edition is built

```
editions/<id>/
  edition.toml      name, era, version, saves, credits; what it changes
  teams.csv         one row per team: our ID, city, name, abbreviation, colours, arena, the
                    base-game team whose logo and art it uses
  players.csv       one row per player: name, team, position, number, height, weight, birth
                    date, hand, and our ratings and packages (from E2)
  looks.csv         per player: the base-game look slot (AttribKey) it takes over, body, jersey
                    cut, HeadScale, and which of our head textures it gets
  heads.csv         per head texture: the source photo, its author, licence and link
  textures/         our own art only: heads, uniforms, courts drawn from scratch (PNG)
  recolour.toml     uniform and court recolours made from the player's own textures (E5)
  campaign.csv      Road Trip, Jam Store and unlock rows of our own (E8)
  speech.toml       commentary tables for CT-1: which clips name whom (E6)
```

`tools/edition_build.py <id>` (new) reads the player's game files, applies the recipe with the
existing tools (`tdb.py` for `bounce.db` and the strings, `attribdb.py` for looks and colours),
makes the recolours, copies our textures, and writes `mods/<id>/` with a `mod.toml`. The build
is deterministic, so two players with the same game and recipe get the same files, and online
play matches them. The launcher runs it after building the game and again whenever a recipe's
hash changes; the Mods window shows our editions apart from the player's own mods.

---

## 4. The work

### E0. Ground rules and the first edition · S · ⬜

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | The decisions in section 8 (first era, art sources, licence, names). | Answered | — |
| 2 | Optional, recommended: tell johnz1 what we're doing, offer him the tools and the port features, and invite him to work on it with us. | Asked; his answer noted here | S |
| 3 | Write the team-pick rule and the rating formula down here before any data is made, so the editions are reproducible and clearly not copied. | Both written in this file | S |

### E1. Recipes and the build · M · ⬜

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | The recipe format above, with a tiny test edition (three teams, nine players, base looks). | The test edition builds and plays a match | S |
| 2 | `tools/edition_build.py`: `bounce.db` teams and players (add, change, delete the base game's), strings, looks, textures, `mod.toml`. A report of what changed, as `import_report.txt` does. | Building twice gives the same bytes | M |
| 3 | The launcher builds editions after the game, and again when a recipe changes. `make_release.ps1` ships `editions/` and refuses any EA file in it (as it does for the release). | A fresh setup shows the test edition in the EDITION row | S |
| 4 | Checks: `mod_check.py` passes on the result; the base game and the PS3 mods are unchanged; online with the same edition on both sides. | All pass | S |

### E2. Rosters and ratings · M · ⬜

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | **Data source.** Pick public season data whose terms allow this use (to check before choosing: Basketball-Reference's terms, the NBA's stats site, open datasets with a stated licence). We keep only facts and our own derived numbers. | A source chosen and its terms noted here | S |
| 2 | **Team picks.** A rule per edition, e.g. each franchise's best season of the decade by a stated measure, plus up to N bonus teams. A script applies it, and a person reviews the list. | The first edition's team list, from the script | S |
| 3 | **Ratings.** The base game's ratings run about 1 to 10 (Speed, 2PT, 3PT, Dunk, Pass, Block, Steal, Strength, Dribble, Clutch; Kobe Bryant is 7–9). Map each stat to a percentile within its era, then onto the base game's own spread, so an era's star feels like a 2010 star. Packages (loco, dunk, shot) and archetype by position and size; signature packages only where the base game has one for that player. | Ratings for the first edition; a sample of 20 players reviewed against how they played | M |
| 4 | **Overrides.** A short, reviewed list of hand changes, kept apart from the formula's output. | The overrides file, each with a reason | S |

### E3. The first edition, playable · M · ⬜

With stand-in looks: each player takes a base-game look chosen by build, skin tone and hair, so
the edition plays before any new art exists.

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | Teams and players from E2 into the recipe; looks from a look-alike table over the base game's ~390 looks (one slot per player, so no two share). | The edition plays a match with every team | M |
| 2 | Uniform colours and accessory colours per team (`team.PrimaryColour`, `render_recolouring`); jersey lettering where the base game has the team's. | Every team reads right on court | S |
| 3 | Credits page, names in the Edition row, saves folder. | Checked in game | S |

### E4. Heads · L, then ongoing · ⬜

The most work, and what makes an edition feel real.

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | **Recon.** The head mesh's texture layout (`*_head_dif`, `Head_Rim`), what `HeadScale` and the head mesh allow, and how faces sit on it. Export a few with `xenos_tex.py`. | A template image with the layout marked | S |
| 2 | **Head tool** (mod tools repo): a front photo (and a side one if it helps) placed onto the template: crop, align eyes and mouth to marks, match skin tone at the edges, write the PNG. | A head made in under 30 minutes that looks right in a match | M |
| 3 | **Sources.** Wikimedia Commons (CC BY, CC BY-SA, public domain) and US government photos (public domain) first; art drawn by contributors under the editions' licence; `heads.csv` records each one. | The first edition's sources listed, with gaps marked | S |
| 4 | **Production.** About 120–150 heads per edition at roughly 20–40 minutes each: 40–100 hours. Players without a usable photo keep their stand-in look. | Every star head done; the rest as sources allow | L |

### E5. Uniforms, courts and logos · M–L · ⬜

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | **Recolours made on the player's PC.** `recolour.toml` maps a base-game uniform or court to new colours (and swaps on a palette), applied by `edition_build.py`, so no EA pixels ship. | An era uniform made from a 2010 one by recolour alone | M |
| 2 | **Uniforms drawn from scratch** where a recolour can't do it (pinstripes, a different cut of lettering). | The first edition's must-haves drawn | M, ongoing |
| 3 | **Logos** for franchises that moved or changed: CT-5's research first (where team-select logos come from). Then a decision on drawing our own. | Logos decided and done | M–L |
| 4 | **Courts**: floor and paint colours by recolour; arenas past 39 with CT-3. | Each team's court reads as its era | M |

### E6. Commentary · S per edition, after CT-1 · ⬜

Once CT-1 lets a mod supply its speech tables, `speech.toml` says which takes name each player
and team. Most older players have no recording, so they get the generic lines; namesakes and
spliced city and team names come from CT-1's catalog. The table is made by script from the
roster and reviewed by ear.

### E7. Port features the editions need · in POST_LAUNCH_ROADMAP 8 · ⬜

Not repeated here: CT-1 commentary, CT-2 two-man teams (era bonus teams), CT-3 arenas, CT-4 a
look per player (needed past ~390 players, or to stop borrowing a base player's body), CT-5 new
teams' art, CT-7 HD art. Editions start with what works today and pick these up as they land.

### E8. Era extras · M per edition · ⬜

| # | Step | Done when | Size |
|---|---|---|---|
| 1 | Road Trip campaign, Jam Store bonus teams and unlocks of our own design (`campaign.csv`). | The campaign plays to the end | M |
| 2 | Loading tips and screen text in our words. | Checked in game | S |
| 3 | **Era rules (research):** what the game's rule files (`data/common/gamemode/fgm_*.xml`) and code allow: no 3-point line, an ABA ball, a slower clock. Only what the game can really do. | A note on what's possible; one rule tried | S, then M |

### E9. Release · S per edition · ⬜

The launcher builds the edition; patch notes and the player README name it; its Credits page
lists contributors and photo credits; online checked with two PCs on the same version; a mods
tools release if the tools changed (CT-8).

---

## 5. The first edition

**Recommended: the 2000s.** johnz1 covers the 1990s, the 2020s and all-time legends; the 2000s
(Shaq and Kobe's Lakers, Duncan's Spurs, the 2004 Pistons, Garnett, Nash's Suns, Iverson) are
open, so ours fills a gap instead of competing with his. It's also the best era for photos under
reusable licences after the 2010s. A 1980s edition is the next gap.

Rough size: one team per franchise (30, each its best season of the decade by the E0 rule) and
3–5 bonus teams (the 2004 and 2008 US teams, an all-decade team): about 33 teams and 120–150
players, inside the base game's 67 teams and 509 players, so E7 isn't needed to start.

---

## 6. Scope

| Milestone | What it takes | Effort |
|---|---|---|
| **A. First edition playable** with stand-in looks | E0, E1, E2, E3 | about 1.5–2 months |
| **B. First edition complete** with heads, uniforms, commentary, campaign | A, then E4–E6, E8, E9 | about 3–5 months in all; heads are half of it |
| **Each later edition** | E2 data, E3, E4 heads, E5, E8 (the tools exist by then) | about 1–2 months, mostly art |
| **Port features** (CT-1 to CT-5, CT-7) | Already planned; they raise the ceiling but don't block A | M each, as planned there |

Everything that runs the game is one session at a time, as for all testing here.

---

## 7. Risks

- **Heads take longer than planned.** The head tool's quality decides it. Mitigation: stand-in
  looks keep the edition playable; heads land a team at a time.
- **Photo licences run out for older eras.** Few 1980s players have reusable photos. Mitigation:
  drawn heads by contributors, or stand-in looks for the rest.
- **Ratings feel wrong.** A formula can't see what made a player special in NBA JAM. Mitigation:
  the reviewed override list, and playtests before a release.
- **New logos** for defunct teams are trademarks too. Mitigation: use the player's own logos
  where a franchise still exists; decide the rest before drawing any.
- **A takedown request** from the NBA or a team. The editions are a recipe in the repo, easy to
  remove; nothing of EA's is in them.

---

## 8. Decisions for you

- **The first era:** the 2000s (recommended), the 1980s, or our own 1990s or 2020s next to
  johnz1's.
- **Talk to johnz1 first** (recommended), or go ahead and only credit him.
- **Faces:** licensed photos and drawn art only (recommended), or AI-generated faces too.
  johnz1's editions advertise "no AI-generated player images", and players notice.
- **The editions' licence:** CC BY-SA 4.0 (recommended, fits Commons photos) or another.
- **Names:** what our editions are called in the game and the launcher ("2000s", "OFE+ 2000s",
  ...).
- **New logo art** for defunct teams: draw our own, or stay with the logos in the player's copy.
- **Achievements in our editions:** count as normal, or Casual as they are in every mod today
  (an edition with stronger players makes some easier).
