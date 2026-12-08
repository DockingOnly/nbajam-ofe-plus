"""Tests for the online server's defences (docs/PUBLIC_HOSTING.md items 15 to 17).

    python server/test_server.py

Standard library only, like the server. The TCP tests start the server on free ports of this
PC (127.0.0.1) with an in-memory database; nothing else is touched.
"""

from __future__ import annotations

import asyncio
import hashlib
import logging
import os
import random
import struct
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))

import admin  # noqa: E402
import game_manager as gm  # noqa: E402
import nbajam_server as ns  # noqa: E402
import reports as rp  # noqa: E402
import stats  # noqa: E402
from blaze import tdf  # noqa: E402
from blaze.tdf import BLOB, LIST, STRING, STRUCT, Field, i, lst, mp, s, struct as st  # noqa: E402
from storage import BAN_ADDRESS, BAN_IDENTITY, Storage  # noqa: E402
from tunnel import HEADER, K_DATA, K_HELLO, K_WELCOME, TUNNEL_MAGIC, Tunnel  # noqa: E402

logging.disable(logging.CRITICAL)


# --- the TDF decoder -----------------------------------------------------------------------

def sample_body() -> bytes:
    return tdf.encode([
        i("GID", 3), s("NAME", "PlayerA"), st("INFO", [i("A", 1), lst("L", STRING, ["x", "y"])]),
        mp("ATTR", STRING, STRING, [("k", "v")]),
        lst("HNET", STRUCT, [(2, [Field("XDDR", BLOB, b"\x0a\x42\x00\x01")])]),
    ])


class DecoderTests(unittest.TestCase):
    def test_round_trip(self):
        fields = tdf.decode(sample_body())
        self.assertEqual(tdf.encode(fields), sample_body())

    def test_fuzz_only_value_errors(self):
        """Random changes to a valid body: the decoder returns or raises ValueError, fast."""
        body = sample_body()
        rng = random.Random(1)
        started = time.monotonic()
        for _ in range(20000):
            data = bytearray(body)
            for _ in range(rng.randint(1, 6)):
                kind = rng.random()
                at = rng.randrange(len(data))
                if kind < 0.6:
                    data[at] = rng.randrange(256)
                elif kind < 0.8:
                    del data[at:at + rng.randint(1, 8)]
                else:
                    data[at:at] = bytes(rng.randrange(256) for _ in range(rng.randint(1, 8)))
            try:
                tdf.decode(bytes(data))
            except ValueError:
                pass
        self.assertLess(time.monotonic() - started, 20)

    def test_huge_list_of_empty_structs(self):
        """Once looped for ever: a list claiming 2^40 structs at the end of the data."""
        data = tdf.encode_tag("LIST") + bytes([LIST, STRUCT]) + tdf.encode_varint(1 << 40)
        with self.assertRaises(ValueError):
            tdf.decode(data)

    def test_deep_nesting(self):
        data = (tdf.encode_tag("S") + bytes([STRUCT])) * 5000
        with self.assertRaises(ValueError):
            tdf.decode(data)

    def test_struct_without_end(self):
        data = tdf.encode_tag("S") + bytes([STRUCT]) + tdf.encode([i("A", 1)])
        with self.assertRaises(ValueError):
            tdf.decode(data)

    def test_long_integer(self):
        data = tdf.encode_tag("A") + bytes([0]) + b"\xff" * 40 + b"\x01"
        with self.assertRaises(ValueError):
            tdf.decode(data)


# --- storage: names, bans, settings ----------------------------------------------------------

