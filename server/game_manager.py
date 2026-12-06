"""Blaze's game manager (component 4): games, the players in them and their states.

Phase 2 of the online plan (POST_LAUNCH_ROADMAP.md, section 7). Ids and member layouts are the
game's own (BlazeSDK 3.9): command names from sub_826A34F8, notification ids from sub_826A4118,
members from `tools/blaze_tags.py <Class>`.

The match itself runs peer to peer (PEER_TO_PEER_FULL_MESH): the server only keeps the game's
record, tells every member who is in it and each player's state, and the game's own net code
(DirtySDK) connects the players to each other.

Phase 3: matchmaking only pairs copies with the same compat id (a hash of the build and mod set,
which each copy sends the tunnel), and the server compares the desync hashes the players of a
game send through the tunnel during a match (see src/nbajam_lockstep.h).
"""

from __future__ import annotations

import asyncio
import itertools
import logging
import time
from dataclasses import dataclass, field as dataclass_field
from typing import TYPE_CHECKING, Callable

from blaze import tdf
from blaze.tdf import INT, STRING, STRUCT, Field, blob, i, lst, mp, s, struct, union

if TYPE_CHECKING:
    from nbajam_server import BlazeConnection

log = logging.getLogger("server")

GAME_MANAGER = 0x4  # (the same constant as nbajam_server.GAME_MANAGER)

COMMANDS = {
    0x1: "createGame", 0x2: "destroyGame", 0x3: "advanceGameState", 0x4: "setGameSettings",
    0x5: "setPlayerCapacity", 0x7: "setGameAttributes", 0x8: "setPlayerAttributes",
    0x9: "joinGame", 0xB: "removePlayer", 0xD: "startMatchmaking", 0xE: "cancelMatchmaking",
    0xF: "finalizeGameCreation", 0x11: "listGames", 0x12: "setPlayerCustomData",
    0x13: "replayGame", 0x14: "returnDedicatedServerToPool", 0x15: "joinGameByGroup",
    0x16: "leaveGameByGroup", 0x17: "migrateGame", 0x18: "updateGameHostMigrationStatus",
    0x19: "resetDedicatedServer", 0x1A: "updateGameSession", 0x1B: "banPlayer",
    0x1D: "updateMeshConnection", 0x1F: "removePlayerFromBannedList", 0x20: "clearBannedList",
    0x21: "getBannedList", 0x26: "addQueuedPlayerToGame", 0x27: "updateGameName",
    0x64: "getGameListSnapshot", 0x65: "getGameListSubscription", 0x66: "destroyGameList",
    0x67: "getFullGameData", 0x68: "getMatchmakingConfig", 0x69: "getGameDataFromId",
    0x6A: "addAdminPlayer", 0x6B: "removeAdminPlayer", 0x6C: "setPlayerTeam",
    0x6D: "changeGameTeamId", 0x6E: "migrateAdminPlayer",
    0x6F: "getUserSetGameListSubscription",
}
NOTIFY_MATCHMAKING_FAILED, NOTIFY_MATCHMAKING_ASYNC_STATUS = 0xA, 0xC
NOTIFY_GAME_CREATED, NOTIFY_GAME_REMOVED, NOTIFY_GAME_SETUP = 0xF, 0x10, 0x14
NOTIFY_PLAYER_JOINING, NOTIFY_PLAYER_JOIN_COMPLETED, NOTIFY_PLAYER_REMOVED = 0x15, 0x1E, 0x28
NOTIFY_PLATFORM_HOST_INITIALIZED, NOTIFY_GAME_ATTRIB_CHANGE = 0x47, 0x50
NOTIFY_GAME_STATE_CHANGE, NOTIFY_GAME_SETTINGS_CHANGE, NOTIFY_GAME_RESET = 0x64, 0x6E, 0x70
NOTIFY_GAME_SESSION_UPDATED, NOTIFY_GAME_PLAYER_STATE_CHANGE = 0x73, 0x74
NOTIFICATIONS = {
    NOTIFY_MATCHMAKING_FAILED: "NotifyMatchmakingFailed",
    NOTIFY_MATCHMAKING_ASYNC_STATUS: "NotifyMatchmakingAsyncStatus",
    NOTIFY_GAME_CREATED: "NotifyGameCreated", NOTIFY_GAME_REMOVED: "NotifyGameRemoved",
    NOTIFY_GAME_SETUP: "NotifyGameSetup", NOTIFY_PLAYER_JOINING: "NotifyPlayerJoining",
    NOTIFY_PLAYER_JOIN_COMPLETED: "NotifyPlayerJoinCompleted",
    NOTIFY_PLAYER_REMOVED: "NotifyPlayerRemoved",
    NOTIFY_PLATFORM_HOST_INITIALIZED: "NotifyPlatformHostInitialized",
    NOTIFY_GAME_ATTRIB_CHANGE: "NotifyGameAttribChange",
    NOTIFY_GAME_STATE_CHANGE: "NotifyGameStateChange",
    NOTIFY_GAME_SETTINGS_CHANGE: "NotifyGameSettingsChange",
    NOTIFY_GAME_RESET: "NotifyGameReset",
    NOTIFY_GAME_SESSION_UPDATED: "NotifyGameSessionUpdated",
    NOTIFY_GAME_PLAYER_STATE_CHANGE: "NotifyGamePlayerStateChange",
}

