#!/usr/bin/env python3
"""Import a PlayStation 3 NBA JAM: On Fire Edition mod into a mod folder for this port.

Input is the mod's installed PS3 game folder (the one holding USRDIR and PARAM.SFO), e.g. after
installing its .pkg with RPCS3: rpcs3/dev_hdd0/game/<TITLE ID>. Output is mods/<id>/ holding only
what the mod changes, in the 360 game's layout, ready to choose with `mod = "<id>"`.

What happens to each file of the mod's data/ (PS3 data/ps3/... maps to data/xenon/...):

- identical to the 360 game's file: left out;
- data/common, databases, XML and text: copied when they differ (text compared without BOM,
  line-ending or trailing-space differences);
- .ast archives: rebuilt from the 360 game's archive, with the mod's changed entries in it.
  PS3 textures (GTF, and DDS in the front end) are converted to the 360's tiled XPR2. A texture
  is only replaced when the mod changed it: in-game textures convert to exactly the 360 bytes
  when unchanged; front-end ones were compressed separately for each console, so they are
  compared by how they look (and PS3 copies padded to powers of two are cropped back to the
  360 size). Models, animation, XML and front-end movies are the same on both consoles and
  are taken as they are. Shaders and audio banks are the 360 game's own and stay;
- audio, options.viv, PS3 boot and save icons, EBOOT.BIN: the 360 game's own, left out;
- the roster-update archives at the root of USRDIR (rend_roster_update_big.ast and friends),
  which the game looks for on its update drive, are converted whole.

Everything left out or kept is listed in mods/<id>/import_report.txt.

    python tools/mod_import.py RPCS3_GAME_FOLDER --id 1990s
    python tools/mod_import.py RPCS3_GAME_FOLDER --id 1990s --name "1990s On Fire Edition" --force
"""
import argparse
import os
import re
import shutil
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bgfa  # noqa: E402
import xenos_tex as xt  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TAG_XPR2 = b"RPX."
TAG_GTF = b"FTG."
TAG_FE_TEX = b"\xd3\x23\x49\x26"
# Entry types that are each console's own code or audio: the 360 game's stay.
PLATFORM_TAGS = {
    b"\xbe\x92\x74\x1f",   # shaders
    b"\x85\x19\x05\x18",   # shader sources
    b"\x42\x42\x4e\x46",   # audio banks
    b"\xfc\xba\xf1\xba",   # audio event data
}
# Folders (360 side, lower case) whose files are the console's own.
PLATFORM_DIRS = ("data/xenon/audio/", "data/xenon/bigs/audio/", "data/xenon/saveload/")
ROOT_ARCHIVES = ("rend_roster_update_big.ast", "db_roster_update_big.ast", "fe_big.ast")
TEXT_EXT = (".xml", ".txt", ".ini", ".cfg", ".css")


class Report:
    def __init__(self):
        self.lines = []
        self.counts = {}

    def add(self, kind, text):
        self.counts[kind] = self.counts.get(kind, 0) + 1
        self.lines.append("%-14s %s" % (kind, text))

    def write(self, path, header):
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(header + "\n\n")
            for k in sorted(self.counts):
                f.write("%-14s %d\n" % (k, self.counts[k]))
            f.write("\n")
            f.write("\n".join(self.lines) + "\n")


def read_sfo(path):
    """PARAM.SFO key/value pairs (strings and integers)."""
    out = {}
    try:
        d = open(path, "rb").read()
    except OSError:
        return out
    if d[:4] != b"\0PSF":
        return out
    _ver, keys, vals, n = struct.unpack_from("<IIII", d, 4)
    for i in range(n):
        ko, fmt, ln, _mx, vo = struct.unpack_from("<HHIII", d, 20 + 16 * i)
        key = d[keys + ko:d.index(b"\0", keys + ko)].decode("latin1")
        raw = d[vals + vo:vals + vo + ln]
        out[key] = int.from_bytes(raw, "little") if fmt == 0x0404 else raw.rstrip(b"\0").decode("utf-8", "replace")
    return out


def norm_text(b):
    if b.startswith(b"\xef\xbb\xbf"):
        b = b[3:]
    return b"\n".join(line.rstrip() for line in b.replace(b"\r\n", b"\n").split(b"\n")).strip()


def index_files(root):
    idx = {}
    for dp, _dirs, fs in os.walk(root):
        for f in fs:
            full = os.path.join(dp, f)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            idx[rel.lower()] = rel
    return idx


# ---------------------------------------------------------------- textures

