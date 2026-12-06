"""What the server keeps between runs: players and their Blaze user settings (SQLite).

A player is known by XUID, which is taken on trust from the game (there are no Xbox LIVE
tickets to check), and gets a Blaze id the first time they sign in.
"""

from __future__ import annotations

import sqlite3
from pathlib import Path

FIRST_BLAZE_ID = 1000001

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
CREATE TABLE IF NOT EXISTS user_settings (
    user_id INTEGER NOT NULL REFERENCES users(id),
    key TEXT NOT NULL,
    data TEXT NOT NULL,
    PRIMARY KEY (user_id, key)
);
"""


class Storage:
    def __init__(self, path: str | Path):
        if str(path) != ":memory:":
            Path(path).parent.mkdir(parents=True, exist_ok=True)
        self.db = sqlite3.connect(str(path))
        self.db.executescript(SCHEMA)

    def sign_in(self, xuid: int, gamertag: str) -> int:
        """The player's Blaze id, creating the player on first sign-in."""
        with self.db:
            row = self.db.execute("SELECT id FROM users WHERE xuid = ?", (xuid,)).fetchone()
            if row is None:
                top = self.db.execute("SELECT MAX(id) FROM users").fetchone()[0]
                user_id = max(top or 0, FIRST_BLAZE_ID - 1) + 1
                self.db.execute("INSERT INTO users (id, xuid, gamertag) VALUES (?, ?, ?)",
                                (user_id, xuid, gamertag))
            else:
                user_id = row[0]
            self.db.execute("UPDATE users SET gamertag = ?, last_login = strftime('%s', 'now') "
                            "WHERE id = ?", (gamertag, user_id))
        return user_id

    def user_settings(self, user_id: int) -> dict[str, str]:
        settings = dict(DEFAULT_USER_SETTINGS)
        settings.update(self.db.execute(
            "SELECT key, data FROM user_settings WHERE user_id = ?", (user_id,)).fetchall())
        return settings

    def save_user_setting(self, user_id: int, key: str, data: str) -> None:
        with self.db:
            self.db.execute("INSERT OR REPLACE INTO user_settings (user_id, key, data) "
                            "VALUES (?, ?, ?)", (user_id, key, data))