# GameState
NEW_STATE, INITIALIZING, PRE_GAME, IN_GAME, POST_GAME = 0x0, 0x1, 0x82, 0x83, 0x4
STATE_NAMES = {0x0: "NEW_STATE", 0x1: "INITIALIZING", 0x2: "VIRTUAL", 0x82: "PRE_GAME",
               0x83: "IN_GAME", 0x4: "POST_GAME", 0x5: "MIGRATING", 0x6: "DESTRUCTING",
               0x7: "RESETABLE", 0x8: "REPLAY_SETUP"}
# PlayerState
RESERVED, QUEUED, ACTIVE_CONNECTING, ACTIVE_MIGRATING, ACTIVE_CONNECTED = 0, 1, 2, 3, 4
# DatalessContext (GameSetupReason member 0)
CREATE_GAME_SETUP_CONTEXT, JOIN_GAME_SETUP_CONTEXT = 0, 1
# PlayerRemovedReason
PLAYER_CONN_LOST, BLAZESERVER_CONN_LOST, GAME_DESTROYED, PLAYER_LEFT = 1, 2, 4, 6
# PlayerNetConnectionStatus (UpdateMeshConnection's STAT)
CONNECTED = 2
# GameDestructionReason
HOST_LEAVING = 2
# MatchmakingResult
SUCCESS_CREATED_GAME, SUCCESS_JOINED_NEW_GAME, SESSION_TIMED_OUT = 0, 1, 3
# GameSetupReason union members
DATALESS_SETUP, MATCHMAKING_SETUP = 0, 3

LOCALE_EN_US = 0x656E5553

TUNNEL_NET, TUNNEL_MASK = 0x0A420000, 0xFFFF0000  # the tunnel's virtual addresses, 10.66.x.y
HASHES_KEPT = 64  # desync hash frames kept per game for comparing
MATCHES_KEPT = 256  # matches whose players are remembered for their game reports


def vip_of(network: tuple[int, list[Field] | None]) -> int:
    """The tunnel address in a NetworkAddress (an XboxClientAddress's XNADDR starts with the
    address the copy advertises, in network order), or 0."""
    _member, fields = network
    xnaddr = next((f.value for f in fields or [] if f.tag == "XDDR"), b"")
    address = int.from_bytes(bytes(xnaddr[:4]), "big") if len(xnaddr) >= 4 else 0
    return address if address & TUNNEL_MASK == TUNNEL_NET else 0


@dataclass
class Player:
    connection: BlazeConnection
    network: tuple[int, list[Field] | None]  # a NetworkAddress union: (member, fields)
    slot: int = 0
    team: int = 0xFFFF
    state: int = ACTIVE_CONNECTING
    joined: int = dataclass_field(default_factory=lambda: int(time.time()))
    attributes: list = dataclass_field(default_factory=list)

    @property
    def id(self) -> int:
        return self.connection.user.id