def convert_texture(mod_data, base_data, fe, name, report, where):
    """The 360 texture for a mod's PS3 texture, or None to keep the base game's.
    Raises ValueError when the PS3 texture can't be read."""
    tex = xt.read_ps3(mod_data)
    like = None
    if base_data is not None and base_data[:4] == b"XPR2":
        like = xt.Xpr2(base_data)
        try:
            btex = xt.read_xpr2(base_data)
        except ValueError:
            btex = None
        if btex is not None:
            if fe and (tex.width, tex.height) != (btex.width, btex.height) and len(tex.levels) == 1 \
                    and tex.width >= btex.width and tex.height >= btex.height:
                try:
                    tex = xt.crop(tex, btex.width, btex.height)
                except ValueError:
                    pass
            same = xt.looks_same(btex, tex) if fe else xt.same_texture(btex, tex)
            if same:
                return None
            if (tex.width, tex.height) != (btex.width, btex.height):
                report.add("resized", "%s %s: %dx%d -> %dx%d" % (where, name, btex.width, btex.height,
                                                               tex.width, tex.height))
    return xt.build_xpr2(tex, like, name=name.lower().encode("latin1") if like is None else b"",
                         fe_style=fe)


# ---------------------------------------------------------------- archives

def sort_mode(arc):
    names = [e.name for e in arc.entries]
    if names and all(names) and names == sorted(names):
        return "name"
    ids = [e.id for e in arc.entries]
    if ids == sorted(ids):
        return "id"
    return None


def merge_archive(base_path, mod_path, rel, report):
    """The base archive with the mod's changes, or None when nothing changed."""
    mod = bgfa.Archive.load(mod_path)
    base = bgfa.Archive.load(base_path) if base_path else None
    out = base if base is not None else bgfa.Archive()
    if base is None:
        # A new archive: same layout as the mod's, textures converted.
        out.widths = bytearray(mod.widths)
        out.namelen = mod.namelen
        out.n1_extra = mod.n1_extra
        out.align = mod.align
    by_key = {e.key: e for e in out.entries}
    hash_hi = None
    if out.entries and not any(e.name for e in out.entries):
        hash_hi = out.entries[0].id & ~0xFFFFFFFF
    mode = sort_mode(base) if base is not None else sort_mode(mod)
    changed = added = textures = 0
    for me in mod.entries:
        tag = mod.type_tag(me)
        key = me.key
        be = by_key.get(key)
        where = "%s %s" % (rel, key)
        if tag in PLATFORM_TAGS:
            if be is None:
                report.add("left out", "%s (%s, PS3 only)" % (where, bgfa.type_label(tag)))
            continue
        is_tex = tag == TAG_GTF or (tag == TAG_FE_TEX and me.data[:4] in (b"DDS ", b"\x01\x05\x00\x00"))
        if is_tex:
            fe = tag == TAG_FE_TEX
            try:
                new = convert_texture(me.data, be.data if be is not None else None, fe, me.name or key,
                                      report, rel)
            except ValueError as ex:
                report.add("kept 360", "%s: %s" % (where, ex))
                continue
            if new is None:
                continue
            out_tag = TAG_FE_TEX if fe else TAG_XPR2
            data = new
            textures += 1
        else:
            out_tag = tag
            data = me.data
            if be is not None and be.data == data:
                continue
        if be is not None:
            if out.type_tag(be) != out_tag:
                be.type = out.type_index(out_tag)
            be.set_data(data)
            changed += 1
        else:
            ident = me.id
            if hash_hi is not None:
                ident = hash_hi | (me.id & 0xFFFFFFFF)
            e = out.add(out_tag, ident, me.name, data, flags=me.flags)
            by_key[e.key] = e
            added += 1
    if base is not None and not changed and not added:
        return None, 0, 0, 0
    if mode == "name":
        out.entries.sort(key=lambda e: e.name)
    elif mode == "id":
        out.entries.sort(key=lambda e: e.id)
    return out, changed, added, textures


# ---------------------------------------------------------------- the import