class StorageTests(unittest.TestCase):
    def setUp(self):
        self.storage = Storage(":memory:")

    def test_numbered_names(self):
        self.assertEqual(self.storage.sign_in(0x10, "Jammer")[1], "Jammer")
        self.assertEqual(self.storage.sign_in(0x20, "jammer")[1], "jammer2")
        self.assertEqual(self.storage.sign_in(0x30, "JAMMER")[1], "JAMMER3")
        self.assertEqual(self.storage.sign_in(0x20, "jammer")[1], "jammer2")  # keeps it

    def test_blocked_word(self):
        self.storage.block_word("rude")
        self.assertEqual(self.storage.sign_in(0x10, "Very Rude Guy")[1], "Player")
        self.assertEqual(self.storage.sign_in(0x20, "veryrude")[1], "Player2")
        self.assertEqual(self.storage.sign_in(0x30, "Polite")[1], "Polite")

    def test_rename_locks_the_name(self):
        user_id, _ = self.storage.sign_in(0x10, "Offensive")
        self.assertEqual(self.storage.rename(user_id, None), "Player")
        self.assertEqual(self.storage.sign_in(0x10, "Offensive")[1], "Player")
        self.storage.unlock_name(user_id)
        self.assertEqual(self.storage.sign_in(0x10, "Offensive")[1], "Offensive")
        self.assertEqual(self.storage.rename(user_id, "Nice Name"), "Nice Name")

    def test_bans(self):
        self.storage.add_ban(BAN_IDENTITY, "1234")
        self.storage.add_ban(BAN_ADDRESS, "203.0.113.0/24", days=1)
        self.storage.add_ban(BAN_ADDRESS, "198.51.100.7", days=-1)  # already over
        bans = self.storage.bans()
        self.assertIsNotNone(bans.identity(0x1234))
        self.assertIsNotNone(bans.identity(0x1234 | 0x100000000))  # local player 1
        self.assertIsNone(bans.identity(0x1235))
        self.assertIsNotNone(bans.address("203.0.113.99"))
        self.assertIsNotNone(bans.address("::ffff:203.0.113.5"))
        self.assertIsNone(bans.address("198.51.100.7"))
        self.assertIsNone(bans.address("not an address"))

    def test_settings_caps(self):
        user_id, _ = self.storage.sign_in(0x10, "A")
        self.assertTrue(self.storage.save_user_setting(user_id, "k", "v"))
        self.assertFalse(self.storage.save_user_setting(user_id, "big", "x" * 5000))
        for n in range(40):
            self.storage.save_user_setting(user_id, f"k{n}", "v")
        self.assertEqual(len(self.storage.user_settings(user_id)), 32 + 1)  # + FirstTimeFlag
        self.assertTrue(self.storage.save_user_setting(user_id, "k", "changed"))


class AdminTests(unittest.TestCase):
    def test_commands(self):
        with tempfile.TemporaryDirectory() as folder:
            db = os.path.join(folder, "t.db")
            storage = Storage(db)
            user_id, _ = storage.sign_in(0xABC, "Rude Name")
            storage.db.close()
            out = self.run_admin(db, "rename", "rude name", "--block")
            self.assertIn("is now Player", out)
            self.run_admin(db, "ban", str(user_id), "--days", "2", "--address")
            self.assertIn("1 ban in force", self.run_admin(db, "bans"))
            self.run_admin(db, "ban-address", "192.0.2.0/24")
            self.assertIn("2 bans", self.run_admin(db, "bans"))
            self.assertIn("Lifted", self.run_admin(db, "unban", "1"))
            self.assertIn("Rude Name", self.run_admin(db, "blocked"))

    @staticmethod
    def run_admin(db: str, *args: str) -> str:
        import contextlib
        import io
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            admin.main(["--db", db, *args])
        return out.getvalue()


# --- game reports ----------------------------------------------------------------------------

def report(spread: int, seconds: int = 432, result: str = "0", points: int = 6) -> dict:
    return {"pointSpread": str(spread), "timePlayed": str(seconds), "USERRESULT": result,
            "points": str(points)}


class ReportTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.storage = Storage(":memory:")
        self.games = gm.GameManager()
        self.arena = stats.ArenaStats(self.storage.db, ns.INTEGER_SETTINGS)
        self.online = {1, 2}
        self.reports = rp.MatchReports(self.games, self.arena, lambda pid: pid in self.online,
                                       wait=0.05)
        self.games.match_players[7] = {1, 2}

    def rows(self):
        return self.storage.db.execute(
            "SELECT user_id, won, finished FROM arena_results ORDER BY user_id").fetchall()

    async def test_agreeing_reports_count_once(self):
        both = {1: report(-4), 2: report(4)}
        self.reports.submit(2, 7, True, both)
        self.assertEqual(self.rows(), [])  # waits for player 1
        self.reports.submit(1, 7, True, both)
        self.assertEqual(self.rows(), [(1, 0, 1), (2, 1, 1)])
        self.reports.submit(1, 7, True, both)  # again: ignored
        self.assertEqual(len(self.rows()), 2)

    async def test_disagreeing_reports_dont_count(self):
        self.reports.submit(1, 7, True, {1: report(4), 2: report(-4)})
        self.reports.submit(2, 7, True, {1: report(-4), 2: report(4)})
        self.assertEqual(self.rows(), [])
        self.assertEqual(self.reports.disputed, 1)

    async def test_changed_challenge_stats_dont_count(self):
        self.reports.submit(1, 7, True, {1: report(4, points=60), 2: report(-4)})
        self.reports.submit(2, 7, True, {1: report(4, points=6), 2: report(-4)})
        self.assertEqual(self.rows(), [])

    async def test_one_report_when_the_other_went_offline(self):
        self.online = {1}  # player 2 quit the game
        self.reports.submit(1, 7, True, {1: report(0), 2: report(0, result="3")})
        self.assertEqual(self.rows(), [(1, 1, 1), (2, 0, 0)])

    async def test_going_offline_decides(self):
        self.reports.submit(1, 7, True, {1: report(4), 2: report(-4)})
        self.assertEqual(self.rows(), [])
        self.online = {1}
        self.reports.player_offline(2)
        self.assertEqual(len(self.rows()), 2)

    async def test_host_leaving_after_a_forged_report(self):
        """The host's game ends when it leaves; the other player is still online and its
        report still counts."""
        games = gm.GameManager()
        reports = rp.MatchReports(games, self.arena, lambda pid: True, wait=5)
        host, joiner = FakeConnection(1, 0x1), FakeConnection(2, 0x2)
        games.create_game(host, [i("PMAX", 2)])
        game = games.games[1]
        games.add_player(game, joiner, {})
        games.set_state(game, gm.IN_GAME)
        reports.submit(1, 1, True, {1: report(9), 2: report(-9)})
        games.remove(game, game.host, gm.PLAYER_LEFT)  # the host leaves: game over
        self.assertEqual(self.rows(), [])
        reports.submit(2, 1, True, {1: report(-4), 2: report(4)})
        self.assertEqual(self.rows(), [])
        self.assertEqual(reports.disputed, 1)

    async def test_one_report_after_the_wait(self):
        self.reports.submit(1, 7, True, {1: report(4), 2: report(-4)})
        await asyncio.sleep(0.1)
        self.assertEqual(len(self.rows()), 2)

    async def test_stranger_left_out(self):
        self.reports.submit(1, 7, True, {1: report(4), 2: report(-4), 99: report(9)})
        self.reports.submit(2, 7, True, {1: report(4), 2: report(-4)})
        self.assertEqual([r[0] for r in self.rows()], [1, 2])


# --- the server over TCP ---------------------------------------------------------------------

