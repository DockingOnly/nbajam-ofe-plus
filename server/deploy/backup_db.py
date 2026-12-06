"""Copies the server's SQLite database to a dated file and keeps the last few copies.

SQLite's own backup is safe while the server runs (it copies a consistent snapshot). Run it
nightly (deploy/nbajam-backup.timer does), then send the folder off the machine.

    python3 backup_db.py /var/lib/nbajam/nbajam.db /var/backups/nbajam [--keep 14]
"""

from __future__ import annotations

import argparse
import sqlite3
import sys
import time
from pathlib import Path


def backup(database: Path, folder: Path, keep: int) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    target = folder / f"nbajam-{time.strftime('%Y%m%d-%H%M%S', time.gmtime())}.db"
    source = sqlite3.connect(f"file:{database}?mode=ro", uri=True)
    try:
        copy = sqlite3.connect(target)
        try:
            source.backup(copy)
            # A copy that doesn't pass SQLite's check is no backup.
            if copy.execute("PRAGMA integrity_check").fetchone()[0] != "ok":
                raise RuntimeError(f"{target} failed its integrity check")
        finally:
            copy.close()
    finally:
        source.close()
    for old in sorted(folder.glob("nbajam-*.db"))[:-keep]:
        old.unlink()
    return target


def main() -> int:
    parser = argparse.ArgumentParser(description="Back up the server's SQLite database.")
    parser.add_argument("database", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--keep", type=int, default=14, help="copies to keep (default 14)")
    args = parser.parse_args()
    if not args.database.is_file():
        print(f"no database at {args.database}", file=sys.stderr)
        return 1
    print(backup(args.database, args.folder, max(args.keep, 1)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
