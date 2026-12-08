"""What the server keeps between runs: players and their Blaze user settings (SQLite).

A player is known by XUID and gets a Blaze id the first time they sign in. There are no
Xbox LIVE tickets, so each install of the game makes a random identity (an XUID and a
secret, src/nbajam_net.cpp) and proves it in the tunnel registration; the first secret seen
for an XUID is kept (as its SHA-256) and no other is accepted for it. Local player k on a PC
signs in as the identity's XUID with k in bits 32-33.

Gamertags are unique among proven players, ignoring case: the first player to use one owns
it, and another asking for it gets a number added ("Name2"). Names keep letters, digits and
single spaces, start with a letter and have at most 15 characters; extra local players keep
the guest suffix the game gives them ("Name(1)").

Moderation (server/admin.py): bans of an identity (every local player of an install) or of an
address or network, for good or for some days; words no gamertag may contain (a name with one
becomes "Player" and a number); and a name an admin gave a player, which their own requests no
longer change.
"""

from __future__ import annotations

import hmac
import ipaddress
import sqlite3
import time
from dataclasses import dataclass
from pathlib import Path

FIRST_BLAZE_ID = 1000001
XUID_USER_MASK = 0x300000000  # the local player's index in a signed-in XUID
GAMERTAG_MAX = 15
DEFAULT_GAMERTAG = "Player"

# Settings every player starts with. FirstTimeFlag "0" tells OSDK the EA account is set up,
# so it skips EA's Welcome Back and Information Sharing screens (email, Xbox LIVE data
# sharing), which mean nothing on this server.
DEFAULT_USER_SETTINGS = {"FirstTimeFlag": "0"}
# What one player may keep in user settings (the game reads FirstTimeFlag and has not been
# seen saving any); more is refused, so nobody can fill the server's disk.
SETTINGS_MAX, SETTING_KEY_MAX, SETTING_DATA_MAX = 32, 64, 4096

BAN_IDENTITY, BAN_ADDRESS = "identity", "address"

SCHEMA = """
CREATE TABLE IF NOT EXISTS users (
    id INTEGER PRIMARY KEY,
    xuid INTEGER NOT NULL UNIQUE,
    gamertag TEXT NOT NULL,
    created INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    last_login INTEGER
);
CREATE TABLE IF NOT EXISTS identities (
    xuid INTEGER PRIMARY KEY,
    secret_hash BLOB NOT NULL,
    created INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
);
CREATE TABLE IF NOT EXISTS user_settings (
    user_id INTEGER NOT NULL REFERENCES users(id),
    key TEXT NOT NULL,
    data TEXT NOT NULL,
    PRIMARY KEY (user_id, key)
);
CREATE TABLE IF NOT EXISTS bans (
    id INTEGER PRIMARY KEY,
    kind TEXT NOT NULL,          -- 'identity' (value: the install's XUID) or 'address'
    value TEXT NOT NULL,         -- the XUID in hex, or an address or network (1.2.3.0/24)
    reason TEXT NOT NULL DEFAULT '',
    created INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
    expires INTEGER,             -- NULL: for good
    with_address INTEGER NOT NULL DEFAULT 0  -- identity bans: ban the player's address too
);
CREATE TABLE IF NOT EXISTS blocked_words (
    word TEXT PRIMARY KEY COLLATE NOCASE
);
"""


@dataclass
class Ban:
    id: int
    kind: str
    value: str
    reason: str
    created: int
    expires: int | None
    with_address: bool

    def describe(self) -> str:
        until = ("for good" if self.expires is None else
                 "until " + time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime(self.expires)))
        what = f"identity {self.value}" if self.kind == BAN_IDENTITY else f"address {self.value}"
        extra = " (and their address)" if self.with_address else ""
        return f"#{self.id} {what}{extra} {until}" + (f": {self.reason}" if self.reason else "")


