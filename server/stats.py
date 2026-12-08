"""Online Arena stats (online play, POST_LAUNCH_ROADMAP.md section 7, phase 4).

The lobby's Arena panel (session record, medal progress, Arena history) and the player's
profile read one Blaze stat group, 'ArenaStats', whose columns are in the game's strings:
wins, losses, a count for each medal colour, and time and games played. The server keeps one
row per player per finished match (from the game reports) and works the columns out from them,
for all time or for an Arena week.

The Arena week ends at weeklyDay/weeklyHour (UTC, an OSDK setting). A player's wins in a week
reach the medal thresholds (O_BRONZE_THRES ... O_DIAMOND_THRES, also OSDK settings) one after
another; each threshold reached counts as one medal of that colour. The thresholds are 5, 10,
15, 20 and 25 wins: the lobby's medal bar shows the week's wins / 5 as the medal being earned
(sub_826629E8) and draws the wins against that medal's threshold (sub_82669A98).
"""

from __future__ import annotations

import json
import logging
import time
from dataclasses import dataclass

from blaze.tdf import OBJECT_TYPE, STRING, STRUCT, Field, i, lst, mp, s, struct

log = logging.getLogger("stats")

GROUP = "ArenaStats"
USER_TYPE = (0x7802, 1)  # Blaze's entity type for a user (UserSessions component, type 1)

# Blaze stat periods (GetStatsByGroupRequest PTYP).
ALL_TIME, MONTHLY, WEEKLY, DAILY = 0, 1, 2, 3

MEDALS = [("bronzeEarned", "Bronze", "O_BRONZE_THRES"),
          ("silverEarned", "Silver", "O_SILVER_THRES"),
          ("goldEarned", "Gold", "O_GOLD_THRES"),
          ("platinumEarned", "Platinum", "O_PLATINUM_THRES"),
          ("diamondEarned", "Diamond", "O_DIAMOND_THRES")]

# (name, short description) in the game's order.
COLUMNS = ([("wins", "Wins"), ("losses", "Losses")]
           + [(name, f"{label} medals") for name, label, _ in MEDALS]
           + [("totalTimePlayed", "Time played"), ("totalGamesPlayed", "Games played"),
              ("totalGamesNotFinished", "Games not finished")])

# The Arena challenges (FRIENDS, CO-OP, VERSUS on the lobby's panel) read one leaderboard in
# the 'ArenaChallenges' tree whose columns are these stats, matched by name (sub_82666810): the
# player's own row gives the VERSUS and CO-OP progress (the coop_ columns for CO-OP), the rows
# of getLeaderboard (the player and their friends) add up to the FRIENDS progress. Which stat a
# challenge counts is the game's own data (the week's FRIENDS challenge, "Razzle Dazzle shots",
# reads taunts). Each column is a total over the player's Arena matches, from the game reports:
# the coop_ stats come under the same names, the others under the report's own names (a jump
# shot is a field goal that was not a dunk or a layup).
CHALLENGE_STATS = ["assists", "timesOnFire", "teamOnFire", "points", "shoves", "alleyOops",
                   "blocks", "putBacks", "steals", "dunks", "jumpShots", "totalBbdsSmashed",
                   "layups", "taunts"]
REPORT_NAMES = {"teamOnFire": "teamTimesOnFire", "shoves": "shoves_made",
                "blocks": "blocks_made", "steals": "steals_made",
                "totalBbdsSmashed": "bbdsSmashed"}
CHALLENGE_COLUMNS = CHALLENGE_STATS + ["coop_" + name for name in CHALLENGE_STATS]
CHALLENGE_TREE = "ArenaChallenges"
CHALLENGE_BOARD = "ArenaChallengeStats"
# The client's leaderboard service names the board it wants by place, not by name: the first
# leaderboard of the first folder of the first folder under the tree's root (sub_82AAF530,
# reached from sub_82AB2AA8). A tree of 4 x 4 x 4 boards each named after its place showed
# which. It then uses the name the group reply gives.
CHALLENGE_TREE_SPEC = {"Arena": {"Challenges": [CHALLENGE_BOARD]}}