def import_mod(src, base_root, out_dir, report, verbose=False):
    usr = os.path.join(src, "USRDIR") if os.path.isdir(os.path.join(src, "USRDIR")) else src
    if not os.path.isdir(os.path.join(usr, "data")):
        raise SystemExit("%s has no USRDIR/data: point at the mod's installed PS3 game folder" % src)
    base_idx = index_files(base_root)
    mod_idx = index_files(usr)
    written = 0
    t0 = time.time()
    for low, rel in sorted(mod_idx.items()):
        src_path = os.path.join(usr, rel)
        if "/" not in rel:
            if low in ROOT_ARCHIVES:
                target_rel, base_rel = rel, None
            else:
                report.add("left out", "%s (PS3 game file)" % rel)
                continue
        else:
            if not low.startswith("data/"):
                report.add("left out", "%s (not game data)" % rel)
                continue
            target_low = low.replace("data/ps3/", "data/xenon/", 1)
            base_rel = base_idx.get(target_low)
            target_rel = base_rel or rel.replace("data/ps3/", "data/xenon/", 1)
            if target_low.startswith(PLATFORM_DIRS):
                continue
        base_path = os.path.join(base_root, base_rel) if base_rel else None
        dst = os.path.join(out_dir, target_rel)
        data = None
        ext = os.path.splitext(low)[1]
        if ext == ".ast":
            if base_path and open(base_path, "rb").read() == open(src_path, "rb").read():
                continue
            t1 = time.time()
            arc, changed, added, tex = merge_archive(base_path, src_path, target_rel, report)
            if arc is None:
                if verbose:
                    print("  same    %s" % target_rel)
                continue
            n = arc.save(dst)
            written += n
            report.add("archive", "%s: %d changed, %d added, %d textures converted (%.1f MB)" % (
                target_rel, changed, added, tex, n / 1e6))
            print("  archive %s: %d changed, %d added (%.1fs)" % (target_rel, changed, added, time.time() - t1))
            continue
        if ext == ".gtf":
            # Standalone textures (boot screens): the 360 has an .xpr of the same name.
            xpr_rel = base_idx.get(target_low[:-4] + ".xpr")
            if not xpr_rel:
                report.add("left out", "%s (PS3 texture, no 360 counterpart)" % rel)
                continue
            base_data = open(os.path.join(base_root, xpr_rel), "rb").read()
            try:
                data = convert_texture(open(src_path, "rb").read(), base_data, False, "", report, rel)
            except ValueError as ex:
                report.add("kept 360", "%s: %s" % (rel, ex))
                continue
            if data is None:
                continue
            dst = os.path.join(out_dir, xpr_rel)
            target_rel = xpr_rel
        elif ext in (".png", ".viv", ".bin", ".sfo"):
            report.add("left out", "%s (PS3 only)" % rel)
            continue
        else:
            data = open(src_path, "rb").read()
            if base_path:
                old = open(base_path, "rb").read()
                if old == data or (ext in TEXT_EXT and norm_text(old) == norm_text(data)):
                    continue
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(data)
        written += len(data)
        report.add("file", "%s%s" % (target_rel, "" if base_path or ext == ".gtf" else " (new)"))
        if verbose:
            print("  file    %s" % target_rel)
    return written, time.time() - t0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("source", help="the mod's installed PS3 game folder (holding USRDIR)")
    ap.add_argument("--id", required=True, help="mod folder name under mods/")
    ap.add_argument("--name", help="display name (default: the package's title)")
    ap.add_argument("--version", help="version (default: the package's)")
    ap.add_argument("--author", default="")
    # The repository keeps the game in game/extracted; a release folder has it in game/.
    release_game = os.path.join(REPO, "game")
    default_base = (release_game if os.path.isfile(os.path.join(release_game, "default.xex"))
                    else os.path.join(REPO, "game", "extracted"))
    ap.add_argument("--base", default=default_base,
                    help="the 360 game's extracted folder (default game/extracted, or game/ in a release)")
    ap.add_argument("--mods", default=os.path.join(REPO, "mods"), help="mods folder (default mods/)")
    ap.add_argument("--force", action="store_true", help="replace an existing mods/<id>")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    if not args.id or any(c in args.id for c in '/\\:*?"<>|') or args.id in (".", ".."):
        raise SystemExit("--id must be a plain folder name")
    if not os.path.isdir(os.path.join(args.base, "data", "xenon")):
        raise SystemExit("%s doesn't look like the extracted 360 game (no data/xenon)" % args.base)
    out_dir = os.path.join(args.mods, args.id)
    if os.path.exists(out_dir) and not args.force:
        raise SystemExit("%s exists; use --force to replace it" % out_dir)
    sfo = read_sfo(os.path.join(args.source, "PARAM.SFO"))
    title = re.sub(r"\s*-\s*trial$", "", sfo.get("TITLE", ""), flags=re.I)
    name = args.name or title or args.id
    version = args.version or str(sfo.get("APP_VER") or sfo.get("VERSION") or "").lstrip("0") or ""

    tmp = out_dir + ".importing"
    if os.path.exists(tmp):
        shutil.rmtree(tmp)
    os.makedirs(tmp)
    report = Report()
    print("importing %s -> %s" % (args.source, out_dir))
    written, secs = import_mod(args.source, args.base, tmp, report, args.verbose)

    def q(s):
        return '"%s"' % s.replace("\\", "\\\\").replace('"', '\\"')
    with open(os.path.join(tmp, "mod.toml"), "w", encoding="utf-8", newline="\n") as f:
        f.write("name = %s\n" % q(name))
        if version:
            f.write("version = %s\n" % q(version))
        if args.author:
            f.write("author = %s\n" % q(args.author))
        f.write("made_from = %s\n" % q(("PS3 %s %s" % (sfo.get("TITLE_ID", ""), sfo.get("APP_VER", ""))).strip()))
    report.write(os.path.join(tmp, "import_report.txt"),
                 "Imported %s (%s) with tools/mod_import.py in %.0f s, %.1f MB written." % (
                     args.source, name, secs, written / 1e6))
    if os.path.exists(out_dir):
        shutil.rmtree(out_dir)
    os.replace(tmp, out_dir)
    print("done in %.0fs: %.1f MB in %s" % (secs, written / 1e6, out_dir))
    for k in sorted(report.counts):
        print("  %-14s %d" % (k, report.counts[k]))
    print("see %s" % os.path.join(out_dir, "import_report.txt"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
