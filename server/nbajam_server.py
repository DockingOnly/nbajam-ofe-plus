"""NBA Jam OFE+ online server (POST_LAUNCH_ROADMAP.md, section 7). Work in progress.

One program: EA's redirector, which tells the game which Blaze server to use (this one); the
Blaze lobby (login, playgroups, the game manager and matchmaking in game_manager.py, game
reports and the Arena stats and leaderboards in stats.py); and NHL's UDP tunnel (tunnel.py),
which gives every game a virtual address and carries the match's peer-to-peer traffic, so
nobody opens ports. Every Blaze request is decoded and logged; ones without a handler get an
empty reply and a "no handler" line, so the log shows what the game asks for next.

    python server/nbajam_server.py [--host ADDRESS] [--blaze-port 10041] [--trace-tunnel]

Run the game with  --online=true --online_server=<this PC's address>  (two copies on one PC
also need their own --online_gamertag and --online_identity). Every TCP connection from the
game starts with an identity frame (the install's XUID and secret); a sign-in is accepted only
for the XUID its connection's frame proves (storage.py). The game reaches the redirector as an
Xbox LIVE title server: our XNet layer (src/nbajam_net.cpp) answers the title server lookup with
--online_server, and the game connects to its port 42124 in plain TCP (no SSL; on the Xbox,
LIVE secured the link).

Reply layouts come from the game itself: `python tools/blaze_tags.py <ClassName>` lists the
members a Blaze class decodes, in wire order.

Facing the internet (docs/PUBLIC_HOSTING.md items 15 to 17): connections are capped in all and
per address, and new ones per address per second; a connection must sign in within
LOGIN_TIMEOUT and is closed after IDLE_TIMEOUT without a request (the game pings every 15 s);
requests past REQUEST_RATE a second are slowed down, and a connection that keeps it up is
closed; signed-in players are capped, and so is how many new identities one address makes an
hour. A malformed request fails only its own connection. Game reports count only when they
agree (reports.py). Bans and blocked gamertag words come from the database (server/admin.py),
reloaded every BAN_REFRESH seconds; a banned player still connected is closed then.
"""

from __future__ import annotations

import argparse
import asyncio
import hashlib
import ipaddress
import logging
import random
import secrets
import socket
import struct as struct_module
import time
from dataclasses import dataclass
from pathlib import Path

from blaze import tdf
import game_manager
import stats
from game_manager import BadRequest, GameManager
from reports import MatchReports
from storage import BAN_ADDRESS, XUID_USER_MASK, Storage
from tunnel import HEADER, K_DATA, Bucket, Tunnel
from blaze.tdf import INT, STRING, STRUCT, Field, blob, i, lst, mp, s, struct, union

REDIRECTOR_PORT = 42124
BLAZE_PORT = 10041

REPLY, NOTIFY, ERROR_REPLY = 0x1000, 0x2000, 0x3000

AUTHENTICATION, GAME_MANAGER, REDIRECTOR, PLAYGROUPS, STATS, UTIL = 0x1, 0x4, 0x5, 0x6, 0x7, 0x9
CENSUS_DATA = 0xA
GAME_REPORTING_LEGACY = 0xC  # the older game reporting component, which this game uses
MESSAGING, ASSOCIATION_LISTS, GAME_REPORTING, USER_SESSIONS = 0xF, 0x19, 0x1C, 0x7802

COMPONENTS = {AUTHENTICATION: "authentication", GAME_MANAGER: "game manager",
              REDIRECTOR: "redirector", PLAYGROUPS: "playgroups", STATS: "stats", UTIL: "util",
              CENSUS_DATA: "census data", MESSAGING: "messaging",
              0x15: "rooms", ASSOCIATION_LISTS: "association lists", 0x8C9: "OSDK settings",
              GAME_REPORTING: "game reporting", USER_SESSIONS: "user sessions",
              GAME_REPORTING_LEGACY: "game reporting (legacy)"}

COMMANDS = {
    (REDIRECTOR, 0x1): "getServerInstance",
    (UTIL, 0x1): "fetchClientConfig", (UTIL, 0x2): "ping", (UTIL, 0x3): "setClientData",
    (UTIL, 0x4): "localizeStrings", (UTIL, 0x5): "getTelemetryServer",
    (UTIL, 0x6): "getTickerServer", (UTIL, 0x7): "preAuth", (UTIL, 0x8): "postAuth",
    (UTIL, 0xA): "userSettingsLoad", (UTIL, 0xB): "userSettingsSave",
    (UTIL, 0xC): "userSettingsLoadAll", (UTIL, 0xE): "deleteUserSettings",
    (UTIL, 0x14): "filterForProfanity", (UTIL, 0x15): "fetchQosConfig",
    (UTIL, 0x16): "setClientMetrics", (UTIL, 0x17): "setConnectionState",
    (UTIL, 0x18): "getPssConfig", (UTIL, 0x19): "getUserOptions", (UTIL, 0x1A): "setUserOptions",
    (AUTHENTICATION, 0x28): "login", (AUTHENTICATION, 0x32): "silentLogin",
    (AUTHENTICATION, 0x3C): "expressLogin", (AUTHENTICATION, 0x46): "logout",
    (AUTHENTICATION, 0x6E): "loginPersona", (AUTHENTICATION, 0x96): "xboxCreateAccount",
    (AUTHENTICATION, 0xA0): "xboxAssociateAccount", (AUTHENTICATION, 0xAA): "xboxLogin",
    (AUTHENTICATION, 0x1D): "listUserEntitlements2",
    (PLAYGROUPS, 0x1): "createPlaygroup", (PLAYGROUPS, 0x2): "destroyPlaygroup",
    (PLAYGROUPS, 0x3): "joinPlaygroup", (PLAYGROUPS, 0x4): "leavePlaygroup",
    (PLAYGROUPS, 0x5): "setPlaygroupAttributes", (PLAYGROUPS, 0x6): "setMemberAttributes",
    (PLAYGROUPS, 0x7): "kickPlaygroupMember", (PLAYGROUPS, 0x8): "setPlaygroupJoinControls",
    (PLAYGROUPS, 0x9): "finalizePlaygroupCreation", (PLAYGROUPS, 0xA): "lookupPlaygroupInfo",
    (PLAYGROUPS, 0xB): "resetPlaygroupSession",
    (PLAYGROUPS, 0x33): "NotifyJoinPlaygroup",
    (STATS, 0x1): "getStatDescs", (STATS, 0x2): "getStats", (STATS, 0x3): "getStatGroupList",
    (STATS, 0x4): "getStatGroup", (STATS, 0x5): "getStatsByGroup", (STATS, 0x6): "getDateRange",
    (STATS, 0x7): "getEntityCount", (STATS, 0xA): "getLeaderboardGroup",
    (STATS, 0xB): "getLeaderboardFolderGroup", (STATS, 0xC): "getLeaderboard",
    (STATS, 0xD): "getCenteredLeaderboard", (STATS, 0xE): "getFilteredLeaderboard",
    (STATS, 0xF): "getKeyScopesMap", (STATS, 0x10): "getStatsByGroupAsync",
    (STATS, 0x12): "getLeaderboardEntityCount", (STATS, 0x13): "getStatCategoryList",
    (STATS, 0x32): "GetStatsAsyncNotification",
    (GAME_REPORTING_LEGACY, 0x1): "submitGameReport",
    (STATS, 0x11): "getLeaderboardTreeAsync", (STATS, 0x33): "GetLeaderboardTreeNotification",
    (CENSUS_DATA, 0x1): "subscribeToCensusData", (CENSUS_DATA, 0x2): "unsubscribeFromCensusData",
    (CENSUS_DATA, 0x3): "getRegionCounts",
}
COMMANDS.update({(GAME_MANAGER, k): v for k, v in game_manager.COMMANDS.items()})
# The game manager's notification ids overlap its command ids; the other components'
# notifications are in COMMANDS (capitalised, where the commands are not).
NOTIFICATION_NAMES = {(GAME_MANAGER, k): v for k, v in game_manager.NOTIFICATIONS.items()}
NOTIFICATION_NAMES.update({key: name for key, name in COMMANDS.items()
                           if key[0] != GAME_MANAGER and name[0].isupper()})

