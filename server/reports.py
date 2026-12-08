"""Game reports: a match counts only when its reports agree (docs/PUBLIC_HOSTING.md item 16).

Each player's copy sends a report at the end of a match (GameReporting legacy
submitGameReport): the game id, whether it was played to the end, and every player's stats.
The lockstep only carries inputs, so both copies play the same match and their reports agree
on everything the server keeps: who won, the time played, who played to the end and the
challenge stats (seven test matches on 2026-12-06 to 12-08 agreed on all of it). A report
that disagrees was changed, or the match desynced, and nobody can tell whose is right, so then
the match doesn't count for anyone.

A match is decided once every player in it has reported or gone offline (closed the game or
dropped: no report will come), or REPORT_WAIT after the first report, with the reports there
are: if they all agree, the results are recorded; if any differ, nothing is. A single report
counts when the others never come: that's the player who stayed, after the others left.
Leaving the game isn't enough to be skipped: when a host leaves, its game ends for everyone, and
a host who sent a made-up report and left would otherwise have it decided alone.
"""

from __future__ import annotations

import asyncio
import logging
from dataclasses import dataclass, field
from typing import TYPE_CHECKING, Callable

import stats

if TYPE_CHECKING:
    from game_manager import GameManager

log = logging.getLogger("server")

REPORT_WAIT = 60.0  # seconds after a match's first report before it is decided anyway
DECIDED_KEPT = 256  # decided matches remembered, to compare reports that come late

# What a report says about one player: (won, seconds played, played to the end, challenge
# stats), as recorded.
PlayerResult = tuple[bool, int, bool, dict[str, int]]


def number(values: dict[str, str], key: str) -> int:
    try:
        return int(values.get(key, "0"))
    except (TypeError, ValueError):
        return 0


def report_results(finished: bool, reports: dict[int, dict[str, str]]) -> dict[int, PlayerResult]:
    """What a report says about each player in it. A player wins on a positive pointSpread, or
    by playing to the end when everyone else quit (USERRESULT 0 or 1 is played to the end, 3
    quit)."""
    stayed = {pid for pid, values in reports.items()
              if finished and number(values, "USERRESULT") in (0, 1)}
    return {pid: (number(values, "pointSpread") > 0
                  or (pid in stayed and len(reports) > 1 and stayed == {pid}),
                  number(values, "timePlayed"), pid in stayed, stats.challenge_stats(values))
            for pid, values in reports.items()}


@dataclass
class Pending:
    """A match waiting for its reports."""
    players: set[int]
    reports: dict[int, dict[int, PlayerResult]] = field(default_factory=dict)  # by reporter
    timer: asyncio.TimerHandle | None = None


class MatchReports:
    def __init__(self, game_manager: GameManager, arena_stats: stats.ArenaStats,
                 online: Callable[[int], bool],
                 gamertags: Callable[[list[int]], dict[int, str]] | None = None,
                 wait: float = REPORT_WAIT) -> None:
        self.game_manager = game_manager
        self.arena_stats = arena_stats
        self.online = online  # whether a player (Blaze id) is signed in to the server
        self.gamertags = gamertags or (lambda ids: {})
        self.wait = wait
        self.pending: dict[int, Pending] = {}
        self.decided: dict[int, dict[int, PlayerResult] | None] = {}  # None: not counted
        self.recorded = 0  # matches recorded
        self.disputed = 0  # matches not counted: their reports disagreed

    def names(self, ids) -> str:
        tags = self.gamertags(sorted(ids))
        return ", ".join(tags.get(pid, str(pid)) for pid in sorted(ids))

    def submit(self, reporter: int, game_id: int, finished: bool,
               reports: dict[int, dict[str, str]]) -> None:
        """A report from player `reporter` (checked to have played the match) about the
        players in it (others are left out)."""
        players = self.game_manager.match_players.get(game_id, set())
        results = report_results(finished, {pid: values for pid, values in reports.items()
                                             if pid in players})
        if game_id in self.decided:
            decided = self.decided[game_id]
            if decided is not None and results != decided:
                log.warning("blaze: game %d: a late report from %s differs from the recorded "
                            "result", game_id, self.names([reporter]))
            return
        pending = self.pending.get(game_id)
        if pending is None:
            pending = self.pending[game_id] = Pending(set(players))
            pending.timer = asyncio.get_running_loop().call_later(
                self.wait, self.decide, game_id, "the others never reported")
        if reporter in pending.reports:
            return  # one report per player
        pending.reports[reporter] = results
        self.check(game_id)

    def player_offline(self, player_id: int) -> None:
        """A player signed out or dropped: their matches waiting for a report may be done."""
        for game_id in [g for g, p in self.pending.items() if player_id in p.players]:
            self.check(game_id)

    def check(self, game_id: int) -> None:
        """Decides the match once every player has reported or gone offline."""
        pending = self.pending[game_id]
        if all(pid in pending.reports or not self.online(pid) for pid in pending.players):
            self.decide(game_id, "" if pending.reports.keys() >= pending.players
                        else "the others went offline without reporting")

    def decide(self, game_id: int, why: str) -> None:
        pending = self.pending.pop(game_id, None)
        if pending is None:
            return
        if pending.timer:
            pending.timer.cancel()
        reports = list(pending.reports.values())
        first = reports[0]
        if any(r != first for r in reports[1:]):
            self.disputed += 1
            self.remember(game_id, None)
            log.warning("blaze: game %d: the reports of %s disagree; the match doesn't count",
                        game_id, self.names(pending.reports))
            for reporter, results in pending.reports.items():
                log.info("blaze: game %d: %s reported %s", game_id, self.names([reporter]),
                         {pid: r[:3] for pid, r in results.items()})
            return
        for pid, (won, seconds, played, challenge) in first.items():
            self.arena_stats.record(pid, game_id, won, seconds, played, challenge)
        self.recorded += 1
        self.remember(game_id, first)
        log.info("blaze: game %d report: %s%s", game_id, ", ".join(
            f"{pid} {'won' if won else 'lost'}{'' if played else ' (quit)'}"
            for pid, (won, _, played, _) in first.items()),
            f" (from {len(reports)} report{'s' if len(reports) > 1 else ''}: {why})" if why
            else "")

    def remember(self, game_id: int, results: dict[int, PlayerResult] | None) -> None:
        self.decided[game_id] = results
        while len(self.decided) > DECIDED_KEPT:
            self.decided.pop(next(iter(self.decided)))