@dataclass
class Game:
    id: int
    request: dict[str, Field]  # CreateGameRequest members, as sent
    host: Player
    players: list[Player] = dataclass_field(default_factory=list)
    state: int = INITIALIZING
    session: bytes = b""        # XSES: the host's Xbox session info, once it has made one
    nonce: bytes = b""          # XNNC
    attributes: list = dataclass_field(default_factory=list)
    settings: int = 0
    # Matchmaking sessions waiting for the host to finish setting up (finalizeGameCreation)
    # before they join.
    waiting: list[MatchmakingSession] = dataclass_field(default_factory=list)
    # Peer links reported up (updateMeshConnection): (reporting player id, other player id).
    links: set[tuple[int, int]] = dataclass_field(default_factory=set)
    # Desync hashes of the match being played: frame -> tunnel address -> hash, each address's
    # own match count, and the frame of the first mismatch.
    hashes: dict[int, dict[int, int]] = dataclass_field(default_factory=dict)
    hash_matches: dict[int, int] = dataclass_field(default_factory=dict)
    desync_frame: int | None = None

    def value(self, tag: str, default=None):
        f = self.request.get(tag)
        return default if f is None else f.value

    @property
    def name(self) -> str:
        return self.value("GNAM", "")

    @property
    def capacity(self) -> int:
        return self.value("PMAX", 2)

    def player(self, player_id: int) -> Player | None:
        return next((p for p in self.players if p.id == player_id), None)


@dataclass
class MatchmakingSession:
    """One player's search (startMatchmaking) until it finds a game, is cancelled or times
    out."""
    id: int
    connection: BlazeConnection
    request: dict[str, Field]
    compat: int = 0  # the copy's compat id (build and mod set), from the tunnel
    timer: asyncio.TimerHandle | None = None

    def value(self, tag: str, default=None):
        f = self.request.get(tag)
        return default if f is None else f.value

    @property
    def rules(self) -> dict[str, list]:
        """The search's generic rules (CRIT.RLST): attribute name -> (threshold, values)."""
        criteria = {f.tag: f.value for f in self.value("CRIT", [])}
        rules = {}
        for rule in criteria.get("RLST", []):
            r = {f.tag: f.value for f in rule}
            rules[r.get("NAME", "")] = (r.get("THLD", ""), r.get("VALU", []))
        return rules

    @property
    def key(self) -> tuple:
        """What two searches must share to be paired: the exact-match rules (game mode, room,
        category, matchup), the game's protocol version and the compat id (the same build and
        mod set, or the match would desync)."""
        exact = sorted((name, tuple(values)) for name, (threshold, values) in self.rules.items()
                       if threshold == "OSDK_matchExact")
        return (self.value("GVER", ""), self.value("NTOP", 0), tuple(exact), self.compat)

    def game_attributes(self) -> list[tuple[str, str]]:
        """Game attributes for a game made from this search: its rules' wanted values."""
        attributes = {name: values[0] for name, (threshold, values) in self.rules.items()
                      if len(values) == 1 and values[0] != "abstain"}
        attributes.setdefault("OSDK_rosterVersion", "4294967295")
        return sorted(attributes.items())

    def setup_context(self, result: int) -> Field:
        """GameSetupReason member 3, MatchmakingSetupContext."""
        user = self.connection.user
        return union("REAS", MATCHMAKING_SETUP, struct("VALU", [
            i("FIT", 100), i("MAXF", 100), i("MSID", self.id), i("RSLT", result),
            i("USID", user.id)]))