# Requests the game sends that an empty reply serves (seen in full matches): they log at info,
# so a "no handler" warning means something new.
EMPTY_REPLY_OK = {
    (AUTHENTICATION, 0x1E), (PLAYGROUPS, 0x2), (PLAYGROUPS, 0x9), (UTIL, 0x5),
    (MESSAGING, 0x1), (MESSAGING, 0x2), (0x15, 0xA), (0x15, 0xB), (0x15, 0x96),
    (USER_SESSIONS, 0x8), (USER_SESSIONS, 0x14),
}

# Blaze error codes: (code << 16) | component; the reply's header carries the code.
ERRORS = {"GAMEMANAGER_ERR_INVALID_GAME_ID": 0x20004, "GAMEMANAGER_ERR_GAME_FULL": 0x40004,
          "AUTH_ERR_INVALID_TOKEN": 0xD0001}

# Config sections the game fetches after preAuth (Util fetchClientConfig, CFID). OSDK merges
# them into one dictionary collection.
CLIENT_CONFIG: dict[str, dict[str, str]] = {
    # Roster updates. The game compares ROSTER_VER with its own roster version as a string
    # and offers a download (from ROSTER_URL) on any mismatch. 4294967295 is the version of
    # the roster on the disc, which is the one everyone plays with here.
    "OSDK_CORE": {"ROSTER_URL": "ROSTER_URL", "ROSTER_VER": "ROSTER_VER"},
    "OSDK_ROSTER": {"ROSTER_VER": "4294967295"},
    # The same for the game's custom data file (slot 1), compared by CRC.
    "OSDK_CUSTOM_DATA": {"OSDK_CUSTOMDATAFILE_CRC_1": "4294967295"},
}

# OSDK's settings component: integer settings the game reads by name. The Arena ones crash
# the game when missing (a null setting on reaching Online Arena). EA's values aren't in the
# game; these are ours. Medal thresholds are wins within the Arena week (server/stats.py), a
# medal every 5, the game's own step;
# the rewards (JAM points for each medal, shown as NEXT REWARD in the lobby) rise steeply so
# that a full week pays out well (3,850 for all five); to adjust once people play.
OSDK_SETTINGS = 0x8C9
INTEGER_SETTINGS: dict[str, int] = {
    "weeklyDay": 1,       # the Arena week ends on this day (0 = Sunday) ...
    "weeklyHour": 0,      # ... at this hour, UTC
    "O_BRONZE_THRES": 5,
    "O_SILVER_THRES": 10,
    "O_GOLD_THRES": 15,
    "O_PLATINUM_THRES": 20,
    "O_DIAMOND_THRES": 25,
    "O_BRONZE_RWD": 100,
    "O_SILVER_RWD": 250,
    "O_GOLD_RWD": 500,
    "O_PLATINUM_RWD": 1000,
    "O_DIAMOND_RWD": 2000,
}

# Blaze's own name for the game; the redirector request carries it as NAME.
SERVICE_NAME = "nbajam-2012-xbl2"

LOGIN_TIMEOUT = 60.0      # seconds from connecting to signing in (the game takes about 1)
IDLE_TIMEOUT = 180.0      # seconds without a request (the game pings every 15, pingPeriod)
REDIRECTOR_TIMEOUT = 30.0  # a redirector connection asks one thing
REQUEST_RATE, REQUEST_BURST = 20, 100  # requests a second per connection (sign-in: ~40)
THROTTLED_MAX = 600       # requests slowed down before a connection is closed (30 s of it)
CONNECT_RATE, CONNECT_BURST = 2, 20    # new connections a second per address
NEW_IDENTITIES_PER_HOUR = 10  # new players (identities) per address
MAX_WRITE_BUFFER = 1 << 20  # bytes waiting to go to a connection that doesn't read them
BAN_REFRESH = 10.0        # seconds between reloads of the bans and checks of who's online
# Requests a connection may send before signing in; the rest get an empty reply.
BEFORE_SIGN_IN = {(UTIL, 0x7), (UTIL, 0x1), (UTIL, 0x2), (AUTHENTICATION, 0xAA)}


@dataclass
class Limits:
    max_connections: int = 2000  # TCP connections in all (redirector and Blaze)
    max_per_ip: int = 16         # TCP connections from one address (a home or a carrier NAT)
    max_players: int = 1000      # players signed in

log = logging.getLogger("server")
status_log = logging.getLogger("status")


def component_name(component: int) -> str:
    return COMPONENTS.get(component, f"component {component:#x}")


def describe(packet: tdf.Packet) -> str:
    command = COMMANDS.get((packet.component, packet.command), f"command {packet.command:#x}")
    return (f"{component_name(packet.component)} {command} "
            f"(type {packet.type:#x}, id {packet.id})")


def field(fields: list[Field], tag: str, default=None):
    for f in fields:
        if f.tag == tag:
            return f.value
    return default


def info_field(fields: list[Field], tag: str, new_tag: str) -> Field:
    """A copy of one field under another tag (e.g. the host's network address)."""
    for f in fields:
        if f.tag == tag:
            return Field(new_tag, f.type, f.value, f.extra)
    return union(new_tag, tdf.UNION_UNSET, None)


def server_instance_info(host: str, ip: int, port: int) -> bytes:
    """Redirector::ServerInstanceInfo, with an IpAddress (ServerAddress union member 0)."""
    return tdf.encode([
        union("ADDR", 0, struct("VALU", [s("HOST", host), i("IP", ip), i("PORT", port)])),
        i("SECU", 0),  # plain TCP
        i("XDNS", 0),
    ])


# The identity frame the game sends ahead of its own bytes on every TCP connection to the
# server (src/nbajam_net.cpp, SendIdentityFrame): "NJID", version, XUID, the install's secret.
IDENTITY_FRAME = struct_module.Struct("<4sIQ32s")
IDENTITY_MAGIC, IDENTITY_VERSION = b"NJID", 1