class Bans:
    """The bans in force, for quick checks (the server reloads them every few seconds)."""

    def __init__(self, bans: list[Ban]):
        self.list = bans
        self.identities = {int(b.value, 16): b for b in bans if b.kind == BAN_IDENTITY}
        self.networks = [(ipaddress.ip_network(b.value, strict=False), b)
                         for b in bans if b.kind == BAN_ADDRESS]

    def identity(self, xuid: int) -> Ban | None:
        return self.identities.get(xuid & ~XUID_USER_MASK)

    def address(self, address: str) -> Ban | None:
        try:
            ip = ipaddress.ip_address(address)
        except ValueError:
            return None
        if isinstance(ip, ipaddress.IPv6Address) and ip.ipv4_mapped:
            ip = ip.ipv4_mapped
        return next((b for network, b in self.networks if ip in network), None)


def name_key(name: str) -> str:
    """A name as blocked words are matched against it: lower case, no spaces."""
    return name.replace(" ", "").lower()


def clean_gamertag(raw: str, limit: int = GAMERTAG_MAX) -> str:
    """Letters, digits and single spaces, starting with a letter, at most `limit` characters;
    "Player" when nothing is left."""
    text = "".join(c for c in raw if c.isascii() and (c.isalnum() or c == " "))
    text = " ".join(text.split())
    while text and not text[0].isalpha():
        text = text[1:].lstrip()
    return text[:limit].rstrip() or DEFAULT_GAMERTAG[:limit]


def requested_gamertag(raw: str, user_index: int) -> tuple[str, str]:
    """(stem, suffix): the cleaned name a player asks for, and "(k)" for local player k."""
    suffix = f"({user_index})" if user_index else ""
    if suffix and raw.endswith(suffix):
        raw = raw[:-len(suffix)]
    return clean_gamertag(raw, GAMERTAG_MAX - len(suffix)), suffix