class Client:
    """A copy of the game, as far as the server sees it: an identity frame, then requests."""

    def __init__(self, reader, writer):
        self.reader, self.writer = reader, writer
        self.next_id = 0
        self.notifications: list[tdf.Packet] = []

    @classmethod
    async def open(cls, port: int, xuid: int | None = None, secret: bytes = b"s" * 32):
        reader, writer = await asyncio.open_connection("127.0.0.1", port)
        client = cls(reader, writer)
        if xuid is not None:
            writer.write(ns.IDENTITY_FRAME.pack(b"NJID", 1, xuid, secret))
        return client

    async def packet(self, timeout: float = 2) -> tdf.Packet:
        header = await asyncio.wait_for(self.reader.readexactly(12), timeout)
        length = int.from_bytes(header[:2], "big")
        body = await self.reader.readexactly(length)
        packet, _ = tdf.decode_packet(header + body)
        assert packet is not None
        return packet

    async def request(self, component: int, command: int, fields: list[Field]) -> tdf.Packet:
        self.next_id += 1
        self.writer.write(tdf.encode_packet(component, command, tdf.encode(fields),
                                            id=self.next_id))
        while True:
            packet = await self.packet()
            if packet.type == ns.NOTIFY:
                self.notifications.append(packet)
            elif packet.id == self.next_id:
                return packet

    async def sign_in(self, xuid: int, gamertag: str) -> tdf.Packet:
        return await self.request(ns.AUTHENTICATION, 0xAA, [s("GTAG", gamertag), i("XUID", xuid)])

    async def closed(self, timeout: float = 3) -> bool:
        try:
            while True:
                data = await asyncio.wait_for(self.reader.read(65536), timeout)
                if not data:
                    return True
        except ConnectionError:
            return True  # reset
        except asyncio.TimeoutError:
            return False

    def close(self):
        self.writer.close()


class ServerTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.server = ns.Server("127.0.0.1", 0, 0, Storage(":memory:"))
        self.listener = await asyncio.start_server(self.server.blaze, "127.0.0.1", 0)
        self.port = self.listener.sockets[0].getsockname()[1]
        self.clients: list[Client] = []

    async def asyncTearDown(self):
        for client in self.clients:
            client.close()
        self.listener.close()
        await self.listener.wait_closed()

    async def client(self, xuid: int | None = None, **kw) -> Client:
        client = await Client.open(self.port, xuid, **kw)
        self.clients.append(client)
        return client

    async def signed_in(self, xuid: int, name: str) -> Client:
        client = await self.client(xuid)
        reply = await client.sign_in(xuid, name)
        self.assertEqual(reply.error, 0)
        return client

    async def test_sign_in_needs_the_identity(self):
        await self.signed_in(0x1000, "A")
        impostor = await self.client(0x1000, secret=b"x" * 32)
        self.assertEqual((await impostor.sign_in(0x1000, "A")).error, ns.ERRORS[
            "AUTH_ERR_INVALID_TOKEN"] >> 16)

    async def test_game_commands_need_membership(self):
        host = await self.signed_in(0x1000, "Host")
        other = await self.signed_in(0x2000, "Other")
        await host.request(ns.GAME_MANAGER, 0x1, [i("PMAX", 2)])
        game = self.server.game_manager.games[1]
        await other.request(ns.GAME_MANAGER, 0x3, [i("GID", 1), i("GSTA", gm.IN_GAME)])
        await other.request(ns.GAME_MANAGER, 0x2, [i("GID", 1)])
        await other.request(ns.GAME_MANAGER, 0xB, [i("GID", 1), i("PID", 1000001)])
        self.assertIn(1, self.server.game_manager.games)
        self.assertEqual(game.state, gm.INITIALIZING)
        self.assertEqual(self.server.game_manager.refused, 3)
        joined = await other.request(ns.GAME_MANAGER, 0x9, [i("GID", 1)])
        self.assertNotEqual(joined.error, 0)
        await host.request(ns.GAME_MANAGER, 0x3, [i("GID", 1), i("GSTA", gm.PRE_GAME)])
        self.assertEqual(game.state, gm.PRE_GAME)

    async def test_bad_values_fail_their_own_connection(self):
        host = await self.signed_in(0x1000, "Host")
        bystander = await self.signed_in(0x2000, "Bystander")
        await host.request(ns.GAME_MANAGER, 0x1, [i("PMAX", 2)])
        host.writer.write(tdf.encode_packet(ns.GAME_MANAGER, 0x3, tdf.encode(
            [i("GID", 1), s("GSTA", "nonsense")]), id=50))
        self.assertTrue(await host.closed())
        self.assertNotIn(1, self.server.game_manager.games)
        self.assertEqual((await bystander.request(ns.UTIL, 0x2, [])).error, 0)

    async def test_garbage_fails_only_its_connection(self):
        good = await self.signed_in(0x1000, "Good")
        bad = await self.client(0x2000)
        body = tdf.encode_tag("LIST") + bytes([LIST, STRUCT]) + tdf.encode_varint(1 << 40)
        bad.writer.write(tdf.encode_packet(ns.UTIL, 0x2, body))
        self.assertTrue(await bad.closed())
        self.assertEqual((await good.request(ns.UTIL, 0x2, [])).error, 0)

    async def test_requests_before_sign_in(self):
        client = await self.client(0x1000)
        reply = await client.request(ns.GAME_MANAGER, 0x1, [i("PMAX", 2)])
        self.assertEqual(reply.fields, [])
        self.assertEqual(self.server.game_manager.games, {})

    async def test_login_timeout(self):
        old = ns.LOGIN_TIMEOUT
        ns.LOGIN_TIMEOUT = 0.2
        try:
            client = await self.client(0x1000)
            self.assertTrue(await client.closed(2))
        finally:
            ns.LOGIN_TIMEOUT = old

    async def test_connections_per_address(self):
        self.server.limits.max_per_ip = 2
        await self.client()
        await self.client()
        third = await self.client()
        self.assertTrue(await third.closed(2))
        self.assertEqual(self.server.refused, 1)

    async def test_flood_is_slowed_then_closed(self):
        old = ns.REQUEST_RATE, ns.THROTTLED_MAX
        ns.THROTTLED_MAX = 20
        try:
            client = await self.signed_in(0x1000, "Flood")
            packet = tdf.encode_packet(ns.UTIL, 0x2, b"")
            client.writer.write(packet * 400)
            self.assertTrue(await client.closed(5))
        finally:
            ns.REQUEST_RATE, ns.THROTTLED_MAX = old

    async def test_new_identities_per_address(self):
        old = ns.NEW_IDENTITIES_PER_HOUR
        ns.NEW_IDENTITIES_PER_HOUR = 2
        try:
            await self.signed_in(0x1000, "One")
            await self.signed_in(0x2000, "Two")
            third = await self.client(0x3000)
            self.assertNotEqual((await third.sign_in(0x3000, "Three")).error, 0)
            await self.signed_in(0x1000, "One")  # a known identity still signs in
        finally:
            ns.NEW_IDENTITIES_PER_HOUR = old

    async def test_player_cap(self):
        self.server.limits.max_players = 1
        await self.signed_in(0x1000, "One")
        second = await self.client(0x2000)
        self.assertNotEqual((await second.sign_in(0x2000, "Two")).error, 0)

    async def test_bans(self):
        storage = self.server.storage
        online = await self.signed_in(0x1000, "Cheater")
        storage.add_ban(BAN_IDENTITY, "1000", "test", with_address=True)
        self.server.refresh_bans()
        self.assertTrue(await online.closed())
        # with_address: the address they were on is now banned too
        self.assertIsNotNone(self.server.bans.address("127.0.0.1"))
        refused = await self.client(0x2000)
        self.assertTrue(await refused.closed(2))
        for ban in self.server.bans.list:
            if ban.kind == BAN_ADDRESS:
                storage.remove_ban(ban.id)
        self.server.refresh_bans()
        again = await self.client(0x1000)  # the address is free again, the identity isn't
        self.assertNotEqual((await again.sign_in(0x1000, "Cheater")).error, 0)
        # ... and trying again bans the address they came back on
        self.assertIsNotNone(self.server.bans.address("127.0.0.1"))

    async def test_rename_closes_a_player_in_the_lobby(self):
        client = await self.signed_in(0x1000, "Offensive")
        user_id = next(c.user.id for c in self.server.connections if c.user)
        self.server.storage.rename(user_id, "Better")
        self.server.refresh_bans()
        self.assertTrue(await client.closed())


# --- the tunnel --------------------------------------------------------------------------------

class FakeTransport:
    def __init__(self):
        self.sent: list[tuple[bytes, tuple]] = []

    def sendto(self, data, addr):
        self.sent.append((bytes(data), addr))