class Timeout(ConnectionError):
    pass


async def read_packets(reader: asyncio.StreamReader, on_identity=None, timeout=None):
    """The Blaze packets of a connection. An identity frame at its start is taken off and
    given to on_identity as (XUID, SHA-256 of the secret). timeout() gives the seconds the
    next read may wait; past them the connection ends with Timeout."""
    buffer = b""
    start = True
    while True:
        try:
            chunk = await asyncio.wait_for(reader.read(65536),
                                           None if timeout is None else max(timeout(), 0.001))
        except asyncio.TimeoutError:
            raise Timeout("timed out") from None
        if not chunk:
            return
        buffer += chunk
        if start:
            if buffer[:4] == IDENTITY_MAGIC[:len(buffer)] and len(buffer) < IDENTITY_FRAME.size:
                continue  # all or part of a frame so far
            if buffer[:4] == IDENTITY_MAGIC:
                _, version, xuid, secret = IDENTITY_FRAME.unpack_from(buffer)
                buffer = buffer[IDENTITY_FRAME.size:]
                if on_identity and version == IDENTITY_VERSION:
                    on_identity((xuid, hashlib.sha256(secret).digest()))
            start = False
        while True:
            packet, buffer = tdf.decode_packet(buffer)
            if packet is None:
                break
            yield packet


@dataclass
class User:
    """A signed-in player. The id is Blaze's (BlazeId, also the persona and account id)."""
    id: int
    xuid: int
    gamertag: str
    session_key: str = ""


# UserSessions notifications.
USER_EXTENDED_DATA_UPDATE, USER_ADDED, USER_REMOVED, USER_UPDATED = 0x1, 0x2, 0x3, 0x5
# Playgroups and Stats notifications.
NOTIFY_JOIN_PLAYGROUP, GET_LEADERBOARD_TREE_NOTIFICATION = 0x33, 0x33
GET_STATS_ASYNC_NOTIFICATION = 0x32
# PersonaDetails::XTYP (ExternalRefType) and its status (PersonaStatus ACTIVE).
EXTERNAL_REF_XBOX, PERSONA_ACTIVE = 1, 1