class GameManager:
    """The server's games. One instance, shared by every connection."""

    def __init__(self) -> None:
        self.games: dict[int, Game] = {}
        self.ids = itertools.count(1)
        self.searches: dict[int, MatchmakingSession] = {}
        self.search_ids = itertools.count(1)
        # A tunnel address's compat id (set by the server to read the tunnel's notes).
        self.compat_of: Callable[[int], int] = lambda vip: 0
        self.desyncs = 0
        # Who played each match (game id -> player ids, from IN_GAME on), so a game report
        # that comes after its game is gone can still be checked; the last MATCHES_KEPT.
        self.match_players: dict[int, set[int]] = {}

    def handlers(self, connection: BlazeConnection) -> dict:
        def bound(method):
            return lambda request: method(connection, request)
        return {
            (GAME_MANAGER, 0x1): bound(self.create_game),
            (GAME_MANAGER, 0x2): bound(self.destroy_game),
            (GAME_MANAGER, 0x3): bound(self.advance_game_state),
            (GAME_MANAGER, 0x4): bound(self.set_game_settings),
            (GAME_MANAGER, 0x7): bound(self.set_game_attributes),
            (GAME_MANAGER, 0x9): bound(self.join_game),
            (GAME_MANAGER, 0xB): bound(self.remove_player),
            (GAME_MANAGER, 0xD): bound(self.start_matchmaking),
            (GAME_MANAGER, 0xE): bound(self.cancel_matchmaking),
            (GAME_MANAGER, 0xF): bound(self.finalize_game_creation),
            (GAME_MANAGER, 0x1A): bound(self.update_game_session),
            (GAME_MANAGER, 0x1D): bound(self.update_mesh_connection),
        }

    # --- building the game's records ---------------------------------------------------

    @staticmethod
    def host_info(game: Game) -> list[Field]:
        """HostInfo: the host player and its slot."""
        return [i("HPID", game.host.id), i("HSLT", 0)]

    def game_data(self, game: Game) -> list[Field]:
        """ReplicatedGameData, members in the game's wire order."""
        v = game.value
        return [
            lst("ADMN", INT, [game.host.id]),
            mp("ATTR", STRING, STRING, game.attributes),
            lst("CAP", INT, v("PCAP", [0, game.capacity])),
            mp("CRIT", STRING, STRING, v("CRIT", [])),
            i("GID", game.id),
            s("GNAM", game.name),
            i("GPVH", 0),
            i("GSET", game.settings),
            i("GSID", game.id),
            i("GSTA", game.state),
            s("GTYP", v("GTYP", "")),
            lst("HNET", STRUCT, [game.host.network]),
            i("HSES", game.id),
            i("IGNO", v("IGNO", 0)),
            mp("MATR", STRING, STRING, []),
            i("MCAP", game.capacity),
            struct("NQOS", [i("DBPS", 0), i("NATT", 0), i("UBPS", 0)]),
            i("NRES", v("NRES", 0)),
            i("NTOP", v("NTOP", 0x82)),
            s("PGID", v("PGID", "")),
            blob("PGSR", v("PGSC", b"")),
            struct("PHST", self.host_info(game)),
            i("PRES", v("PRES", 1)),
            s("PSAS", ""),
            i("QCAP", v("QCAP", 0)),
            i("SEED", game.id * 2654435761 & 0xFFFFFFFF),
            i("TCAP", v("TCAP", 0)),
            struct("THST", self.host_info(game)),
            lst("TIDS", INT, []),
            s("UUID", f"nbajam-ofe-game-{game.id}"),
            i("VOIP", v("VOIP", 0)),
            s("VSTR", v("VSTR", "")),
            blob("XNNC", game.nonce),
            blob("XSES", game.session),
        ]

    @staticmethod
    def player_data(game: Game, player: Player) -> list[Field]:
        """ReplicatedGamePlayer, members in the game's wire order."""
        user = player.connection.user
        member, address = player.network
        return [
            blob("BLOB", b""),
            i("EXID", user.xuid),
            i("GID", game.id),
            i("LOC", LOCALE_EN_US),
            s("NAME", user.gamertag),
            mp("PATT", STRING, STRING, player.attributes),
            i("PID", user.id),
            union("PNET", member, None if address is None else struct("VALU", address)),
            i("SID", game.players.index(player)),
            i("SLOT", player.slot),
            i("STAT", player.state),
            i("TIDX", player.team),
            i("TIME", player.joined),
            Field("UGID", tdf.OBJECT_ID, (0, 0, 0)),
            i("UID", user.id),
        ]

    def setup(self, game: Game, context: int | Field) -> list[Field]:
        """NotifyGameSetup: the whole game, for a player who just created or joined it. The
        reason is a DatalessContext, or a whole GameSetupReason (after matchmaking)."""
        reason = context if isinstance(context, Field) else union(
            "REAS", DATALESS_SETUP, struct("VALU", [i("DCTX", context)]))
        return [
            struct("GAME", self.game_data(game)),
            lst("PROS", STRUCT, [self.player_data(game, p) for p in game.players]),
            reason,
        ]

    # --- sending -----------------------------------------------------------------------

    @staticmethod
    def push(connection: BlazeConnection, command: int, fields: list[Field]) -> None:
        """A notification sent now (to a connection other than the one being answered)."""
        connection.push(GAME_MANAGER, command, fields)

    def broadcast(self, game: Game, command: int, fields: list[Field],
                  skip: BlazeConnection | None = None) -> None:
        for player in game.players:
            if player.connection is not skip:
                self.push(player.connection, command, fields)

    def set_state(self, game: Game, state: int) -> None:
        if game.state == state:
            return
        log.info("game %d: %s -> %s", game.id, STATE_NAMES.get(game.state, game.state),
                 STATE_NAMES.get(state, state))
        game.state = state
        if state == IN_GAME:  # a new match: its lockstep frames count from 0
            game.hashes.clear()
            game.desync_frame = None
            self.match_players[game.id] = {p.id for p in game.players}
            while len(self.match_players) > MATCHES_KEPT:
                self.match_players.pop(next(iter(self.match_players)))
        self.broadcast(game, NOTIFY_GAME_STATE_CHANGE, [i("GID", game.id), i("GSTA", state)])

    def set_player_state(self, game: Game, player: Player, state: int) -> None:
        if player.state == state:
            return
        player.state = state
        self.broadcast(game, NOTIFY_GAME_PLAYER_STATE_CHANGE,
                       [i("GID", game.id), i("PID", player.id), i("STAT", state)])
        if state == ACTIVE_CONNECTED:
            self.broadcast(game, NOTIFY_PLAYER_JOIN_COMPLETED,
                           [i("GID", game.id), i("PID", player.id)])

    def game_of(self, request: list[Field]) -> Game | None:
        gid = next((f.value for f in request if f.tag == "GID"), None)
        game = self.games.get(gid)
        if game is None:
            log.warning("game manager: no game %r", gid)
        return game

    # --- commands ----------------------------------------------------------------------

    def create_game(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        """CreateGameResponse, then NotifyGameSetup with the creator as host. The creator's
        own state starts ACTIVE_CONNECTED: there is nobody yet to connect to."""
        self.leave_all(connection, PLAYER_LEFT)
        fields = {f.tag: f for f in request}
        networks = fields.get("HNET")
        network = networks.value[0] if networks and networks.value else (tdf.UNION_UNSET, None)
        host = Player(connection, network, slot=fields["SLOT"].value if "SLOT" in fields else 0,
                      team=fields["TIDX"].value if "TIDX" in fields else 0xFFFF,
                      state=ACTIVE_CONNECTED)
        game = Game(next(self.ids), fields, host, [host],
                    attributes=list(fields["ATTR"].value) if "ATTR" in fields else [],
                    settings=fields["GSET"].value if "GSET" in fields else 0)
        self.games[game.id] = game
        connection.game = game
        log.info("game %d created by %s (%r, mode %s, up to %d players)", game.id,
                 connection.user.gamertag, game.name,
                 dict(game.attributes).get("OSDK_gameMode"), game.capacity)
        connection.notify(GAME_MANAGER, NOTIFY_GAME_SETUP,
                          self.setup(game, CREATE_GAME_SETUP_CONTEXT))
        return [i("GID", game.id)]

    def join_game(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        """JoinGameResponse; the joiner gets NotifyGameSetup, the others NotifyPlayerJoining."""
        game = self.game_of(request)
        if game is None:
            return connection.error(GAME_MANAGER, "GAMEMANAGER_ERR_INVALID_GAME_ID")
        if len(game.players) >= game.capacity:
            return connection.error(GAME_MANAGER, "GAMEMANAGER_ERR_GAME_FULL")
        self.leave_all(connection, PLAYER_LEFT)
        fields = {f.tag: f for f in request}
        self.add_player(game, connection, fields)
        connection.notify(GAME_MANAGER, NOTIFY_GAME_SETUP,
                          self.setup(game, JOIN_GAME_SETUP_CONTEXT))
        return [i("GID", game.id)]

    @staticmethod
    def network_of(fields: dict[str, Field]) -> tuple[int, list[Field] | None]:
        """A request's PNET union as a (member, fields) NetworkAddress."""
        network = fields.get("PNET")
        if network is None or network.value is None:
            return (tdf.UNION_UNSET, None)
        return (network.extra, network.value.value)

    def add_player(self, game: Game, connection: BlazeConnection,
                   fields: dict[str, Field]) -> Player:
        """Adds a joining player (ACTIVE_CONNECTING until it links to the others) and tells
        the members already in the game."""
        player = Player(connection, self.network_of(fields),
                        slot=fields["SLOT"].value if "SLOT" in fields else 0,
                        team=fields["TIDX"].value if "TIDX" in fields else 0xFFFF)
        game.players.append(player)
        connection.game = game
        log.info("game %d: %s joins (%d of %d)", game.id, connection.user.gamertag,
                 len(game.players), game.capacity)
        self.broadcast(game, NOTIFY_PLAYER_JOINING,
                       [i("GID", game.id), struct("PDAT", self.player_data(game, player))],
                       skip=connection)
        return player

    # --- matchmaking -------------------------------------------------------------------

    def start_matchmaking(self, connection: BlazeConnection,
                          request: list[Field]) -> list[Field]:
        """StartMatchmakingResponse. The search waits for another one with the same key; the
        older of the two hosts the game. With nobody found within DUR it times out (the game
        then usually searches again)."""
        self.cancel_searches(connection)
        self.leave_all(connection, PLAYER_LEFT)
        fields = {f.tag: f for f in request}
        search = MatchmakingSession(next(self.search_ids), connection, fields,
                                    compat=self.compat_of(vip_of(self.network_of(fields))))
        log.info("matchmaking %d: %s searching (compat %08x, key %s, %d ms)", search.id,
                 connection.user.gamertag, search.compat, search.key[:3], search.value("DUR", 0))
        other = next((o for o in self.searches.values() if o.key == search.key
                      and o.connection.user.id != connection.user.id), None)
        if other is None:
            self.searches[search.id] = search
            duration = max(search.value("DUR", 20000), 1000) / 1000
            search.timer = asyncio.get_running_loop().call_later(
                duration, self.search_timed_out, search)
        else:
            # The reply (with the session id) must reach the game before the setup.
            asyncio.get_running_loop().call_soon(self.matched, other, search)
        return [i("MSID", search.id)]

    def matched(self, host: MatchmakingSession, joiner: MatchmakingSession) -> None:
        self.end_search(host)
        if host.connection.user is None or joiner.connection.user is None:
            return
        fields = dict(host.request)
        size = {f.tag: f.value for f in next(
            (f.value for f in host.value("CRIT", []) if f.tag == "SIZE"), [])}
        fields["PMAX"] = i("PMAX", max(2, min(size.get("PCAP", 4), 4)))
        # A game's CRIT is its entry criteria (a map); a search's CRIT is its rules and its
        # entry criteria come as ECRI.
        fields["CRIT"] = mp("CRIT", STRING, STRING, host.value("ECRI", []))
        fields["GTYP"] = s("GTYP", f"gameType{dict(host.game_attributes()).get('OSDK_gameMode', 0)}")
        player = Player(host.connection, self.network_of(host.request), state=ACTIVE_CONNECTED)
        game = Game(next(self.ids), fields, player, [player],
                    attributes=host.game_attributes(), settings=host.value("GSET", 0))
        self.games[game.id] = game
        host.connection.game = game
        game.waiting.append(joiner)
        log.info("matchmaking: %s and %s matched; game %d hosted by %s", host.connection.user
                 .gamertag, joiner.connection.user.gamertag, game.id, host.connection.user.gamertag)
        self.push(host.connection, NOTIFY_GAME_SETUP,
                  self.setup(game, host.setup_context(SUCCESS_CREATED_GAME)))

    def admit_waiting(self, game: Game) -> None:
        """Once the host has set the game up, the players matched into it join."""
        for search in game.waiting:
            connection = search.connection
            if connection.user is None or self.games.get(game.id) is not game:
                continue
            self.add_player(game, connection, search.request)
            self.push(connection, NOTIFY_GAME_SETUP,
                      self.setup(game, search.setup_context(SUCCESS_JOINED_NEW_GAME)))
        game.waiting.clear()

    def search_timed_out(self, search: MatchmakingSession) -> None:
        if self.searches.get(search.id) is not search:
            return
        self.end_search(search)
        log.info("matchmaking %d: %s found nobody", search.id, search.connection.user.gamertag
                 if search.connection.user else "?")
        if search.connection.user:
            self.push(search.connection, NOTIFY_MATCHMAKING_FAILED, [
                i("MAXF", 100), i("MSID", search.id), i("RSLT", SESSION_TIMED_OUT),
                i("USID", search.connection.user.id)])

    def end_search(self, search: MatchmakingSession) -> None:
        self.searches.pop(search.id, None)
        if search.timer:
            search.timer.cancel()
            search.timer = None

    def cancel_matchmaking(self, connection: BlazeConnection,
                           request: list[Field]) -> list[Field]:
        search = self.searches.get(next((f.value for f in request if f.tag == "MSID"), 0))
        if search and search.connection is connection:
            log.info("matchmaking %d: cancelled", search.id)
            self.end_search(search)
        return []

    def cancel_searches(self, connection: BlazeConnection) -> None:
        for search in [s for s in self.searches.values() if s.connection is connection]:
            self.end_search(search)
        for game in self.games.values():
            game.waiting = [w for w in game.waiting if w.connection is not connection]

    def advance_game_state(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        if game:
            self.set_state(game, next(f.value for f in request if f.tag == "GSTA"))
        return []

    def finalize_game_creation(self, connection: BlazeConnection,
                               request: list[Field]) -> list[Field]:
        """The host has set up its side (its Xbox session); the game opens: PRE_GAME."""
        game = self.game_of(request)
        if game:
            self.update_session(game, request)
            self.set_state(game, PRE_GAME)
            asyncio.get_running_loop().call_soon(self.admit_waiting, game)
        return []

    def update_game_session(self, connection: BlazeConnection,
                            request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        if game:
            self.update_session(game, request)
            self.broadcast(game, NOTIFY_GAME_SESSION_UPDATED, [
                i("GID", game.id), blob("XNNC", game.nonce), blob("XSES", game.session)],
                skip=connection)
        return []

    @staticmethod
    def update_session(game: Game, request: list[Field]) -> None:
        for f in request:
            if f.tag == "XSES" and f.value:
                game.session = f.value
            elif f.tag == "XNNC" and f.value:
                game.nonce = f.value

    def set_game_settings(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        if game:
            game.settings = next((f.value for f in request if f.tag == "GSET"), game.settings)
            self.broadcast(game, NOTIFY_GAME_SETTINGS_CHANGE,
                           [i("ATTR", game.settings), i("GID", game.id)])
        return []

    def set_game_attributes(self, connection: BlazeConnection,
                            request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        if game:
            changes = next((f.value for f in request if f.tag == "ATTR"), [])
            merged = dict(game.attributes)
            merged.update(changes)
            game.attributes = sorted(merged.items())
            self.broadcast(game, NOTIFY_GAME_ATTRIB_CHANGE,
                           [mp("ATTR", STRING, STRING, changes), i("GID", game.id)])
        return []

    def update_mesh_connection(self, connection: BlazeConnection,
                               request: list[Field]) -> list[Field]:
        """A player reports its links to other players. A joining player becomes
        ACTIVE_CONNECTED (and its join completes) only once both ends of its link to every
        other member have reported it: the game sets up its side of a link (OSDK's message
        stream to that player) when its own end connects, and a join completed before that
        leaves the stream unmade."""
        game = self.game_of(request)
        me = game and game.player(connection.user.id)
        if not me:
            return []
        for target in next((f.value for f in request if f.tag == "TARG"), []):
            values = {f.tag: f.value for f in target}
            other = game.player(values.get("PID"))
            log.info("game %d: %s -> %s link status %s", game.id, connection.user.gamertag,
                     other.connection.user.gamertag if other else values.get("PID"),
                     values.get("STAT"))
            if not other:
                continue
            if values.get("STAT") == CONNECTED:
                game.links.add((me.id, other.id))
            else:
                game.links.discard((me.id, other.id))
        for player in list(game.players):
            if player.state == ACTIVE_CONNECTING and all(
                    (player.id, o.id) in game.links and (o.id, player.id) in game.links
                    for o in game.players if o is not player):
                self.set_player_state(game, player, ACTIVE_CONNECTED)
        return []

    def remove_player(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        values = {f.tag: f.value for f in request}
        if game:
            player = game.player(values.get("PID", connection.user.id))
            if player:
                self.remove(game, player, values.get("REAS", PLAYER_LEFT))
        return []

    def destroy_game(self, connection: BlazeConnection, request: list[Field]) -> list[Field]:
        game = self.game_of(request)
        if game:
            self.destroy(game, next((f.value for f in request if f.tag == "REAS"), 0))
            return [i("GID", game.id)]
        return []

    # --- leaving -----------------------------------------------------------------------

    def remove(self, game: Game, player: Player, reason: int) -> None:
        log.info("game %d: %s leaves (reason %d)", game.id, player.connection.user.gamertag,
                 reason)
        self.broadcast(game, NOTIFY_PLAYER_REMOVED, [
            i("CNTX", 0), i("GID", game.id), i("PID", player.id), i("REAS", reason)])
        game.players.remove(player)
        game.links = {link for link in game.links if player.id not in link}
        if player.connection.game is game:
            player.connection.game = None
        if not game.players:
            self.games.pop(game.id, None)
            log.info("game %d: empty, removed", game.id)
        elif player is game.host:
            # No host migration yet: the game ends for everyone.
            self.destroy(game, HOST_LEAVING)

    def destroy(self, game: Game, reason: int) -> None:
        log.info("game %d destroyed (reason %d)", game.id, reason)
        self.broadcast(game, NOTIFY_GAME_REMOVED, [i("GID", game.id), i("REAS", reason)])
        for player in game.players:
            if player.connection.game is game:
                player.connection.game = None
        game.players.clear()
        self.games.pop(game.id, None)

    def disconnected(self, connection: BlazeConnection) -> None:
        self.cancel_searches(connection)
        self.leave_all(connection, BLAZESERVER_CONN_LOST)

    def leave_all(self, connection: BlazeConnection, reason: int) -> None:
        """Takes a connection out of its game (on a new game, or when it disconnects)."""
        game = getattr(connection, "game", None)
        if game and connection.user:
            player = game.player(connection.user.id)
            if player:
                self.remove(game, player, reason)

    # --- desync hashes -----------------------------------------------------------------

    def game_of_vip(self, vip: int) -> Game | None:
        return next((g for g in self.games.values()
                     if any(vip_of(p.network) == vip for p in g.players)), None)

    def lockstep_hash(self, vip: int, match: int, frame: int,
                      value: int) -> list[tuple[int, int, int]]:
        """A player's desync hash for a lockstep frame (from the tunnel). Returns the
        (address, match, frame) of every player to tell about a mismatch, the first time a
        game's hashes differ."""
        game = self.game_of_vip(vip)
        if game is None:
            return []
        if game.hash_matches.get(vip) != match:  # this copy started another match
            game.hash_matches[vip] = match
            for by_vip in game.hashes.values():
                by_vip.pop(vip, None)
        by_vip = game.hashes.setdefault(frame, {})
        by_vip[vip] = value
        while len(game.hashes) > HASHES_KEPT:
            del game.hashes[min(game.hashes)]
        if len(set(by_vip.values())) < 2 or game.desync_frame is not None:
            return []
        game.desync_frame = frame
        self.desyncs += 1
        log.warning("game %d: DESYNC at lockstep frame %d (about %d s in): %s", game.id, frame,
                    frame // 60, ", ".join(f"{ipaddress_text(v)} {h:016x}"
                                           for v, h in sorted(by_vip.items())))
        return [(v, game.hash_matches.get(v, 0), frame) for v in by_vip]


def ipaddress_text(address: int) -> str:
    return ".".join(str((address >> shift) & 0xFF) for shift in (24, 16, 8, 0))
