"""Moderation for the online server (docs/PUBLIC_HOSTING.md item 17): find players, rename an
offensive gamertag, ban a player or an address, block words in gamertags.

    python server/admin.py [--db FILE] players [TEXT]
    python server/admin.py rename PLAYER [NEW NAME] [--block]
    python server/admin.py unlock PLAYER
    python server/admin.py ban PLAYER [--days N] [--reason TEXT] [--address]
    python server/admin.py ban-address ADDRESS [--days N] [--reason TEXT]
    python server/admin.py unban BAN_ID
    python server/admin.py bans
    python server/admin.py block WORD | unblock WORD | blocked

PLAYER is a gamertag (case doesn't matter) or a Blaze id, as `players` lists them. It works on
the server's database while the server runs (on the VPS, as the service's user:
`sudo -u nbajam python3 /opt/nbajam/server/admin.py --db /var/lib/nbajam/nbajam.db ...`).

- A ban covers the player's identity: every local player of their install. The running server
  picks it up within 10 seconds and closes their connections; they can't sign in again. A new
  install makes a new identity, which is what --address is for: it also bans the address the
  player connects from, the next time the server sees them (the server keeps nobody's address,
  so it takes it then). An address ban covers everyone behind it, a whole home or, on some
  mobile and carrier networks, many strangers; a network (1.2.3.0/24) covers more.
- A rename gives the player a gamertag ("Player" and a number if none is given) and locks it:
  the name they ask for no longer counts until `unlock`. A player online is closed at their
  next lobby visit (never in the middle of a match), and comes back with the new name.
  --block also blocks the old name as a word.
- A blocked word can't be part of any gamertag (ignoring case and spaces): a player asking for
  such a name gets "Player" and a number from their next sign-in.
"""

from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

from storage import BAN_ADDRESS, BAN_IDENTITY, Storage, name_key


def when(stamp: int | None) -> str:
    return time.strftime("%Y-%m-%d %H:%M", time.gmtime(stamp)) if stamp else "never"


def find(storage: Storage, who: str) -> tuple[int, int, str]:
    player = storage.player(who)
    if player is None:
        sys.exit(f"No player {who!r} (try: players {who})")
    return player


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description="NBA Jam OFE+ server moderation")
    parser.add_argument("--db", default=str(Path(__file__).parent / "data" / "nbajam.db"),
                        help="the server's SQLite file")
    commands = parser.add_subparsers(dest="command", required=True)
    c = commands.add_parser("players", help="list players whose gamertag contains TEXT")
    c.add_argument("text", nargs="?", default="")
    c = commands.add_parser("rename", help="give a player a gamertag and lock it")
    c.add_argument("player")
    c.add_argument("name", nargs="*", help="the new gamertag (default: Player and a number)")
    c.add_argument("--block", action="store_true", help="also block the old name as a word")
    c = commands.add_parser("unlock", help="let a player's own gamertag count again")
    c.add_argument("player")
    for name, what in (("ban", "a player"), ("ban-address", "an address or a network")):
        c = commands.add_parser(name, help=f"ban {what}")
        c.add_argument("target")
        c.add_argument("--days", type=float, help="for this many days (default: for good)")
        c.add_argument("--reason", default="", help="a note, shown in the server's log")
        if name == "ban":
            c.add_argument("--address", action="store_true",
                           help="also ban the address the player connects from")
    c = commands.add_parser("unban", help="lift a ban (its number, from `bans`)")
    c.add_argument("ban_id", type=int)
    commands.add_parser("bans", help="list the bans in force")
    for name in ("block", "unblock"):
        c = commands.add_parser(name, help=f"{name} a word in gamertags")
        c.add_argument("word")
    commands.add_parser("blocked", help="list the blocked words")
    args = parser.parse_args(argv)

    if not Path(args.db).exists():
        sys.exit(f"No database at {args.db}")
    storage = Storage(args.db)
    try:
        run(storage, args)
    finally:
        storage.db.close()


def run(storage: Storage, args: argparse.Namespace) -> None:
    if args.command == "players":
        rows = storage.find_players(args.text)
        for user_id, xuid, gamertag, last, locked in rows:
            print(f"{user_id:>8}  {gamertag:<16} identity {xuid:016x}  last {when(last)}"
                  + ("  (name set by an admin)" if locked else ""))
        print(f"{len(rows)} player{'s' if len(rows) != 1 else ''}")
    elif args.command == "rename":
        user_id, _, old = find(storage, args.player)
        new = storage.rename(user_id, " ".join(args.name) or None)
        if args.block:
            storage.block_word(old)
        print(f"{old} is now {new}" + (f"; {old!r} is blocked" if args.block else ""))
    elif args.command == "unlock":
        user_id, _, name = find(storage, args.player)
        storage.unlock_name(user_id)
        print(f"{name}: their own gamertag counts again from their next sign-in")
    elif args.command == "ban":
        user_id, xuid, name = find(storage, args.target)
        ban = storage.add_ban(BAN_IDENTITY, f"{xuid:x}", args.reason, args.days, args.address)
        print(f"Ban #{ban}: {name} (identity {xuid:016x})"
              + (" and the address they connect from" if args.address else ""))
    elif args.command == "ban-address":
        try:
            ban = storage.add_ban(BAN_ADDRESS, args.target, args.reason, args.days)
        except ValueError:
            sys.exit(f"Not an address or a network: {args.target}")
        print(f"Ban #{ban}: address {args.target}")
    elif args.command == "unban":
        print("Lifted" if storage.remove_ban(args.ban_id) else f"No ban #{args.ban_id}")
    elif args.command == "bans":
        bans = storage.bans().list
        names = {f"{xuid:016x}": tag for _, xuid, tag, _, _ in storage.find_players()}
        for ban in bans:
            print(ban.describe() + (f" [{names[ban.value]}]" if ban.value in names else ""))
        print(f"{len(bans)} ban{'s' if len(bans) != 1 else ''} in force")
    elif args.command == "block":
        storage.block_word(args.word)
        using = [tag for _, _, tag, _, _ in storage.find_players()
                 if name_key(args.word) in name_key(tag)]
        print(f"Blocked {args.word!r}" + (f"; already in use (rename them): {', '.join(using)}"
                                          if using else ""))
    elif args.command == "unblock":
        print("Unblocked" if storage.unblock_word(args.word) else f"{args.word!r} wasn't blocked")
    elif args.command == "blocked":
        for word in storage.blocked_words():
            print(word)


if __name__ == "__main__":
    main()