class BlazeConnection:
    """One game connected to the Blaze port, from preAuth to logout."""

    def __init__(self, server: Server, writer: asyncio.StreamWriter, peer: str,
                 address: str = ""):
        self.server, self.writer, self.peer = server, writer, peer
        self.address = address  # the peer's IP address
        self.user: User | None = None
        now = time.monotonic()
        self.connected = self.last_request = now
        self.requests = Bucket(REQUEST_RATE, REQUEST_BURST, now)
        self.throttled = 0
        # The settings of this connection's last playgroup (createPlaygroup's PGRP).
        self.playgroup_settings: list[Field] = []
        # (XUID, secret hash) from the connection's identity frame, the only proof a sign-in
        # is taken on.
        self.identity: tuple[int, bytes] | None = None
        self.game = None  # the game_manager.Game this player is in
        self.error_code = 0  # set by error(): the handler's reply goes out as that error
        # Notifications a handler wants sent after its reply.
        self.after_reply: list[tuple[int, int, list[Field]]] = []
        self.handlers = {
            (UTIL, 0x7): self.pre_auth,
            (UTIL, 0x1): self.fetch_client_config,
            (UTIL, 0x2): self.ping,
            (UTIL, 0x8): self.post_auth,
            (UTIL, 0xA): self.user_settings_load,
            (UTIL, 0xB): self.user_settings_save,
            (UTIL, 0xC): self.user_settings_load_all,
            (AUTHENTICATION, 0xAA): self.xbox_login,
            (OSDK_SETTINGS, 0x1): self.fetch_settings,
            (OSDK_SETTINGS, 0x2): self.fetch_settings_groups,
            (PLAYGROUPS, 0x1): self.create_playgroup,
            (PLAYGROUPS, 0x3): self.join_playgroup,
            (STATS, 0x4): self.get_stat_group,
            (STATS, 0xA): self.get_leaderboard_group,
            (STATS, 0xC): self.get_leaderboard,
            (STATS, 0xE): self.get_filtered_leaderboard,
            (STATS, 0x10): self.get_stats_by_group_async,
            (STATS, 0x11): self.get_leaderboard_tree,
            (GAME_REPORTING_LEGACY, 0x1): self.submit_game_report,
            (CENSUS_DATA, 0x3): self.get_region_counts,
        }
        self.handlers.update(server.game_manager.handlers(self))

    def timeout(self) -> float:
        """Seconds until this connection is closed if nothing comes."""
        now = time.monotonic()
        idle = self.last_request + IDLE_TIMEOUT - now
        return idle if self.user else min(idle, self.connected + LOGIN_TIMEOUT - now)

    async def throttle(self) -> None:
        """Holds a request back while the connection is over its rate (TCP then slows the
        sender down); a connection that keeps it up is closed."""
        while not self.requests.allow(time.monotonic()):
            self.throttled += 1
            if self.throttled > THROTTLED_MAX:
                raise BadRequest(f"more than {REQUEST_RATE} requests a second, for too long")
            await asyncio.sleep(1 / REQUEST_RATE)

    def close(self, why: str) -> None:
        log.warning("blaze: %s%s: closed: %s", self.peer,
                    f" ({self.user.gamertag})" if self.user else "", why)
        self.writer.close()

    def notify(self, component: int, command: int, fields: list[Field]) -> None:
        """A notification to this connection, sent after the reply being built."""
        self.after_reply.append((component, command, fields))

    def push(self, component: int, command: int, fields: list[Field]) -> None:
        """A notification to this connection, sent now (from another player's request)."""
        self.send(component, command, fields, type=NOTIFY)

    def error(self, component: int, name: str) -> list[Field]:
        """Makes the current request's reply an error; returns its (empty) body."""
        self.error_code = ERRORS[name] >> 16
        log.info("blaze: replying with %s", name)
        return []

    def send(self, component: int, command: int, fields: list[Field], *, type: int = REPLY,
             id: int = 0, error: int = 0) -> None:
        body = tdf.encode(fields)
        if self.writer.is_closing():
            return
        self.writer.write(tdf.encode_packet(component, command, body, error=error, type=type,
                                            id=id))
        if self.writer.transport.get_write_buffer_size() > MAX_WRITE_BUFFER:
            self.close("it doesn't read what the server sends")
        names = NOTIFICATION_NAMES if type == NOTIFY else COMMANDS
        what = names.get((component, command), f"command {command:#x}")
        kind = {REPLY: "reply", NOTIFY: "notification", ERROR_REPLY: "error"}.get(type, hex(type))
        log.info("blaze -> %s %s %s%s", component_name(component), what, kind,
                 f" {error:#x}" if error else "")
        if fields:
            log.debug("%s", tdf.dump(fields))

    async def handle(self, packet: tdf.Packet) -> None:
        log.info("blaze <- %s\n%s", describe(packet), tdf.dump(packet.fields))
        self.last_request = time.monotonic()
        key = (packet.component, packet.command)
        handler = self.handlers.get(key)
        if handler is not None and self.user is None and key not in BEFORE_SIGN_IN:
            log.warning("blaze: %s: %s before signing in; empty reply", self.peer,
                        describe(packet))
            self.send(packet.component, packet.command, [], id=packet.id)
        elif handler is None:
            level = logging.INFO if (packet.component, packet.command) in EMPTY_REPLY_OK                 else logging.WARNING
            log.log(level, "blaze: no handler for %s; sending an empty reply", describe(packet))
            self.send(packet.component, packet.command, [], id=packet.id)
        else:
            fields = handler(packet.fields)
            error, self.error_code = self.error_code, 0
            self.send(packet.component, packet.command, fields, id=packet.id,
                      type=ERROR_REPLY if error else REPLY, error=error)
        for component, command, fields in self.after_reply:
            self.send(component, command, fields, type=NOTIFY)
        self.after_reply.clear()
        await self.writer.drain()

    # --- authentication -----------------------------------------------------------------

    def xbox_login(self, request: list[Field]) -> list[Field]:
        """Authentication::ConsoleLoginResponse. There are no Xbox LIVE tickets: the XUID is
        accepted only if this connection's identity frame proved it (the install's secret;
        storage.py), and the gamertag follows storage.py's rules."""
        xuid, asked = field(request, "XUID", 0), field(request, "GTAG", "Player")
        if not isinstance(xuid, int) or not isinstance(asked, str):
            raise BadRequest("xboxLogin without an XUID and a gamertag")
        identity, proof = xuid & ~XUID_USER_MASK, self.identity
        server = self.server
        ban = server.bans.identity(identity) if proof and proof[0] == identity else None
        why = ("no identity frame on the connection" if proof is None
               else "the frame proves another XUID" if proof[0] != identity
               else f"banned ({ban.describe()})" if ban
               else "the server is full" if server.players_online() >= server.limits.max_players
               else "too many new players from this address"
               if not server.storage.identity_known(identity) and not server.new_identity_allowed(
                   self.address)
               else "" if server.storage.claim_identity(identity, proof[1])
               else "another secret is kept for that XUID")
        if ban and ban.with_address and server.storage.identity_allowed(identity, proof[1]):
            # Only for the banned player themself (their secret): anyone can name an XUID.
            server.ban_address_too(ban, self.address)
        if why:
            log.warning("blaze: %s: sign-in as %016x (%s) refused: %s", self.peer, xuid, asked,
                        why)
            return self.error(AUTHENTICATION, "AUTH_ERR_INVALID_TOKEN")
        user = self.server.sign_in(xuid, asked)
        self.server.sign_out_others(self, user)
        self.user = user
        log.info("blaze: %s signed in as %s (Blaze id %d)%s", self.peer, user.gamertag, user.id,
                 "" if user.gamertag == asked else f", asked for {asked!r}")
        now = int(time.time())
        self.notify(USER_SESSIONS, USER_ADDED, [
            struct("DATA", self.extended_data()), struct("USER", self.user_identification())])
        self.notify(USER_SESSIONS, USER_UPDATED, [i("FLGS", 3), i("ID", user.id)])
        self.notify(USER_SESSIONS, USER_EXTENDED_DATA_UPDATE, [
            struct("DATA", self.extended_data()), i("USID", user.id)])
        return [
            i("AGUP", 0),
            i("NTOS", 0),
            s("PRIV", ""),
            struct("SESS", [
                i("BUID", user.id),
                i("FRST", 0),
                s("KEY", user.session_key),
                i("LLOG", now),
                s("MAIL", ""),
                struct("PDTL", [
                    s("DSNM", user.gamertag),
                    i("LAST", now),
                    i("PID", user.id),
                    i("STAS", PERSONA_ACTIVE),
                    i("XREF", user.xuid),
                    i("XTYP", EXTERNAL_REF_XBOX),
                ]),
                i("UID", user.id),
            ]),
            i("SPAM", 0),
            s("THST", ""),
            s("TURI", ""),
        ]

    def user_identification(self) -> list[Field]:
        user = self.user
        return [i("AID", user.id), i("ALOC", 0x656E5553), blob("EXBB", b""),
                i("EXID", user.xuid), i("ID", user.id), s("NAME", user.gamertag)]

    def extended_data(self) -> list[Field]:
        """UserSessionExtendedData; the network address comes later (updateNetworkInfo)."""
        return [
            union("ADDR", tdf.UNION_UNSET, None),
            s("BPS", "nbajam-ofe"),
            mp("CMAP", INT, INT, []),
            s("CTY", ""),
            Field("CVAR", tdf.INT_LIST, []),  # a VarIntList
            mp("DMAP", INT, INT, []),
            i("HWFG", 0),
            lst("PSLM", INT, [10]),
            struct("QDAT", [i("DBPS", 0), i("NATT", 0), i("UBPS", 0)]),
            i("UATT", 0),
            lst("ULST", tdf.OBJECT_ID, []),
        ]

    # --- util ---------------------------------------------------------------------------

    def pre_auth(self, request: list[Field]) -> list[Field]:
        """Util::PreAuthResponse: which components exist, client config and QoS sites."""
        host = self.server.host
        qos_site = [s("PSA", host), i("PSP", self.server.qos_port), s("SNA", "nbajam-ofe")]
        sites = [("nbajam-ofe", qos_site)] if self.server.qos_sites else []
        bandwidth = qos_site if self.server.qos_sites else [s("PSA", ""), i("PSP", 0), s("SNA", "")]
        return [
            s("ASRC", "303107"),
            lst("CIDS", INT, sorted(COMPONENTS)),
            struct("CONF", [mp("CONF", STRING, STRING, sorted(self.server.client_config.items()))]),
            s("INST", SERVICE_NAME),
            s("NASP", "cem_ea_id"),
            s("PILD", ""),
            s("PLAT", "xbl2"),
            struct("QOSS", [
                struct("BWPS", bandwidth),
                i("LNP", 10),
                mp("LTPS", STRING, STRUCT, sites),
                i("SVID", 0x45410805),
            ]),
            s("RSRC", "303107"),
            s("SVER", "Blaze 3.9.4.1 (NBA Jam OFE+)"),
        ]

    def fetch_client_config(self, request: list[Field]) -> list[Field]:
        """Util::FetchConfigResponse: the config section named in CFID (OSDK_CORE, ...)."""
        section = field(request, "CFID", "")
        values = CLIENT_CONFIG.get(section, {})
        log.info("blaze: client config %r: %d values", section, len(values))
        return [mp("CONF", STRING, STRING, sorted(values.items()))]

    def ping(self, request: list[Field]) -> list[Field]:
        return [i("STIM", int(time.time()))]

    # --- OSDK settings ------------------------------------------------------------------

    def fetch_settings(self, request: list[Field]) -> list[Field]:
        """OSDKSettings::FetchSettingsResponse: integer (LSIN) and string (LSST) settings."""
        integers = [[s("HLAB", ""), s("ID", name), s("LABL", ""), i("LOCF", 0),
                     mp("MPVL", INT, STRING, []), i("TOGG", 0), i("DEF", value)]
                    for name, value in INTEGER_SETTINGS.items()]
        # Members in tag order, as the game's decoder reads them.
        integers = [sorted(fields, key=lambda f: f.tag) for fields in integers]
        return [lst("LSIN", STRUCT, integers), lst("LSST", STRUCT, [])]

    def fetch_settings_groups(self, request: list[Field]) -> list[Field]:
        """OSDKSettings::FetchSettingsGroupsResponse: no server-defined groups."""
        return [lst("LGRP", STRUCT, [])]

    def user_settings_load(self, request: list[Field]) -> list[Field]:
        """Util::UserSettingsResponse for one key of the signed-in player's settings."""
        key = field(request, "KEY", "")
        data = self.server.storage.user_settings(self.user.id).get(key, "") if self.user else ""
        log.info("blaze: user setting %r = %r", key, data)
        return [s("DATA", data), s("KEY", key)]

    def user_settings_save(self, request: list[Field]) -> list[Field]:
        if self.user:
            key, data = field(request, "KEY", ""), field(request, "DATA", "")
            if not isinstance(key, str) or not isinstance(data, str):
                raise BadRequest("userSettingsSave without a key and data")
            if self.server.storage.save_user_setting(self.user.id, key, data):
                log.info("blaze: saved user setting %r = %r", key, data)
            else:
                log.warning("blaze: %s: user setting %r (%d characters) refused: too big or "
                            "too many", self.user.gamertag, key[:64], len(data))
        return []

    def user_settings_load_all(self, request: list[Field]) -> list[Field]:
        """Util::UserSettingsLoadAllResponse: every setting, key to data."""
        settings = self.server.storage.user_settings(self.user.id) if self.user else {}
        return [mp("SMAP", STRING, STRING, sorted(settings.items()))]

    # --- playgroups, leaderboards, census -------------------------------------------------

    def create_playgroup(self, request: list[Field]) -> list[Field]:
        """Playgroups::JoinPlaygroupResponse, then NotifyJoinPlaygroup. On entering Online
        Arena the game makes a playgroup (a party) of its signed-in players; the server keeps
        the game's own settings and adds the id and the owner."""
        self.playgroup_settings = field(request, "PGRP", [])
        return self.new_playgroup(self.playgroup_settings)

    def join_playgroup(self, request: list[Field]) -> list[Field]:
        """Playgroups::JoinPlaygroupResponse, then NotifyJoinPlaygroup. From the third visit to
        the lobby on, the game joins playgroup 0 instead of creating one (it also stops making
        the lobby's own game); an empty reply left that visit on "Please Wait". Playgroups are
        one player's own for now, so this makes a new one with the settings of the
        connection's last."""
        log.info("blaze: joinPlaygroup %d: a new playgroup instead", field(request, "PGID", 0))
        return self.new_playgroup(self.playgroup_settings)

    def new_playgroup(self, settings: list[Field]) -> list[Field]:
        info = {f.tag: f for f in settings}
        info["PGID"] = i("PGID", self.server.new_playgroup_id())
        info["OWNR"] = i("OWNR", self.user.id if self.user else 0)
        info = sorted(info.values(), key=lambda f: f.tag)
        log.info("blaze: playgroup %d (%r) created", field(info, "PGID"), field(info, "NAME"))
        member = [
            mp("ATTR", STRING, STRING, []),
            i("JTIM", int(time.time())),
            i("PERM", 0xFFFF),  # PlaygroupMemberPermissions: the owner may do everything
            info_field(info, "HNET", "PNET"),
            i("SID", 0),
            struct("USER", self.user_identification()),
        ]
        self.notify(PLAYGROUPS, NOTIFY_JOIN_PLAYGROUP, [
            struct("INFO", info), lst("MLST", STRUCT, [member]),
            i("USER", self.user.id if self.user else 0)])
        return [struct("INFO", info)]

    def get_leaderboard_tree(self, request: list[Field]) -> list[Field]:
        """Stats::getLeaderboardTreeAsync: the tree comes as notifications, one per node, the
        last one flagged (server/stats.py: 'ArenaChallenges' holds one leaderboard).

        The client makes a node with CHDS 0 a leaderboard (a 28-byte leaf) and any other node a
        folder whose children are the node ids CHDS <= id < CHDE (sub_826D8078). The root must
        be a folder: the lobby reads its child list (node+48), and from a leaf that read runs
        past the object into whatever the heap holds next, which crashed the lobby now and
        then."""
        for node in self.server.arena_stats.challenge_tree(field(request, "NAME", "")):
            self.notify(STATS, GET_LEADERBOARD_TREE_NOTIFICATION, node)
        return []

    def challenge_board(self, request: list[Field], what: str) -> bool:
        name, board_id = field(request, "NAME", ""), field(request, "LBID", -1)
        known = self.server.arena_stats.is_challenge_board(name)
        log.info("blaze: %s %r (id %d)%s", what, name, board_id, "" if known else ": unknown")
        return known

    def get_leaderboard_group(self, request: list[Field]) -> list[Field]:
        """Stats::getLeaderboardGroup: a leaderboard's columns (LeaderboardGroupResponse)."""
        if not self.challenge_board(request, "leaderboard group"):
            return []
        return self.server.arena_stats.challenge_group()

    def get_leaderboard(self, request: list[Field]) -> list[Field]:
        """Stats::getLeaderboard. The challenge board's comes with a user set (USET), the
        player's friends: the FRIENDS challenge adds up its rows, and the client puts the
        player's own row (from getFilteredLeaderboard) after them unless it is among them, then
        reads the last row as the player's (the CO-OP and VERSUS challenges). So the player
        must be the last row; with no friends lists on this server, the player is the only
        one."""
        if not self.challenge_board(request, "leaderboard") or not self.user:
            return [lst("LDLS", STRUCT, [])]
        return self.server.arena_stats.challenge_rows(user_ids=[self.user.id])

    def get_filtered_leaderboard(self, request: list[Field]) -> list[Field]:
        """Stats::getFilteredLeaderboard: the rows of the players in IDLS (the player and their
        friends)."""
        if not self.challenge_board(request, "filtered leaderboard"):
            return [lst("LDLS", STRUCT, [])]
        ids = [v for v in field(request, "IDLS", []) if isinstance(v, int)]
        return self.server.arena_stats.challenge_rows(user_ids=ids)

    def get_stat_group(self, request: list[Field]) -> list[Field]:
        """Stats::StatGroupResponse: the columns of a stat group ('ArenaStats', server/stats.py)."""
        name = field(request, "NAME", "")
        if name != stats.GROUP:
            log.info("blaze: no stat group %r", name)
            return []
        return self.server.arena_stats.stat_group()

    def get_stats_by_group_async(self, request: list[Field]) -> list[Field]:
        """Stats::getStatsByGroupAsync: an empty reply, then the values of the players asked as
        a GetStatsAsyncNotification (KeyScopedStatValues), for all time or a period (PTYP,
        POFF periods back)."""
        name = field(request, "NAME", "")
        ids = [v for v in field(request, "EID", []) if isinstance(v, int)]
        period, offset = field(request, "PTYP", 0), field(request, "POFF", 0)
        log.info("blaze: stats %r for %s, period %d offset %d", name, ids, period, offset)
        if name == stats.GROUP:
            self.notify(STATS, GET_STATS_ASYNC_NOTIFICATION,
                        self.server.arena_stats.stats_notification(
                            field(request, "VID", 0), ids, period, offset))
        return []

    def submit_game_report(self, request: list[Field]) -> list[Field]:
        """GameReporting (legacy)::submitGameReport: each player's copy sends one at the end
        of a match (GRID the game, FNSH 1 if it was played to the end, RPRT each player's
        stats by player id, USERRESULT 0 for one who played to the end, 3 for one who quit).
        The match counts once the reports agree (reports.py)."""
        game_id, finished = field(request, "GRID", 0), field(request, "FNSH", 0) == 1
        players = self.server.game_manager.match_players.get(game_id, set())
        if not self.user or self.user.id not in players:
            log.info("blaze: game report for game %r from someone not in it", game_id)
            return []
        reports = {}
        for item in field(request, "RPRT", []):
            if not (isinstance(item, tuple) and len(item) == 2 and isinstance(item[0], int)
                    and isinstance(item[1], list)):
                raise BadRequest("a game report that isn't stats by player id")
            values = field(item[1], "RPRT", [])
            if not isinstance(values, list) or not all(
                    isinstance(kv, tuple) and len(kv) == 2 and isinstance(kv[0], str)
                    and isinstance(kv[1], str) for kv in values):
                raise BadRequest("a game report whose stats aren't text")
            reports[item[0]] = dict(values)
        self.server.reports.submit(self.user.id, game_id, finished, reports)
        return []

    def get_region_counts(self, request: list[Field]) -> list[Field]:
        """CensusData::RegionCounts (polled by the lobby): no per-region counts."""
        return [mp("CNOU", INT, INT, [])]

    def post_auth(self, request: list[Field]) -> list[Field]:
        """Util::PostAuthResponse: no PSS, telemetry or ticker servers."""
        return [
            struct("PSS", [s("ADRS", ""), blob("CSIG", b""), lst("OIDS", STRING, []),
                           s("PJID", ""), i("PORT", 0), i("RPRT", 0), i("TIID", 0)]),
            struct("TELE", [s("ADRS", ""), i("ANON", 0), s("DISA", ""), s("FILT", ""),
                            i("LOC", 0x656E5553), s("NOOK", ""), i("PORT", 0), i("SDLY", 0),
                            s("SESS", ""), s("SKEY", ""), i("SPCT", 0)]),
            struct("TICK", [s("ADRS", ""), i("PORT", 0), s("SKEY", "")]),
            struct("UROP", [i("TMOP", 0)]),
        ]


