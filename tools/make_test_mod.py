"""Makes a throwaway test mod that changes the mode JAM NOW plays, or Road Trip's challenges.

JAM NOW starts its match from data/common/gamemode/fgm_std_2v2.xml. This writes
mods/<id>/ with a copy of that file (or of another mode's file, --mode) with
some of its settings changed, taken from your own extracted game, so the
repository carries none of the game's files. With --roadtrip it changes every
Road Trip challenge (rc_*.xml) instead. Play it with --mod=<id>; it keeps its
own saves in Documents\\nbajam\\mods\\<id>, and deleting the folder removes it.

  python tools/make_test_mod.py onfire --onfire
      a player goes On Fire after one basket and stays on fire
  python tools/make_test_mod.py remix --mode fgm_rx_2v2
      JAM NOW plays Remix 2v2 (power-ups)
  python tools/make_test_mod.py short --set GameClock_TimeLimit=2 --set GameClock_PeriodLimit=2
      two 2-minute halves (JAM NOW's period length allows 2, 3 or 5 minutes;
      1 leaves the clock at 0:00 and the quarter never ends)
  python tools/make_test_mod.py rt --roadtrip --set GameClock_TimeLimit=1 --set GameClock_PeriodLimit=1
      every Road Trip challenge is one 1-minute period (their range is 0-10)

Settings are the <Settings> entries' type names; their default is what the game
uses. Some modes don't fit JAM NOW's screens (1-player teams, Domination's
court): see ROADMAP.md, M3.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GAMEMODE = Path("data/common/gamemode")
TARGET = "fgm_std_2v2.xml"

PRESETS = {
    # A player goes On Fire with his first basket and stays on fire for 100.
    "onfire": {"OnFire_BasketsToGoOnFire": "1", "OnFire_OnFireMaxiumBaskets": "100"},
}


def main():
    ap = argparse.ArgumentParser(description=(__doc__ or "").splitlines()[0])
    ap.add_argument("id", help="mod folder name under mods/ (test_ is added if missing)")
    ap.add_argument("--mode", default="fgm_std_2v2",
                    help="game mode file to start from (default fgm_std_2v2)")
    ap.add_argument("--roadtrip", action="store_true",
                    help="change every Road Trip challenge (rc_*.xml) instead of JAM NOW's mode")
    ap.add_argument("--set", action="append", default=[], metavar="TYPE=VALUE",
                    help="change a setting's default; repeatable")
    for name in PRESETS:
        ap.add_argument(f"--{name}", action="store_true",
                        help=", ".join(f"{k}={v}" for k, v in PRESETS[name].items()))
    ap.add_argument("--game", default=str(ROOT / "game/extracted"),
                    help="extracted game folder (default game/extracted)")
    args = ap.parse_args()

    mod_id = args.id if args.id.startswith("test_") else f"test_{args.id}"
    if args.roadtrip:
        sources = sorted((Path(args.game) / GAMEMODE).glob("rc_*.xml"))
        if not sources:
            sys.exit(f"no Road Trip challenges in {Path(args.game) / GAMEMODE}")
    else:
        sources = [Path(args.game) / GAMEMODE / f"{args.mode.removesuffix('.xml')}.xml"]
        if not sources[0].is_file():
            sys.exit(f"no such mode: {sources[0]}")

    changes = {}
    for name, values in PRESETS.items():
        if getattr(args, name):
            changes.update(values)
    for item in args.set:
        key, sep, value = item.partition("=")
        if not sep:
            sys.exit(f"--set wants TYPE=VALUE, not {item}")
        changes[key] = value

    out = ROOT / "mods" / mod_id
    (out / GAMEMODE).mkdir(parents=True, exist_ok=True)
    for source in sources:
        target = source.name if args.roadtrip else TARGET
        (out / GAMEMODE / target).write_text(apply(source, changes), encoding="utf-8")
    summary = ", ".join(f"{k}={v}" for k, v in changes.items()) or "no setting changed"
    what = f"{len(sources)} Road Trip challenges" if args.roadtrip else args.mode
    (out / "mod.toml").write_text(
        f'name = "Test: {what}, {summary}"\nversion = "test"\nauthor = "make_test_mod.py"\n',
        encoding="utf-8")
    plays = what if args.roadtrip else f"JAM NOW plays {what}"
    print(f"mods/{mod_id}: {plays} ({summary}). Play with --mod={mod_id}")


def apply(source, changes):
    """The mode file's text with the settings changed."""
    text = source.read_text(encoding="utf-8-sig")
    for key, value in changes.items():
        # <Integer type="KEY" ... default="N" ... manifestDefault="N" ... modified="..." />:
        # set both values and mark it modified, as the game's own variants do.
        # (Only the setting itself, not a privilege's <SettingOverride> of it.)
        entry = re.compile(r'<(?:Integer|Float) type="' + re.escape(key) + r'"[^>]*/>')
        found = entry.findall(text)
        if len(found) != 1:
            sys.exit(f"setting {key} found {len(found)} times in {source.name}")
        new = re.sub(r'( default=")[^"]*(")', lambda m: m.group(1) + value + m.group(2), found[0])
        new = re.sub(r'( manifestDefault=")[^"]*(")', lambda m: m.group(1) + value + m.group(2), new)
        new = re.sub(r'( modified=")[^"]*(")', lambda m: m.group(1) + "true" + m.group(2), new)
        text = text.replace(found[0], new)
    return text


if __name__ == "__main__":
    main()
