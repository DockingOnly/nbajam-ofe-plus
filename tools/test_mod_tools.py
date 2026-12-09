#!/usr/bin/env python3
"""Tests the mod tools on your own game's files, before a release of them.

    python tools/test_mod_tools.py               the usual set (under a minute)
    python tools/test_mod_tools.py --full        also imports the PS3 mods in game/mod-downloads
    python tools/test_mod_tools.py -k tdb        only the tests whose name has this
    python tools/test_mod_tools.py --tools DIR   test the tools in DIR, not the ones beside this

Every player's launcher downloads the newest release of the tools and runs it, so a broken
release breaks Add a mod for everyone: tools/sync_mod_tools.ps1 runs this on the copies it makes,
and stops if a test fails.

It lays out a player's folder in a temporary one (the tools in `tools`, the game in `game`, a
`mods` folder) and runs each tool there as the launcher does (python -I -X utf8 tools/X.py), so a
tool that imports one the release leaves out fails here too. It checks:
- every archive, bounce.db, eng_us.db and attribdb_big.ast read and write back byte for byte, and
  RefPack compresses and decompresses back;
- edits land where they should (tdb.py set, add a string; attribdb.py set) and `diff` lists exactly
  them;
- textures export to PNG and turn into a DDS;
- a mod goes through mod_check.py (and a misspelled texture is caught), mod_pack.py and Add a mod
  (mod_import.py), and a zip that's unsafe or needs a missing base is refused with nothing
  written;
- mod_player.py and mod_find.py, on the game and through that mod;
- mod_commentary.py gives a namesake and a renamed team new take tables, a second run changes
  nothing, and a graffitiruntime.xml the mod maker edited is left alone.

Nothing in the game or the mods folder is written. It needs the extracted game (--game).
"""
import argparse
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile
import time
import traceback
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

# The tools a release holds (tools/sync_mod_tools.ps1's list): each must be there.
TOOLS = ("mod_import.py", "ps3_pkg.py", "bgfa.py", "refpack.py", "xenos_tex.py", "tdb.py",
         "attribdb.py", "mod_check.py", "mod_pack.py", "mod_player.py", "mod_find.py",
         "mod_commentary.py", "commentary_clips.tsv")
BOUNCE = "game/data/xenon/database/bounce.db"
STRINGS = "game/data/xenon/loc/eng_us.db"
ATTRIB = "game/data/xenon/bigs/attribdb_big.ast"
MAINMENU = "game/data/xenon/fe/bounce/screens/menus/mainmenu.ast"
BANNER = "50b60717"   # a texture in mainmenu.ast (the main menu's tip banner), by its CRC name

TESTS = []


def test(full=False):
    def add(fn):
        TESTS.append((fn.__name__[len("test_"):], fn, full))
        return fn
    return add


class Failed(Exception):
    pass


def expect(cond, what):
    if not cond:
        raise Failed(what)