class TunnelLobby:
    """What NHL's tunnel (tunnel.py) expects of its lobby. NBA Jam's lobby is Blaze, which
    doesn't use the lockstep relay. The tunnel's roster note is NBA Jam's compat id (the build
    and mod set; matchmaking pairs equal ones), and desync hashes go to the game manager. The
    tunnel carries a datagram only between two players in one game, and takes no banned
    address or identity."""

    def __init__(self, server: Server) -> None:
        self.server = server
        self.game_manager = game_manager = server.game_manager
        self.storage = server.storage
        self.may_reach = game_manager.may_reach
        game_manager.compat_of = lambda vip: self.rosters.get(vip, 0)
        self.rosters: dict[int, int] = {}
        self.versions: dict[int, int] = {}
        self.rtts: dict[int, int] = {}
        self.draining = False
        self.tunnel = None

    def game_of_ip(self, ip: str):
        return None

    def tunnel_lost(self, vip: int) -> None:
        pass

    def lockstep_hash(self, vip: int, match: int, frame: int,
                      value: int) -> list[tuple[int, int, int]]:
        return self.game_manager.lockstep_hash(vip, match, frame, value)

    def identity_allowed(self, xuid: int, secret_hash: bytes) -> bool:
        return (self.server.bans.identity(xuid) is None
                and self.storage.identity_allowed(xuid, secret_hash))

    def address_allowed(self, address: str) -> bool:
        return self.server.bans.address(address) is None