class Storage:
    def __init__(self, path: str | Path):
        if str(path) != ":memory:":
            Path(path).parent.mkdir(parents=True, exist_ok=True)
        # The admin tool writes to the same file while the server runs: wait for its lock.
        self.db = sqlite3.connect(str(path), timeout=10)
        self.db.executescript(SCHEMA)
        # Players from before identities (XUIDs from the PC's address) have proven = 0 and
        # own no gamertag. name_locked: an admin gave the player their gamertag.
        columns = {row[1] for row in self.db.execute("PRAGMA table_info(users)")}
        with self.db:
            if "proven" not in columns:
                self.db.execute("ALTER TABLE users ADD COLUMN proven INTEGER NOT NULL DEFAULT 0")
            if "requested" not in columns:
                self.db.execute("ALTER TABLE users ADD COLUMN requested TEXT")
            if "name_locked" not in columns:
                self.db.execute("ALTER TABLE users ADD COLUMN name_locked INTEGER NOT NULL "
                                "DEFAULT 0")
            self.db.execute("CREATE UNIQUE INDEX IF NOT EXISTS users_gamertag "
                            "ON users (gamertag COLLATE NOCASE) WHERE proven = 1")

    # --- identities ---------------------------------------------------------------------

    def identity_allowed(self, xuid: int, secret_hash: bytes) -> bool:
        """Whether this secret may prove the XUID: it's the one kept, or none is kept yet."""
        row = self.db.execute("SELECT secret_hash FROM identities WHERE xuid = ?",
                              (xuid,)).fetchone()
        return row is None or hmac.compare_digest(row[0], secret_hash)

    def identity_known(self, xuid: int) -> bool:
        return self.db.execute("SELECT 1 FROM identities WHERE xuid = ?",
                               (xuid,)).fetchone() is not None

    def claim_identity(self, xuid: int, secret_hash: bytes) -> bool:
        """Keeps the secret for the XUID on its first sign-in; whether this one is it."""
        with self.db:
            self.db.execute("INSERT OR IGNORE INTO identities (xuid, secret_hash) VALUES (?, ?)",
                            (xuid, secret_hash))
        return self.identity_allowed(xuid, secret_hash)

    # --- players ------------------------------------------------------------------------

    def gamertag_free(self, name: str, user_id: int | None) -> bool:
        return self.db.execute(
            "SELECT 1 FROM users WHERE proven = 1 AND gamertag = ? COLLATE NOCASE "
            "AND id IS NOT ?", (name, user_id)).fetchone() is None

    def blocked_word(self, name: str) -> str | None:
        """The first blocked word the name contains (ignoring case and spaces), if any."""
        key = name_key(name)
        return next((word for (word,) in self.db.execute("SELECT word FROM blocked_words")
                     if name_key(word) and name_key(word) in key), None)

    def numbered(self, stem: str, suffix: str, user_id: int | None) -> str:
        """The stem with the first number that makes a free name ("Name2", "Name3", ...)."""
        taken = {name.lower() for (name,) in self.db.execute(
            "SELECT gamertag FROM users WHERE proven = 1 AND id IS NOT ? AND "
            "gamertag LIKE ? ESCAPE '\\'",
            (user_id, stem[:GAMERTAG_MAX].replace("%", "\\%").replace("_", "\\_") + "%"))}
        # One query finds the names that start with the stem; names whose stem had to be cut
        # to make room for the digits are checked one by one.
        for n in range(2, 10 ** (GAMERTAG_MAX - 1)):
            digits = str(n)
            cut = stem[:GAMERTAG_MAX - len(suffix) - len(digits)]
            name = cut + digits + suffix
            if name.lower() not in taken and (cut == stem or self.gamertag_free(name, user_id)):
                return name
        raise RuntimeError("no free gamertag")  # 10^14 names: never

    def sign_in(self, xuid: int, gamertag: str) -> tuple[int, str]:
        """The player's Blaze id and gamertag, creating the player on first sign-in. The
        gamertag is the one asked for, cleaned, unless another player owns it: then the one
        this player already has for that request, else the name with the first free number.
        A name with a blocked word becomes "Player" and a number; a name an admin gave the
        player (name_locked) stays whatever they ask for."""
        stem, suffix = requested_gamertag(gamertag, (xuid & XUID_USER_MASK) >> 32)
        if self.blocked_word(stem):
            stem = DEFAULT_GAMERTAG
        wanted = stem + suffix
        with self.db:
            row = self.db.execute("SELECT id, gamertag, requested, proven, name_locked "
                                  "FROM users WHERE xuid = ?", (xuid,)).fetchone()
            user_id = row[0] if row else None
            name = wanted
            if row and row[4]:
                name = row[1]
            elif not self.gamertag_free(name, user_id):
                if row and row[3] and row[2] == wanted and self.gamertag_free(row[1], user_id) \
                        and not self.blocked_word(row[1]):
                    name = row[1]
                else:
                    name = self.numbered(stem, suffix, user_id)
            if row is None:
                top = self.db.execute("SELECT MAX(id) FROM users").fetchone()[0]
                user_id = max(top or 0, FIRST_BLAZE_ID - 1) + 1
                self.db.execute("INSERT INTO users (id, xuid, gamertag, proven) "
                                "VALUES (?, ?, ?, 1)", (user_id, xuid, name))
            self.db.execute("UPDATE users SET gamertag = ?, requested = ?, proven = 1, "
                            "last_login = strftime('%s', 'now') WHERE id = ?",
                            (name, wanted, user_id))
        assert user_id is not None
        return user_id, name

    def gamertags(self, user_ids) -> dict[int, str]:
        ids = list(user_ids)
        if not ids:
            return {}
        return dict(self.db.execute(
            f"SELECT id, gamertag FROM users WHERE id IN ({','.join('?' * len(ids))})", ids))

    def user_settings(self, user_id: int) -> dict[str, str]:
        settings = dict(DEFAULT_USER_SETTINGS)
        settings.update(self.db.execute(
            "SELECT key, data FROM user_settings WHERE user_id = ?", (user_id,)).fetchall())
        return settings

    def save_user_setting(self, user_id: int, key: str, data: str) -> bool:
        """Saves a setting unless it is too big or the player already has SETTINGS_MAX."""
        if len(key) > SETTING_KEY_MAX or len(data) > SETTING_DATA_MAX:
            return False
        with self.db:
            have = self.db.execute("SELECT COUNT(*), SUM(key = ?) FROM user_settings "
                                   "WHERE user_id = ?", (key, user_id)).fetchone()
            if have[0] >= SETTINGS_MAX and not have[1]:
                return False
            self.db.execute("INSERT OR REPLACE INTO user_settings (user_id, key, data) "
                            "VALUES (?, ?, ?)", (user_id, key, data))
        return True

    # --- moderation (server/admin.py) -------------------------------------------------------

    def find_players(self, query: str = "") -> list[tuple[int, int, str, int | None, int]]:
        """(Blaze id, XUID, gamertag, last sign-in, name_locked) of the players whose gamertag
        contains the query, or whose Blaze id or XUID (hex) it is."""
        rows = self.db.execute(
            "SELECT id, xuid, gamertag, last_login, name_locked FROM users WHERE proven = 1 "
            "AND (gamertag LIKE ? OR CAST(id AS TEXT) = ? OR printf('%016x', xuid) = lower(?)) "
            "ORDER BY id", (f"%{query}%", query, query))
        return rows.fetchall()

    def player(self, who: str) -> tuple[int, int, str] | None:
        """(Blaze id, XUID, gamertag) of a player named by gamertag (ignoring case) or Blaze id."""
        row = self.db.execute("SELECT id, xuid, gamertag FROM users WHERE proven = 1 AND "
                              "(gamertag = ? COLLATE NOCASE OR CAST(id AS TEXT) = ?)",
                              (who, who)).fetchone()
        return tuple(row) if row else None  # type: ignore[return-value]

    def rename(self, user_id: int, new_name: str | None) -> str:
        """Gives a player a gamertag (cleaned; "Player" and a number if None or taken) and
        locks it, so the name they ask for no longer counts. Returns the name."""
        row = self.db.execute("SELECT xuid FROM users WHERE id = ?", (user_id,)).fetchone()
        if row is None:
            raise KeyError(user_id)
        stem, suffix = requested_gamertag(new_name or DEFAULT_GAMERTAG,
                                          (row[0] & XUID_USER_MASK) >> 32)
        name = stem + suffix
        if not self.gamertag_free(name, user_id):
            name = self.numbered(stem, suffix, user_id)
        with self.db:
            self.db.execute("UPDATE users SET gamertag = ?, name_locked = 1 WHERE id = ?",
                            (name, user_id))
        return name

    def unlock_name(self, user_id: int) -> None:
        """Lets the player's own requested gamertag count again (from their next sign-in)."""
        with self.db:
            self.db.execute("UPDATE users SET name_locked = 0 WHERE id = ?", (user_id,))

    def block_word(self, word: str) -> None:
        with self.db:
            self.db.execute("INSERT OR IGNORE INTO blocked_words (word) VALUES (?)",
                            (word.strip(),))

    def unblock_word(self, word: str) -> bool:
        with self.db:
            return self.db.execute("DELETE FROM blocked_words WHERE word = ?",
                                   (word.strip(),)).rowcount > 0

    def blocked_words(self) -> list[str]:
        return [w for (w,) in self.db.execute("SELECT word FROM blocked_words ORDER BY word")]

    def add_ban(self, kind: str, value: str, reason: str = "", days: float | None = None,
                with_address: bool = False) -> int:
        """Bans an identity (value: the XUID; every local player of that install) or an
        address or network. Returns the ban's id."""
        if kind == BAN_IDENTITY:
            value = f"{int(value, 16) & ~XUID_USER_MASK:016x}"
        elif kind == BAN_ADDRESS:
            value = str(ipaddress.ip_network(value, strict=False))
        else:
            raise ValueError(kind)
        expires = int(time.time() + days * 86400) if days else None
        with self.db:
            return self.db.execute(
                "INSERT INTO bans (kind, value, reason, expires, with_address) "
                "VALUES (?, ?, ?, ?, ?)",
                (kind, value, reason, expires, int(with_address))).lastrowid or 0

    def remove_ban(self, ban_id: int) -> bool:
        with self.db:
            return self.db.execute("DELETE FROM bans WHERE id = ?", (ban_id,)).rowcount > 0

    def bans(self, now: float | None = None) -> Bans:
        """The bans in force (expired ones are left out)."""
        rows = self.db.execute(
            "SELECT id, kind, value, reason, created, expires, with_address FROM bans "
            "WHERE expires IS NULL OR expires > ? ORDER BY id", (int(now or time.time()),))
        return Bans([Ban(r[0], r[1], r[2], r[3], r[4], r[5], bool(r[6])) for r in rows])