def tree_nodes(name: str, spec) -> list[list[Field]]:
    """A leaderboard tree as Blaze sends it, one LeaderboardTreeNode a notification, breadth
    first: spec maps a folder's name to its contents (another dict for folders, a list of
    leaderboard names). Node ids count from 1 (the root); a folder's children are the ids
    CHDS <= id < CHDE, which the client needs to be contiguous; a leaderboard has CHDS 0. A
    root with nothing in it gets the empty range [2, 2)."""
    nodes: list[dict] = [{"name": name, "spec": spec}]
    queue = [0]
    while queue:
        node = nodes[queue.pop(0)]
        items = list(node["spec"].items()) if isinstance(node["spec"], dict)             else [(leaf, None) for leaf in node["spec"]]
        node["first"] = len(nodes) + 1
        for child_name, child_spec in items:
            nodes.append({"name": child_name, "spec": child_spec})
            if child_spec is not None:
                queue.append(len(nodes) - 1)
        node["end"] = len(nodes) + 1
    out = []
    for n, node in enumerate(nodes):
        folder = node["spec"] is not None
        start, end = (node["first"], node["end"]) if folder else (0, 0)
        if folder and start == end:
            start = end = n + 2 if n == 0 else 0
        out.append([i("CHDE", end), i("CHDS", start), i("LAST", int(n == len(nodes) - 1)),
                    s("NAME", node["name"]), i("NDID", n + 1), s("RTNM", name),
                    s("SDES", node["name"])])
    return out


def challenge_stats(report: dict[str, str]) -> dict[str, int]:
    """The challenge columns from one player's game report."""
    def num(key: str) -> int:
        try:
            return max(int(report.get(key, "0")), 0)
        except ValueError:
            return 0
    values = {}
    for name in CHALLENGE_STATS:
        if name == "jumpShots":
            values[name] = max(num("fg_2pt_made") + num("fg_3pt_made") - num("dunks")
                               - num("layups"), 0)
        else:
            values[name] = num(REPORT_NAMES.get(name, name))
        values["coop_" + name] = num("coop_" + name)
    return values


SCHEMA = """
CREATE TABLE IF NOT EXISTS arena_results (
    id INTEGER PRIMARY KEY,
    user_id INTEGER NOT NULL REFERENCES users(id),
    game_id INTEGER NOT NULL,
    won INTEGER NOT NULL,
    seconds INTEGER NOT NULL,
    finished INTEGER NOT NULL,
    at INTEGER NOT NULL,
    stats TEXT NOT NULL DEFAULT '{}'
);
CREATE INDEX IF NOT EXISTS arena_results_user ON arena_results(user_id, at);
"""

WEEK = 7 * 24 * 3600
NO_SCOPE = "No_Scope_Defined"


@dataclass
class Result:
    won: bool
    seconds: int
    finished: bool
    at: int