TUNNEL_PORT = 3670  # the game's kTunnelPort


class TracedTunnel(Tunnel):
    """The tunnel, logging how many datagrams each pair of players sent each second
    (--trace-tunnel): shows when a peer link goes quiet, e.g. while a match loads."""

    def __init__(self, lobby: TunnelLobby) -> None:
        super().__init__(lobby)
        self.counts: dict[tuple[int, int, int], int] = {}
        self.second = int(time.monotonic())

    def datagram_received(self, data, addr):
        peer = self.by_addr.get(addr)
        if peer and len(data) >= 16 and data[4] == 4:  # K_DATA: dest address, ports
            dest, dest_port = int.from_bytes(data[8:12], "little"), int.from_bytes(data[12:14], "little")
            key = (peer.vip, dest, dest_port)
            self.counts[key] = self.counts.get(key, 0) + 1
        now = int(time.monotonic())
        if now != self.second:
            if self.counts:
                log.info("tunnel: %s", ", ".join(
                    f"{ipaddress.IPv4Address(a)}->{ipaddress.IPv4Address(b)}:{port} {n}"
                    for (a, b, port), n in sorted(self.counts.items())))
            self.counts.clear()
            self.second = now
        super().datagram_received(data, addr)


class Server:
    def __init__(self, host: str, blaze_port: int, qos_port: int, storage: Storage,
                 qos_sites: bool = True):
        self.host = host
        self.ip = int(ipaddress.IPv4Address(socket.gethostbyname(host)))
        self.blaze_port = blaze_port
        self.qos_port = qos_port
        self.qos_sites = qos_sites
        self.storage = storage
        self.limits = Limits()
        self.last_playgroup_id = 0
        self.connections: set[BlazeConnection] = set()
        # Open TCP connections (redirector and Blaze) by address, and new connections and new
        # identities by address.
        self.per_ip: dict[str, int] = {}
        self.connect_rate: dict[str, Bucket] = {}
        self.identity_rate: dict[str, Bucket] = {}
        self.refused = 0  # connections refused (banned, over a limit)
        self.bans = storage.bans()
        self.tunnel: Tunnel | None = None
        self.game_manager = GameManager()
        self.arena_stats = stats.ArenaStats(storage.db, INTEGER_SETTINGS)
        self.reports = MatchReports(self.game_manager, self.arena_stats, self.is_online,
                                    storage.gamertags)
        # Util config the game reads after preAuth (Blaze's names; times as Blaze writes them).
        self.client_config = {
            "associationListSkipInitialSet": "1",
            "connIdleTimeout": "90s",
            "defaultRequestTimeout": "60s",
            "pingPeriod": "15s",
            "voipHeadsetUpdateRate": "1000",
            "xlspConnectionIdleTimeout": "300",
        }

    def status(self, tunnel: Tunnel) -> str:
        """One line on what the server is doing, for the log every few minutes."""
        games = self.game_manager.games.values()
        players = sum(1 for c in self.connections if c.user is not None)
        in_match = sum(1 for g in games if g.state == game_manager.IN_GAME)
        t = tunnel.status()
        return (f"status: {players} players online, {len(games)} games ({in_match} in a match), "
                f"{len(self.game_manager.searches)} searching, {self.reports.recorded} matches "
                f"reported ({self.reports.disputed} disputed), {t['tunnel_peers']} on the "
                f"tunnel, {self.game_manager.desyncs} desyncs, {self.refused} connections and "
                f"{self.game_manager.refused} game commands refused")

    def players_online(self) -> int:
        return sum(1 for c in self.connections if c.user is not None)

    def is_online(self, user_id: int) -> bool:
        return any(c.user is not None and c.user.id == user_id for c in self.connections)

    def attach_tunnel(self, tunnel: Tunnel) -> None:
        """A player's tunnel address counts only if the tunnel has it registered to the
        identity of the player's own connection."""
        def owner(vip: int, connection: BlazeConnection) -> bool:
            peer = tunnel.by_vip.get(vip)
            return (peer is not None and peer.identity is not None
                    and connection.identity is not None
                    and peer.identity[0] == connection.identity[0])
        self.game_manager.vip_owner = owner
        self.tunnel = tunnel

    # --- limits and bans ------------------------------------------------------------------

    def admit(self, address: str, what: str) -> bool:
        """Whether a new TCP connection from this address may stay open; counts it if so."""
        now = time.monotonic()
        ban = self.bans.address(address)
        why = (f"banned ({ban.describe()})" if ban
               else "too many connections" if sum(self.per_ip.values())
               >= self.limits.max_connections
               else "too many connections from it" if self.per_ip.get(address, 0)
               >= self.limits.max_per_ip
               else "connecting too often" if not self.connect_rate.setdefault(
                   address, Bucket(CONNECT_RATE, CONNECT_BURST, now)).allow(now)
               else "")
        if why:
            self.refused += 1
            log.info("%s: %s refused: %s", what, address, why)
            return False
        self.per_ip[address] = self.per_ip.get(address, 0) + 1
        return True

    def release(self, address: str) -> None:
        left = self.per_ip.get(address, 0) - 1
        if left > 0:
            self.per_ip[address] = left
        else:
            self.per_ip.pop(address, None)

    def new_identity_allowed(self, address: str) -> bool:
        now = time.monotonic()
        return self.identity_rate.setdefault(address, Bucket(
            NEW_IDENTITIES_PER_HOUR / 3600, NEW_IDENTITIES_PER_HOUR, now)).allow(now)

    def ban_address_too(self, ban, address: str) -> None:
        """An identity ban made with --address also bans the address the player connects
        from (the server keeps no player's address, so it's taken when they're seen)."""
        if not address or self.bans.address(address):
            return
        days = None if ban.expires is None else max(ban.expires - time.time(), 60) / 86400
        new = self.storage.add_ban(BAN_ADDRESS, address, f"with ban #{ban.id}"
                                   + (f": {ban.reason}" if ban.reason else ""), days)
        log.warning("bans: %s banned with ban #%d (ban #%d)", address, ban.id, new)
        self.bans = self.storage.bans()

    def refresh_bans(self) -> None:
        """Reloads the bans and closes the connections they now cover, and the ones of players
        an admin renamed (not in the middle of a match: at its end)."""
        self.bans = self.storage.bans()
        users = {c.user.id: c for c in self.connections if c.user}
        names = self.storage.gamertags(users)
        for connection in list(self.connections):
            user = connection.user
            ban = (self.bans.address(connection.address)
                   or (self.bans.identity(user.xuid) if user else None))
            if ban:
                if user and ban.kind != BAN_ADDRESS and ban.with_address:
                    self.ban_address_too(ban, connection.address)
                connection.close(f"banned ({ban.describe()})")
            elif user and names.get(user.id, user.gamertag) != user.gamertag:
                game = connection.game
                if not (game and game.state == game_manager.IN_GAME):
                    connection.close(f"renamed {names[user.id]} by an admin")
        if self.tunnel:
            for peer in list(self.tunnel.by_vip.values()):
                if self.bans.address(peer.addr[0]) or (
                        peer.identity and self.bans.identity(peer.identity[0])):
                    self.tunnel.forget(peer)
        now = time.monotonic()
        for table, full in ((self.connect_rate, CONNECT_BURST),
                            (self.identity_rate, NEW_IDENTITIES_PER_HOUR)):
            for address, bucket in list(table.items()):
                if bucket.tokens + (now - bucket.time) * bucket.rate >= full:
                    del table[address]

    def new_playgroup_id(self) -> int:
        self.last_playgroup_id += 1
        return self.last_playgroup_id

    def sign_in(self, xuid: int, gamertag: str) -> User:
        user_id, name = self.storage.sign_in(xuid, gamertag)
        return User(user_id, xuid, name, session_key=secrets.token_hex(16))

    def sign_out_others(self, connection: BlazeConnection, user: User) -> None:
        """One session per player: a new sign-in closes an older one (a copy that crashed,
        or the same identity on another PC)."""
        for other in list(self.connections):
            if other is not connection and other.user and other.user.xuid == user.xuid:
                log.warning("blaze: %s signed in again from %s; closing %s", user.gamertag,
                            connection.peer, other.peer)
                other.writer.close()

    async def redirector(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        address, port = writer.get_extra_info("peername")[:2]
        peer = "%s:%d" % (address, port)
        if not self.admit(address, "redirector"):
            writer.close()
            return
        log.info("redirector: %s connected", peer)
        deadline = time.monotonic() + REDIRECTOR_TIMEOUT
        try:
            async for packet in read_packets(reader,
                                             timeout=lambda: deadline - time.monotonic()):
                log.info("redirector <- %s\n%s", describe(packet), tdf.dump(packet.fields))
                if (packet.component, packet.command) == (REDIRECTOR, 0x1):
                    body = server_instance_info(self.host, self.ip, self.blaze_port)
                    writer.write(tdf.encode_packet(packet.component, packet.command, body,
                                                   type=REPLY, id=packet.id))
                    await writer.drain()
                    log.info("redirector -> Blaze server %s:%d", self.host, self.blaze_port)
                    remote = writer.get_extra_info("peername")[0]
                    if (ipaddress.IPv4Address(self.ip).is_loopback
                            and not ipaddress.ip_address(remote).is_loopback):
                        log.warning("redirector: %s is on another PC but was told to reach "
                                    "Blaze at %s, its own loopback; start the server with "
                                    "--host <this PC's address>", remote, self.host)
        except (ConnectionError, ValueError):
            pass
        finally:
            self.release(address)
        log.info("redirector: %s closed", peer)
        writer.close()

    async def blaze(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        address, port = writer.get_extra_info("peername")[:2]
        peer = "%s:%d" % (address, port)
        if not self.admit(address, "blaze"):
            writer.close()
            return
        log.info("blaze: %s connected", peer)
        connection = BlazeConnection(self, writer, peer, address)
        self.connections.add(connection)
        self.game_manager.connected(connection)
        try:
            async for packet in read_packets(
                    reader, lambda identity: setattr(connection, "identity", identity),
                    connection.timeout):
                await connection.throttle()
                await connection.handle(packet)
        except Timeout:
            log.info("blaze: %s: %s", peer, "no sign-in in time" if connection.user is None
                     else "nothing heard for too long")
        except BadRequest as error:  # a request no copy of the game sends
            log.warning("blaze: %s%s: %s", peer, f" ({connection.user.gamertag})"
                        if connection.user else "", error)
        except (ConnectionError, ValueError) as error:
            log.info("blaze: %s: %s", peer, error)
        except Exception:  # a bug in a handler: drop this connection, never the server
            log.exception("blaze: %s: error handling a request", peer)
        finally:
            log.info("blaze: %s closed", peer)
            self.connections.discard(connection)
            self.release(address)
            self.game_manager.disconnected(connection)
            if connection.user:
                self.reports.player_offline(connection.user.id)
            writer.close()


def impaired(base: type[Tunnel]) -> type[Tunnel]:
    """The tunnel with internet-like conditions between players (--sim-latency, --sim-jitter,
    --sim-loss), for trying lockstep play on one PC: each datagram from one player to another
    is held for the latency plus a random part of the jitter, or dropped. Datagrams from one
    player keep their order, as they mostly do on the internet."""

    class ImpairedTunnel(base):  # type: ignore[valid-type, misc]
        def __init__(self, lobby: TunnelLobby, latency_ms: float, jitter_ms: float,
                     loss_percent: float) -> None:
            super().__init__(lobby)
            self.latency = latency_ms / 1000
            self.jitter = jitter_ms / 1000
            self.loss = loss_percent / 100
            self.due: dict[tuple, float] = {}  # sender -> when its last datagram goes on
            self.random = random.Random()

        def datagram_received(self, data, addr):
            if len(data) < HEADER.size or HEADER.unpack_from(data)[1] != K_DATA:
                return super().datagram_received(data, addr)
            if self.random.random() < self.loss:
                return
            loop = asyncio.get_running_loop()
            now = loop.time()
            due = max(now + self.latency + self.random.random() * self.jitter,
                      self.due.get(addr, 0.0))
            self.due[addr] = due
            loop.call_at(due, super().datagram_received, data, addr)

    return ImpairedTunnel


async def log_status(server: Server, tunnel: Tunnel, every: float) -> None:
    while True:
        await asyncio.sleep(every)
        status_log.info("%s", server.status(tunnel))


async def refresh_bans(server: Server) -> None:
    while True:
        await asyncio.sleep(BAN_REFRESH)
        try:
            server.refresh_bans()
        except Exception:  # a locked or broken database: try again next time
            log.exception("bans: refresh failed")


async def main() -> None:
    parser = argparse.ArgumentParser(description="NBA Jam OFE+ online server")
    parser.add_argument("--host", default="127.0.0.1",
                        help="address the game should reach this server at")
    parser.add_argument("--blaze-port", type=int, default=BLAZE_PORT)
    parser.add_argument("--qos-port", type=int, default=17502,
                        help="port named in the QoS ping sites (no QoS server yet)")
    parser.add_argument("--no-qos-sites", action="store_true",
                        help="send no QoS ping sites in preAuth (experiment)")
    parser.add_argument("--db", default=str(Path(__file__).parent / "data" / "nbajam.db"),
                        help="SQLite file for players and their settings")
    parser.add_argument("--log-level", default="info", choices=["debug", "info", "warning"],
                        help="info logs every request (for development); a public server "
                             "runs at warning, with the status line still logged")
    parser.add_argument("--status-every", type=float, default=300, metavar="SECONDS",
                        help="log a status line (players, games, matches) this often; 0 = never")
    parser.add_argument("--verbose", action="store_true",
                        help="also log every reply's fields (the same as --log-level debug)")
    parser.add_argument("--trace-tunnel", action="store_true",
                        help="log the datagrams between each pair of players every second")
    parser.add_argument("--sim-latency", type=float, default=0, metavar="MS",
                        help="hold each datagram between players this long (one way; "
                             "half the round trip to simulate)")
    parser.add_argument("--sim-jitter", type=float, default=0, metavar="MS",
                        help="plus up to this much more, at random")
    parser.add_argument("--sim-loss", type=float, default=0, metavar="PERCENT",
                        help="drop this share of the datagrams between players")
    parser.add_argument("--max-connections", type=int, default=Limits.max_connections,
                        help="TCP connections in all")
    parser.add_argument("--max-per-ip", type=int, default=Limits.max_per_ip,
                        help="TCP connections from one address")
    parser.add_argument("--max-players", type=int, default=Limits.max_players,
                        help="players signed in at once")
    args = parser.parse_args()
    level = logging.DEBUG if args.verbose else getattr(logging, args.log_level.upper())
    logging.basicConfig(level=level, format="%(asctime)s %(message)s",
                        datefmt="%Y-%m-%d %H:%M:%S" if level >= logging.WARNING else "%H:%M:%S")
    status_log.setLevel(logging.INFO)  # the status line shows at any log level
    server = Server(args.host, args.blaze_port, args.qos_port, Storage(args.db),
                    not args.no_qos_sites)
    server.limits = Limits(args.max_connections, args.max_per_ip, args.max_players)
    redirector = await asyncio.start_server(server.redirector, "0.0.0.0", REDIRECTOR_PORT)
    blaze = await asyncio.start_server(server.blaze, "0.0.0.0", args.blaze_port)
    # NHL's UDP tunnel: every game gets a virtual address (10.66.x.y) and its peer-to-peer
    # traffic goes through here, so nobody opens ports and two copies can share one PC.
    tunnel_class = TracedTunnel if args.trace_tunnel else Tunnel
    if args.sim_latency or args.sim_jitter or args.sim_loss:
        tunnel = impaired(tunnel_class)(TunnelLobby(server),
                                        args.sim_latency, args.sim_jitter, args.sim_loss)
        log.info("tunnel: simulating %g ms one way, up to %g ms jitter, %g%% loss",
                 args.sim_latency, args.sim_jitter, args.sim_loss)
    else:
        tunnel = tunnel_class(TunnelLobby(server))
    server.attach_tunnel(tunnel)
    await asyncio.get_running_loop().create_datagram_endpoint(
        lambda: tunnel, local_addr=("0.0.0.0", TUNNEL_PORT))
    asyncio.ensure_future(tunnel.run())
    if args.status_every > 0:
        asyncio.ensure_future(log_status(server, tunnel, args.status_every))
    asyncio.ensure_future(refresh_bans(server))
    log.info("redirector on TCP %d, Blaze on TCP %d, tunnel on UDP %d, telling the game %s",
             REDIRECTOR_PORT, args.blaze_port, TUNNEL_PORT, args.host)
    await asyncio.gather(redirector.serve_forever(), blaze.serve_forever())


if __name__ == "__main__":
    asyncio.run(main())