class Folder:
    """A player's folder in a temporary one: tools/, game/ (a link to the game), mods/."""

    def __init__(self, tools, names, game):
        self.root = tempfile.mkdtemp(prefix="nbajam-tooltest-")
        self.game_target = os.path.abspath(game)
        os.makedirs(os.path.join(self.root, "tools"))
        os.makedirs(os.path.join(self.root, "mods"))
        for t in names:
            shutil.copy2(os.path.join(tools, t), os.path.join(self.root, "tools", t))
        self.game = os.path.join(self.root, "game")
        if os.name == "nt":   # a junction needs no admin rights, unlike a symbolic link
            subprocess.run(["cmd", "/c", "mklink", "/J", self.game, self.game_target],
                           check=True, stdout=subprocess.DEVNULL)
        else:
            os.symlink(self.game_target, self.game)

    def remove(self):
        # The link first, on its own: removing it never touches the game it points to.
        if os.path.lexists(self.game):
            if os.name == "nt":
                os.rmdir(self.game)
            else:
                os.unlink(self.game)
        if os.path.lexists(self.game):
            raise SystemExit("couldn't remove the link %s; delete it alone (not what it points to)" % self.game)
        shutil.rmtree(self.root, ignore_errors=True)

    def path(self, *parts):
        return os.path.join(self.root, *parts)

    def run(self, tool, *args, code=0):
        """Runs tools/TOOL as the launcher does. Returns stdout + stderr; fails unless the exit
        code is `code` (None: any but 0)."""
        p = subprocess.run([sys.executable, "-I", "-X", "utf8", os.path.join("tools", tool)] + list(args),
                           cwd=self.root, capture_output=True, text=True, encoding="utf-8", errors="replace")
        out = p.stdout + p.stderr
        bad = p.returncode == 0 if code is None else p.returncode != code
        if bad:
            raise Failed("%s %s: exit %d, expected %s\n%s" % (
                tool, " ".join(args), p.returncode, "non-zero" if code is None else code,
                "\n".join(out.strip().splitlines()[-12:])))
        return out

    def copy(self, rel, to):
        dst = self.path(*to.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(self.path(*rel.split("/")), dst)
        return to

    def write(self, rel, text):
        dst = self.path(*rel.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    def files(self, rel):
        top = self.path(*rel.split("/"))
        return sorted(os.path.relpath(os.path.join(d, n), top).replace("\\", "/")
                      for d, _dirs, names in os.walk(top) for n in names)

    def import_tool(self, name):
        if self.path("tools") not in sys.path:
            sys.path.insert(0, self.path("tools"))
        return __import__(name)


def lines_with(text, word):
    return [ln for ln in text.splitlines() if word in ln]


# ---------------------------------------------------------------- the tools are all there

@test()
def test_tools_run(f):
    for t in TOOLS:
        if not t.endswith(".py"):   # data a tool reads
            continue
        if t == "refpack.py":   # no --help: it prints its usage and exits 2
            expect("decompress" in f.run(t, code=2), "refpack.py printed no usage")
        else:
            f.run(t, "--help")


# ---------------------------------------------------------------- formats, byte for byte

@test()
def test_archives(f):
    archives = sorted(os.path.relpath(os.path.join(d, n), f.root).replace("\\", "/")
                      for d, _dirs, names in os.walk(f.path("game", "data")) for n in names
                      if n.lower().endswith(".ast"))
    expect(archives, "no .ast archives under game/data")
    out = f.run("bgfa.py", "check", *archives)
    expect("0 of %d archives differ" % len(archives) in out, out.strip().splitlines()[-1])


@test()
def test_archive_extract_rebuild(f):
    f.run("bgfa.py", "extract", MAINMENU, "-o", "work/mainmenu")
    f.run("bgfa.py", "rebuild", MAINMENU, "work/mainmenu", "-o", "work/mainmenu.ast", "--strict")
    expect(filecmp.cmp(f.path("work", "mainmenu.ast"), f.path(*MAINMENU.split("/")), shallow=False),
           "an unchanged extract and rebuild of mainmenu.ast isn't the same file")


@test()
def test_refpack(f):
    import random
    refpack = f.import_tool("refpack")
    bgfa = f.import_tool("bgfa")
    rng = random.Random(1)
    cases = [b"", b"x", bytes(rng.randrange(256) for _ in range(5000)),
             b"NBA Jam " * 4000 + bytes(range(256)) * 8]
    cases += [e.data for e in bgfa.Archive.load(f.path(*ATTRIB.split("/"))).entries if e.refpacked]
    expect(len(cases) > 4, "attribdb_big.ast has no RefPack entries")
    for i, data in enumerate(cases):
        packed = refpack.compress(data)
        expect(refpack.decompress(packed) == data, "case %d (%d bytes) doesn't come back" % (i, len(data)))


@test()
def test_databases(f):
    out = f.run("tdb.py", "check", BOUNCE, STRINGS)
    expect("FAIL" not in out and "DIFF" not in out, out)


@test()
def test_attribdb_check(f):
    f.run("attribdb.py", "check", ATTRIB)


# ---------------------------------------------------------------- edits, and diff lists them

@test()
def test_tdb_edit(f):
    db = f.copy(BOUNCE, "work/bounce.db")
    f.run("tdb.py", "set", db, "player", "53", "FirstName=Testy", "Rating_Speed=3")
    out = f.run("tdb.py", "get", db, "player", "LastName=Bryant", "FirstName", "Rating_Speed")
    expect("Testy" in out and "3" in out, "get after set: " + out)
    diff = f.run("tdb.py", "diff", BOUNCE, db).strip().splitlines()
    expect(len(diff) == 2 and "player 53" in diff[0] and "FirstName Kobe -> Testy" in diff[0]
           and "Rating_Speed" in diff[0] and diff[1] == "(1 difference)", "diff: %s" % diff)
    expect(f.run("tdb.py", "diff", BOUNCE, BOUNCE).strip() == "(0 differences)", "a file differs from itself")


@test()
def test_tdb_strings(f):
    db = f.copy(STRINGS, "work/eng_us.db")
    f.run("tdb.py", "add", db, "LanguageStrings", "stringid=TXT_TOOLTEST_LINE", "sourcetext=Tool test line")
    f.run("tdb.py", "check", db)
    diff = f.run("tdb.py", "diff", STRINGS, db).strip().splitlines()
    expect(diff == ["TXT_TOOLTEST_LINE: added, 'Tool test line'", "(1 difference)"], "diff: %s" % diff)


@test()
def test_attribdb_edit(f):
    f.run("attribdb.py", "set", ATTRIB, "ge_gen3player", "dwayne_wade", "HeadScale=1.3", "Body=thin_body_mesh",
          "-o", "work/attribdb_big.ast")
    f.run("attribdb.py", "check", "work/attribdb_big.ast")
    out = f.run("attribdb.py", "get", "work/attribdb_big.ast", "ge_gen3player", "dwayne_wade", "HeadScale")
    expect("1.3" in out, "get after set: " + out)
    diff = f.run("attribdb.py", "diff", ATTRIB, "work/attribdb_big.ast").strip().splitlines()
    expect(diff == ["ge_gen3player/dwayne_wade Body: ge_mesh/average_body_mesh -> ge_mesh/thin_body_mesh",
                    "ge_gen3player/dwayne_wade HeadScale: 0.68 -> 1.3", "(2 differences)"], "diff: %s" % diff)


@test()
def test_textures(f):
    f.run("xenos_tex.py", "export", MAINMENU, "-o", "work/png")
    expect(os.path.isfile(f.path("work", "png", BANNER + ".png")), "export wrote no %s.png" % BANNER)
    f.run("xenos_tex.py", "dds", "work/png/%s.png" % BANNER, "-o", "work/%s.dds" % BANNER)
    out = f.run("xenos_tex.py", "info", "work/%s.dds" % BANNER)
    expect("dxt" in out.lower(), "info on the DDS: " + out)


# ---------------------------------------------------------------- a mod: check, pack, Add a mod

def make_mod(f, mod_id="tooltest"):
    """mods/<id>: one player renamed, a texture, and a file the same as the game's."""
    f.write("mods/%s/mod.toml" % mod_id, 'name = "Tool test"\nversion = "1.0"\nauthor = "test"\n')
    db = f.copy(BOUNCE, "mods/%s/data/xenon/database/bounce.db" % mod_id)
    f.run("tdb.py", "set", db, "player", "53", "FirstName=Testy")
    f.copy(MAINMENU, "mods/%s/data/xenon/fe/bounce/screens/menus/mainmenu.ast" % mod_id)   # same as the game's
    if not os.path.isfile(f.path("work", "png", BANNER + ".png")):
        f.run("xenos_tex.py", "export", MAINMENU, "-o", "work/png")
    f.copy("work/png/%s.png" % BANNER, "mods/%s/textures/%s.png" % (mod_id, BANNER))
    return "mods/" + mod_id


@test()
def test_mod_check(f):
    mod = make_mod(f)
    out = f.run("mod_check.py", mod)
    expect("0 errors" in out and "1 texture replaced" in out, out)
    expect(lines_with(out, "bounce.db: 1 player record"), "no summary of the change: " + out)
    expect(lines_with(out, "mainmenu.ast"), "the file the same as the game's isn't noted: " + out)
    f.copy("%s/textures/%s.png" % (mod, BANNER), "%s/textures/no_such_texture_tt.png" % mod)
    out = f.run("mod_check.py", mod, code=1)
    expect(lines_with(out, "no_such_texture_tt"), "a texture named after no texture isn't caught: " + out)


@test()
def test_mod_check_digit_names(f):
    mod = make_mod(f)
    out = f.run("mod_check.py", mod, "-q")
    expect(not lines_with(out, "digit"), "a roster without digits in a name is noted: " + out)
    f.run("tdb.py", "set", mod + "/data/xenon/database/bounce.db", "player", "53", "LastName=Bryant2")
    out = f.run("mod_check.py", mod, "-q")
    hits = lines_with(out, "Testy Bryant2 (LA Lakers) has a digit")
    expect(hits, "a last name with a digit isn't noted, with the player and team: " + out)
    expect(hits[0].startswith("note:") and "0 errors" in out, "that's a note, not an error: " + out)


@test()
def test_mod_pack_and_add(f):
    mod = make_mod(f)
    f.run("mod_pack.py", mod, "-o", "work")
    zip_path = f.path("work", "tooltest-1.0.zip")
    expect(os.path.isfile(zip_path), "mod_pack.py wrote no tooltest-1.0.zip")
    names = sorted(zipfile.ZipFile(zip_path).namelist())
    expect(names == ["tooltest/data/xenon/database/bounce.db", "tooltest/mod.toml",
                     "tooltest/textures/%s.png" % BANNER], "the zip holds %s" % names)
    # Add a mod, as the launcher runs it
    out = f.run("mod_import.py", "work/tooltest-1.0.zip", "--force", "--progress", "--mods", "work/added")
    expect(out.strip().splitlines()[-1] == "mod id: tooltest", "the last line isn't the mod id: " + out)
    expect(f.files("work/added") == ["tooltest/" + n.split("/", 1)[1] for n in names],
           "Add a mod wrote %s" % f.files("work/added"))
    for n in names:
        rel = n.split("/", 1)[1]
        expect(filecmp.cmp(f.path("work", "added", "tooltest", *rel.split("/")), f.path("mods", "tooltest", *rel.split("/")),
                           shallow=False), "%s isn't copied as it was" % rel)
    f.run("mod_import.py", "work/tooltest-1.0.zip", "--mods", "work/added", code=None)   # there already


def write_zip(path, files):
    with zipfile.ZipFile(path, "w") as z:
        for name, data in files.items():
            z.writestr(name, data)


@test()
def test_add_refuses(f):
    os.makedirs(f.path("work", "added"))
    toml = b'name = "Top"\nversion = "1"\nbase = "missing_base_tt"\n'
    write_zip(f.path("work", "top.zip"), {"top/mod.toml": toml, "top/data/common/x.xml": b"<x/>"})
    out = f.run("mod_import.py", "work/top.zip", "--force", "--mods", "work/added", code=None)
    expect("missing_base_tt" in out, "a missing base isn't said: " + out)
    write_zip(f.path("work", "evil.zip"), {"evil/mod.toml": b'name = "Evil"\n',
                                           "evil/data/../../../escaped_tt.txt": b"x"})
    f.run("mod_import.py", "work/evil.zip", "--force", "--mods", "work/added", code=None)
    write_zip(f.path("work", "con.zip"), {"con/mod.toml": b'name = "Con"\n', "con/data/common/CON.xml": b"x"})
    f.run("mod_import.py", "work/con.zip", "--force", "--mods", "work/added", code=None)
    expect(f.files("work/added") == [], "a refused zip wrote %s" % f.files("work/added"))
    escaped = [os.path.join(d, n) for d, _dirs, names in os.walk(f.root) for n in names if n == "escaped_tt.txt"]
    expect(not escaped and not os.path.exists(os.path.join(os.path.dirname(f.root), "escaped_tt.txt")),
           "a ../ path was written: %s" % escaped)


# ---------------------------------------------------------------- finding things

@test()
def test_player(f):
    out = f.run("mod_player.py", "show", "Kobe Bryant")
    for want in ("LA Lakers", "ge_gen3player/kobe_bryant", "kobe_bryant_home_head_dif", "lal_current_away_cm"):
        expect(want in out, "show has no %s: %s" % (want, out))
    out = f.run("mod_player.py", "export", "Kobe Bryant", "-o", "work/kobe")
    expect(len(f.files("work/kobe")) == 6, "export wrote %s" % f.files("work/kobe"))
    expect(lines_with(f.run("mod_player.py", "list", "--team", "LAL"), "Kobe Bryant"), "list --team LAL lacks Kobe")
    f.run("mod_player.py", "show", "Bryant", code=1)   # names two players
    make_mod(f)
    out = f.run("mod_player.py", "show", "Testy Bryant", "--mod", "mods/tooltest")
    expect("from the mod tooltest" in out, "--mod doesn't read the mod's roster: " + out)


@test()
def test_find(f):
    out = f.run("mod_find.py", "kobe")
    for want in ("textures (", "looks (", "records (", "text (", "TXT_BOSS_KOBE", "ge_gen3player/kobe_bryant"):
        expect(want in out, "find kobe has no %s" % want)
    f.run("mod_find.py", "zzqqxx_nothing", code=1)
    make_mod(f)
    out = f.run("mod_find.py", BANNER, "--only", "textures", "--mod", "mods/tooltest")
    expect("replaced by textures/%s.png" % BANNER in out, "--mod doesn't see the mod's texture: " + out)


@test()
def test_commentary(f):
    graffiti = "data/xenon/audio/speech/sentence/commentary/graffitiruntime.xml"
    f.write("mods/talk/mod.toml", 'name = "Talk"\n')
    db = f.copy(BOUNCE, "mods/talk/data/xenon/database/bounce.db")
    out = f.run("mod_commentary.py", "check", "mods/talk")
    expect("0 players and 0 teams get new commentary" in out, "the game's own roster changes: " + out)
    f.run("tdb.py", "set", db, "player", "LastName=Davis", "FirstName=Anthony")   # on Baron Davis's clips
    f.run("tdb.py", "set", db, "team", "Name=Bobcats", "Name=Hornets")            # the Charlotte Hornets
    out = f.run("mod_commentary.py", "write", "mods/talk", "--takes")
    expect(lines_with(out, "Anthony Davis (Cleveland Cavaliers): on Baron Davis's clips -> SpeechID 392, 9 takes"),
           "Anthony Davis doesn't get Baron Davis's last-name takes: " + out)
    expect(not lines_with(out, "PS_W_SUF_MED_BADAVIS_01"), '"Baron Davis with" is kept: ' + out)
    expect(lines_with(out, 'Charlotte Hornets: "Charlotte" from the Charlotte Bobcats, "Hornets" from the New Orleans'
                      ' Hornets -> SpeechID 69'), "the Hornets don't get both halves: " + out)
    expect(not lines_with(out, "INTRO_HOME"), "an intro that names the Bobcats is kept: " + out)
    text = open(f.path("mods", "talk", *graffiti.split("/")), encoding="utf-8-sig").read()
    for table in ('TagName="playerID_392_2" numRefs="9"', 'TagName="teamID_69_2"', 'TagName="tID_scoring_team_69_2"'):
        expect(table in text, "no %s in the mod's graffitiruntime.xml" % table)
    expect('numTables="%d"' % text.count("<TagTable ") in text, "numTables doesn't count the tables")
    got = f.run("tdb.py", "get", db, "player", "FirstName=Anthony", "SpeechID")
    expect("SpeechID = 392" in got, "bounce.db: " + got)
    before = [open(f.path("mods", "talk", *p.split("/")), "rb").read() for p in (graffiti, "data/xenon/database/bounce.db")]
    f.run("mod_commentary.py", "write", "mods/talk")
    after = [open(f.path("mods", "talk", *p.split("/")), "rb").read() for p in (graffiti, "data/xenon/database/bounce.db")]
    expect(before == after, "a second run changes the mod")
    # A graffitiruntime.xml the mod maker edited is theirs: write leaves it and bounce.db alone.
    mine = f.path("mods", "talk", *graffiti.split("/"))
    with open(mine, "rb") as fh:
        edited = fh.read().replace(b'TagName="playerID_392_2"', b'TagName="playerID_393_2"', 1)
    with open(mine, "wb") as fh:
        fh.write(edited)
    out = f.run("mod_commentary.py", "write", "mods/talk", code=1)
    expect("of its own" in out, "write doesn't say the file is the mod's own: " + out)
    expect(open(mine, "rb").read() == edited, "write changed the mod's own graffitiruntime.xml")


# ---------------------------------------------------------------- the PS3 mods (--full)

@test(full=True)
def test_ps3_import(f):
    downloads = os.path.join(REPO, "game", "mod-downloads")
    zips = sorted(os.path.join(d, n) for d, _dirs, names in os.walk(downloads) for n in names
                  if n.lower().endswith(".zip"))
    expect(zips, "no PS3 mod zips in %s" % downloads)
    for z in zips:
        out = f.run("mod_import.py", z, "--force", "--progress", "--mods", "work/ps3")
        mod_id = out.strip().splitlines()[-1].split("mod id: ", 1)[-1]
        out = f.run("mod_check.py", "work/ps3/" + mod_id, "-q")
        expect("0 errors" in out, "%s: %s" % (mod_id, out.strip().splitlines()[-1]))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--tools", default=HERE, help="the folder of tools to test (default: this one's)")
    ap.add_argument("--game", default=None, help="the extracted game (default game/extracted, or game/)")
    ap.add_argument("--full", action="store_true", help="also import the PS3 mods in game/mod-downloads")
    ap.add_argument("-k", metavar="TEXT", help="only the tests whose name has this")
    args = ap.parse_args(argv)
    game = args.game
    if game is None:
        game = next((g for g in (os.path.join(REPO, "game", "extracted"), os.path.join(REPO, "game"))
                     if os.path.isdir(os.path.join(g, "data", "xenon"))), None)
    if not game or not os.path.isdir(os.path.join(game, "data", "xenon")):
        raise SystemExit("no extracted game (data/xenon) found: --game says where it is")
    missing = [t for t in TOOLS if not os.path.isfile(os.path.join(args.tools, t))]
    if missing:
        raise SystemExit("%s: no %s (a release without them would break)" % (args.tools, ", ".join(missing)))
    # This repository's tools folder holds much else; a release's holds only the tools, all of them.
    names = list(TOOLS) if os.path.samefile(args.tools, HERE) else sorted(
        n for n in os.listdir(args.tools) if n.endswith((".py", ".tsv")) and n != os.path.basename(__file__))
    chosen = [(n, fn) for n, fn, full in TESTS if (args.full or not full) and (not args.k or args.k in n)]
    if not chosen:
        raise SystemExit("no test matches %r" % args.k)
    print("testing the tools in %s on %s" % (os.path.abspath(args.tools), os.path.abspath(game)), flush=True)
    failed = []
    for name, fn in chosen:
        f = Folder(args.tools, names, game)
        t0 = time.time()
        try:
            fn(f)
            print("ok    %-24s %5.1f s" % (name, time.time() - t0), flush=True)
        except Failed as ex:
            failed.append(name)
            print("FAIL  %-24s %s" % (name, str(ex).replace("\n", "\n      ")), flush=True)
        except Exception:  # noqa: BLE001 - a crash in a test is a failure, not the end of the run
            failed.append(name)
            print("FAIL  %-24s\n      %s" % (name, traceback.format_exc().replace("\n", "\n      ")), flush=True)
        finally:
            f.remove()
    print("%d passed, %d failed%s" % (len(chosen) - len(failed), len(failed),
                                      ": " + ", ".join(failed) if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