class ArenaStats:
    def __init__(self, db, settings: dict[str, int]) -> None:
        self.db = db
        self.settings = settings
        self.db.executescript(SCHEMA)
        columns = {row[1] for row in self.db.execute("PRAGMA table_info(arena_results)")}
        if "stats" not in columns:
            self.db.execute("ALTER TABLE arena_results ADD COLUMN stats TEXT NOT NULL DEFAULT '{}'")
        # Every player's challenge totals, read once and then kept up to date (the lobby asks
        # for them each visit; reading every match each time grows with the server's history).
        self.totals: dict[int, dict[str, int]] | None = None

    # --- weeks ---------------------------------------------------------------------------

    def week_of(self, at: float) -> int:
        """The Arena week a moment falls in, counted from the first week end after 1970."""
        # 1970-01-01 was a Thursday (weekday 4 with 0 = Sunday).
        first_end = ((self.settings.get("weeklyDay", 1) - 4) % 7) * 86400 \
            + self.settings.get("weeklyHour", 0) * 3600
        return int((at - first_end) // WEEK) + 1

    def week_bounds(self, week: int) -> tuple[int, int]:
        first_end = ((self.settings.get("weeklyDay", 1) - 4) % 7) * 86400 \
            + self.settings.get("weeklyHour", 0) * 3600
        end = first_end + week * WEEK
        return end - WEEK, end

    # --- results -------------------------------------------------------------------------

    def record(self, user_id: int, game_id: int, won: bool, seconds: int, finished: bool,
               stats: dict[str, int] | None = None, at: float | None = None) -> None:
        with self.db:
            self.db.execute(
                "INSERT INTO arena_results (user_id, game_id, won, seconds, finished, at, stats) "
                "VALUES (?, ?, ?, ?, ?, ?, ?)",
                (user_id, game_id, int(won), seconds, int(finished), int(at or time.time()),
                 json.dumps(stats or {})))
        if self.totals is not None:
            self.add_totals(self.totals, user_id, stats or {})

    def results(self, user_id: int, since: int = 0, until: int | None = None) -> list[Result]:
        rows = self.db.execute(
            "SELECT won, seconds, finished, at FROM arena_results "
            "WHERE user_id = ? AND at >= ? AND at < ? ORDER BY at",
            (user_id, since, until if until is not None else 1 << 62)).fetchall()
        return [Result(bool(w), sec, bool(f), at) for w, sec, f, at in rows]

    def medals(self, results: list[Result]) -> dict[str, int]:
        """Medals of each colour: one for each threshold a week's wins reached."""
        wins_by_week: dict[int, int] = {}
        for r in results:
            if r.won:
                week = self.week_of(r.at)
                wins_by_week[week] = wins_by_week.get(week, 0) + 1
        counts = {name: 0 for name, _, _ in MEDALS}
        for wins in wins_by_week.values():
            for name, _, setting in MEDALS:
                threshold = self.settings.get(setting, 0)
                if threshold > 0 and wins >= threshold:
                    counts[name] += 1
        return counts

    def values(self, user_id: int, period: int = ALL_TIME, offset: int = 0,
               now: float | None = None) -> list[str]:
        """The group's columns for a player, as the strings Blaze sends."""
        since, until = 0, None
        if period == WEEKLY:
            since, until = self.week_bounds(self.week_of(now or time.time()) - offset)
        results = self.results(user_id, since, until)
        finished = [r for r in results if r.finished]
        column = {
            "wins": sum(r.won for r in finished),
            "losses": sum(not r.won for r in finished),
            "totalTimePlayed": sum(r.seconds for r in results),
            "totalGamesPlayed": len(results),
            "totalGamesNotFinished": len(results) - len(finished),
        }
        column.update(self.medals(finished))
        return [str(column[name]) for name, _ in COLUMNS]

    # --- challenge leaderboard -------------------------------------------------------------

    @staticmethod
    def add_totals(totals: dict[int, dict[str, int]], user_id: int, values: dict) -> None:
        row = totals.setdefault(user_id, dict.fromkeys(CHALLENGE_COLUMNS, 0))
        for name, value in values.items():
            if name in row and isinstance(value, int):
                row[name] += value

    def challenge_totals(self) -> dict[int, dict[str, int]]:
        """Every player's challenge columns, summed over their Arena matches."""
        if self.totals is None:
            self.totals = {}
            for user_id, text in self.db.execute("SELECT user_id, stats FROM arena_results"):
                self.add_totals(self.totals, user_id, json.loads(text or "{}"))
        return self.totals

    def gamertags(self, user_ids) -> dict[int, str]:
        ids = list(user_ids)
        if not ids:
            return {}
        rows = self.db.execute(
            f"SELECT id, gamertag FROM users WHERE id IN ({','.join('?' * len(ids))})", ids)
        return dict(rows.fetchall())

    def challenge_tree(self, name: str) -> list[list[Field]]:
        """The 'ArenaChallenges' leaderboard tree (see CHALLENGE_TREE_SPEC); any other tree is
        a folder with no children (the client reads a root's child list)."""
        spec = CHALLENGE_TREE_SPEC if name == CHALLENGE_TREE else {}
        return tree_nodes(name, spec)

    @staticmethod
    def is_challenge_board(name: str) -> bool:
        return name == CHALLENGE_BOARD

    def challenge_group(self) -> list[Field]:
        """Stats::LeaderboardGroupResponse for the challenge leaderboard."""
        descs = [[s("CATG", CHALLENGE_TREE), s("DFLT", "0"), i("DRVD", 0), s("FRMT", "%d"),
                  s("KIND", ""), s("LDSC", name), s("META", ""), s("NAME", name),
                  s("SDSC", name), i("TYPE", 0)] for name in CHALLENGE_COLUMNS]
        return [i("ASCD", 0), s("BNAM", CHALLENGE_BOARD), s("DESC", "Arena challenges"),
                Field("ETYP", OBJECT_TYPE, USER_TYPE), mp("KSUM", STRING, STRUCT, []),
                i("LBSZ", 1000), lst("LIST", STRUCT, descs), s("META", ""),
                s("NAME", CHALLENGE_BOARD), s("SNAM", "points")]

    def challenge_rows(self, user_ids: list[int]) -> list[Field]:
        """Stats::LeaderboardStatValues: a row of the challenge columns for each player asked,
        in that order, ranked by points among everyone (the client needs a rank above 0)."""
        totals = self.challenge_totals()
        ranked = sorted(totals, key=lambda uid: (-totals[uid]["points"], uid))
        rank = {uid: n + 1 for n, uid in enumerate(ranked)}
        chosen = list(dict.fromkeys(user_ids))
        names = self.gamertags(chosen)
        rows = []
        for uid in chosen:
            values = totals.get(uid, dict.fromkeys(CHALLENGE_COLUMNS, 0))
            rows.append([s("ENAM", names.get(uid, "")), i("ENID", uid),
                         i("RANK", rank.get(uid, len(ranked) + 1)),
                         s("RSTA", str(values["points"])),
                         lst("STAT", STRING, [str(values[name]) for name in CHALLENGE_COLUMNS]),
                         i("UATT", 0)])
        return [lst("LDLS", STRUCT, rows)]

    # --- Blaze ---------------------------------------------------------------------------

    def stat_group(self) -> list[Field]:
        """Stats::StatGroupResponse for 'ArenaStats'."""
        descs = [[s("CATG", "ArenaStats"), s("DFLT", "0"), i("DRVD", 0), s("FRMT", "%d"),
                  s("KIND", ""), s("LDSC", desc), s("META", ""), s("NAME", name),
                  s("SDSC", desc), i("TYPE", 0)] for name, desc in COLUMNS]
        return [s("DESC", "Online Arena"), Field("ETYP", OBJECT_TYPE, USER_TYPE),
                mp("KSUM", STRING, STRUCT, []), s("META", ""), s("NAME", GROUP),
                lst("STAT", STRUCT, descs)]

    def stats_notification(self, view: int, user_ids: list[int], period: int,
                           offset: int) -> list[Field]:
        """Stats::KeyScopedStatValues (GetStatsAsyncNotification) for the players asked."""
        entities = [[i("EID", user_id), Field("ETYP", OBJECT_TYPE, USER_TYPE), i("POFF", offset),
                     lst("STAT", STRING, self.values(user_id, period, offset))]
                    for user_id in user_ids]
        # The client files the values under KEY and reads them back from "No_Scope_Defined",
        # Blaze's name for a group with no key scopes; another key leaves a null it reads.
        return [s("GRNM", GROUP), s("KEY", NO_SCOPE), i("LAST", 1),
                struct("STS", [lst("AGGR", STRUCT, []), lst("STAT", STRUCT, entities)]),
                i("VID", view)]