class FakeUser:
    def __init__(self, user_id: int, xuid: int):
        self.id, self.xuid, self.gamertag = user_id, xuid, f"P{user_id}"


class FakeConnection:
    """What the game manager uses of a Blaze connection."""

    def __init__(self, user_id: int, xuid: int):
        self.user = FakeUser(user_id, xuid)
        self.identity = (xuid, hashlib.sha256(b"s" * 32).digest())
        self.game = None
        self.error_code = 0

    def notify(self, *args):
        pass

    def push(self, *args):
        pass

    def error(self, component, name):
        self.error_code = ns.ERRORS[name] >> 16
        return []


class TunnelTests(unittest.TestCase):
    def setUp(self):
        self.server = ns.Server("127.0.0.1", 0, 0, Storage(":memory:"))
        self.tunnel = Tunnel(ns.TunnelLobby(self.server))
        self.server.attach_tunnel(self.tunnel)
        self.transport = FakeTransport()
        self.tunnel.connection_made(self.transport)

    def hello(self, port: int, xuid: int) -> int:
        body = struct.pack("<IIIII", 1, 0, 0, 3, 0) + struct.pack("<Q32s", xuid, b"s" * 32)
        self.tunnel.datagram_received(HEADER.pack(TUNNEL_MAGIC, K_HELLO) + body,
                                      ("127.0.0.1", port))
        data, _ = self.transport.sent[-1]
        self.assertEqual(HEADER.unpack_from(data)[1], K_WELCOME)
        return struct.unpack_from("<II", data, HEADER.size)[1]

    def create_game(self, connection: FakeConnection, vip: int) -> None:
        network = (2, [Field("XDDR", BLOB, vip.to_bytes(4, "big") + bytes(32))])
        self.server.game_manager.create_game(connection, [
            Field("HNET", LIST, [network], STRUCT), i("PMAX", 2)])

    def send(self, port: int, dest_vip: int) -> bool:
        before = len(self.transport.sent)
        self.tunnel.datagram_received(HEADER.pack(TUNNEL_MAGIC, K_DATA) + struct.pack(
            "<IHH", dest_vip, 1000, 1000) + b"payload", ("127.0.0.1", port))
        return len(self.transport.sent) > before

    def test_only_players_in_one_game_reach_each_other(self):
        a, b, c = (self.hello(5000 + n, xuid) for n, xuid in enumerate((0x1, 0x2, 0x3)))
        ca, cb, cc = FakeConnection(1, 0x1), FakeConnection(2, 0x2), FakeConnection(3, 0x3)
        self.create_game(ca, a)
        self.create_game(cc, c)
        self.assertFalse(self.send(5000, b))  # b is in no game
        game = self.server.game_manager.games[1]
        self.server.game_manager.add_player(game, cb, {"PNET": Field(
            "PNET", tdf.UNION, Field("VALU", STRUCT, [Field("XDDR", BLOB, b.to_bytes(4, "big"))]),
            2)})
        self.assertTrue(self.send(5000, b))
        self.assertTrue(self.send(5001, a))
        self.assertFalse(self.send(5000, c))  # c is in another game
        self.server.game_manager.remove(game, game.players[1], gm.PLAYER_LEFT)
        self.assertFalse(self.send(5000, b))

    def test_someone_elses_address_doesnt_count(self):
        a = self.hello(5000, 0x1)
        self.hello(5001, 0x2)
        thief = FakeConnection(2, 0x2)
        self.create_game(thief, a)  # advertises player 1's address
        self.assertEqual(self.server.game_manager.games[1].host.vip, 0)

    def test_banned_address_gets_no_tunnel_address(self):
        self.server.storage.add_ban(BAN_ADDRESS, "127.0.0.1")
        self.server.refresh_bans()
        body = struct.pack("<IIIII", 1, 0, 0, 3, 0) + struct.pack("<Q32s", 0x1, b"s" * 32)
        self.tunnel.datagram_received(HEADER.pack(TUNNEL_MAGIC, K_HELLO) + body,
                                      ("127.0.0.1", 5000))
        self.assertEqual(self.transport.sent, [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
