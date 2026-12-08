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
"""

from __future__ import annotations

import hmac
import sqlite3
from pathlib import Path

FIRST_BLAZE_ID = 1000001
XUID_USER_MASK = 0x300000000  # the local player's index in a signed-in XUID
GAMERTAG_MAX = 15
DEFAULT_GAMERTAG = "Player"

# Settings every player starts with. FirstTimeFlag "0" tells OSDK the EA account is set up,
# so it skips EA's Welcome Back and Information Sharing screens (email, Xbox LIVE data
# sharing), which mean nothing on this server.
DEFAULT_USER_SETTINGS = {"FirstTimeFlag": "0"}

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
"""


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
        self.db = sqlite3.connect(str(path))
        self.db.executescript(SCHEMA)
        # Players from before identities (XUIDs from the PC's address) have proven = 0 and
        # own no gamertag.
        columns = {row[1] for row in self.db.execute("PRAGMA table_info(users)")}
        with self.db:
            if "proven" not in columns:
                self.db.execute("ALTER TABLE users ADD COLUMN proven INTEGER NOT NULL DEFAULT 0")
            if "requested" not in columns:
                self.db.execute("ALTER TABLE users ADD COLUMN requested TEXT")
            self.db.execute("CREATE UNIQUE INDEX IF NOT EXISTS users_gamertag "
                            "ON users (gamertag COLLATE NOCASE) WHERE proven = 1")

    # --- identities ---------------------------------------------------------------------

    def identity_allowed(self, xuid: int, secret_hash: bytes) -> bool:
        """Whether this secret may prove the XUID: it's the one kept, or none is kept yet."""
        row = self.db.execute("SELECT secret_hash FROM identities WHERE xuid = ?",
                              (xuid,)).fetchone()
        return row is None or hmac.compare_digest(row[0], secret_hash)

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

    def sign_in(self, xuid: int, gamertag: str) -> tuple[int, str]:
        """The player's Blaze id and gamertag, creating the player on first sign-in. The
        gamertag is the one asked for, cleaned, unless another player owns it: then the one
        this player already has for that request, else the name with the first free number."""
        stem, suffix = requested_gamertag(gamertag, (xuid & XUID_USER_MASK) >> 32)
        wanted = stem + suffix
        with self.db:
            row = self.db.execute("SELECT id, gamertag, requested, proven FROM users "
                                  "WHERE xuid = ?", (xuid,)).fetchone()
            user_id = row[0] if row else None
            name = wanted
            if not self.gamertag_free(name, user_id):
                if row and row[3] and row[2] == wanted and self.gamertag_free(row[1], user_id):
                    name = row[1]
                else:
                    for n in range(2, 1000000):
                        digits = str(n)
                        name = stem[:GAMERTAG_MAX - len(suffix) - len(digits)] + digits + suffix
                        if self.gamertag_free(name, user_id):
                            break
            if row is None:
                top = self.db.execute("SELECT MAX(id) FROM users").fetchone()[0]
                user_id = max(top or 0, FIRST_BLAZE_ID - 1) + 1
                self.db.execute("INSERT INTO users (id, xuid, gamertag, proven) "
                                "VALUES (?, ?, ?, 1)", (user_id, xuid, name))
            self.db.execute("UPDATE users SET gamertag = ?, requested = ?, proven = 1, "
                            "last_login = strftime('%s', 'now') WHERE id = ?",
                            (name, wanted, user_id))
        return user_id, name

    def user_settings(self, user_id: int) -> dict[str, str]:
        settings = dict(DEFAULT_USER_SETTINGS)
        settings.update(self.db.execute(
            "SELECT key, data FROM user_settings WHERE user_id = ?", (user_id,)).fetchall())
        return settings

    def save_user_setting(self, user_id: int, key: str, data: str) -> None:
        with self.db:
            self.db.execute("INSERT OR REPLACE INTO user_settings (user_id, key, data) "
                            "VALUES (?, ?, ?)", (user_id, key, data))
