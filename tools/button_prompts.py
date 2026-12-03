#!/usr/bin/env python3
"""PlayStation button prompts: make the front end's Xbox 360 art movies show the PS3 art they
already carry.

The Bounce front end was shared with the PS3 build, and the 360 data kept both sets of art.
Movies pick theirs in one of two ways, and each gets a small edit in its "Apt Data" file:

- Labels. A sprite has a frame labelled "Xenon" (or "FrXenon") and one labelled "PS3"
  ("FrPS3"), and the script calls gotoAndStop(GameSetup.GetPlatformName()). A label is a
  pointer from the frame item to its string, so exchanging the two pointers sends the game's
  "Xenon" to the PS3 art.
- Tests. A script compares the platform with PS3 and picks frames or clips by number or name
  (the tab bar's trigger icons, the Controls diagrams, the JAMnet RS icon). The platform values
  are strings ("EA_PLATFORM_XENON" against "EA_PLATFORM_PS3", "Xenon" against "PS3"), so
  turning that one equals2 into greater (0x49 to 0x67) makes the test true on the 360. Each
  site is listed with the bytes it must have, and left alone if they differ (a mod's own copy).

Nothing else changes: texts and behaviour that depend on the platform (saves, profiles,
online, menus) still say Xenon.

The patched movie is appended to a copy of the .ast archive, uncompressed, and its entry is
pointed at it; nothing else in the archive moves. src/nbajam_prompts.cpp does the same at
startup; this script is for testing and reading.

    python tools/button_prompts.py list             which movies and edits
    python tools/button_prompts.py mod OUT_DIR      write the patched archives as a mod folder
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bgfa  # noqa: E402

GAME = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "game", "extracted")
FE = "data/xenon/fe/bounce/"

# Movies whose platform frames are button or controller art.
LABELLED = [
    "parts/helpbarcallout.ast",              # the help bar's button callouts
    "parts/popups/popupbutton.ast",          # buttons on popups
    "popups/commonpopup.ast",
    "components/keyboardkey.ast",            # on-screen keyboard hints
    "components/jamnet/roadtripfeed.ast",    # Road Trip panel's RS button
    "screens/playnow/profileselect.ast",     # profile select's A button
    "parts/controller/controllerindicator.ast",  # controller icons (side select)
    "parts/controller/controllerlabel.ast",
    "parts/controller/controllerstar.ast",
    "components/extras/howtoplay.ast",       # How to Play pages
    "screens/ingame/tutorial/tutorial_blockchallenge.ast",
    "screens/ingame/tutorial/tutorial_blockflickup.ast",
    "screens/ingame/tutorial/tutorial_dunkflickup.ast",
    "screens/ingame/tutorial/tutorial_playermovement.ast",
    "screens/ingame/tutorial/tutorial_shootflickup.ast",
    "screens/ingame/tutorial/tutorial_shove.ast",
    "screens/ingame/tutorial/tutorial_steal.ast",
]

# Platform tests on button art: offset of the equals2 in the Apt Data, and the 7 bytes ending
# with it (the PS3 operand's lookup, then equals2).
EQUALS2, GREATER = 0x49, 0x67
TESTS = {
    "components/carousel.ast": [(0x135C, "af4faf50af5149")],          # tab bar LT/RT icons
    "components/jamnet/jamfeed.ast": [(0x24E7, "af49af4baf4c49")],    # JAMnet RS icon
    "screens/extras/controls.ast": [(0x8085, "af2aaf2baf2c49")],      # Controls diagrams
    "screens/jamprofile/jamprofile.ast": [(0x62C7, "184ea301194e49")],  # JAM profile RS icon
}

MOVIES = LABELLED + [m for m in TESTS if m not in LABELLED]

SIGNATURE = 0x09876543
PAIRS = [(b"Xenon", b"PS3"), (b"FrXenon", b"FrPS3")]


def u32(d, o):
    return struct.unpack_from(">I", d, o)[0]


def cstr(d, o):
    return bytes(d[o:d.index(b"\0", o)])


def label_swaps(apt, const):
    """(offset a, offset b, description) for every label pointer pair to exchange."""
    # The movie character's offset in the Apt Data is in the constant file, at 20.
    movie = u32(const, 20)
    out = []
    count, chars = u32(apt, movie + 28), u32(apt, movie + 32)
    sprites = [movie] + [u32(apt, chars + 4 * c) for c in range(count)]
    for n, ch in enumerate(sprites):
        # Sprites (5) and the movie (9); other characters have no frames.
        if not ch or u32(apt, ch + 4) != SIGNATURE or u32(apt, ch) not in (5, 9):
            continue
        if n and ch == movie:
            continue
        labels = {}
        frames, fptr = u32(apt, ch + 16), u32(apt, ch + 20)
        for f in range(frames):
            items, iptr = u32(apt, fptr + 8 * f), u32(apt, fptr + 8 * f + 4)
            for k in range(items):
                item = u32(apt, iptr + 4 * k)
                if u32(apt, item) == 2:  # frame label
                    labels[cstr(apt, u32(apt, item + 4))] = item + 4
        where = f"character {n - 1}" if n else "movie"
        for xenon, ps3 in PAIRS:
            if xenon in labels and ps3 in labels:
                out.append((labels[xenon], labels[ps3], f"{where} labels {xenon.decode()}/{ps3.decode()}"))
    return out


def apt_entry(arc, magic=b"Apt Data"):
    for e in arc.entries:
        if e.data.startswith(magic):
            return e
    return None


def patch_movie(movie, apt, const):
    """Patches apt (a bytearray) in place; returns what it did."""
    done = []
    for a, b, what in label_swaps(apt, const):
        apt[a:a + 4], apt[b:b + 4] = apt[b:b + 4], apt[a:a + 4]
        done.append(what)
    for at, expect in TESTS.get(movie, []):
        want = bytes.fromhex(expect)
        if apt[at + 1 - len(want):at + 1] == want:
            apt[at] = GREATER
            done.append(f"test at {at:#x} made true")
        else:
            done.append(f"test at {at:#x} not as expected, left alone")
    return done


def patch_archive(movie, raw):
    """The archive with its movie's platform art swapped (or None), and what was done."""
    arc = bgfa.Archive.parse(raw)
    e, c = apt_entry(arc), apt_entry(arc, b"Apt constant file")
    if e is None or c is None:
        return None, []
    apt = bytearray(e.data)
    done = patch_movie(movie, apt, c.data)
    if apt == e.data:
        return None, done
    # Append the patched movie, uncompressed, and point its entry at it.
    w = arc.widths
    shift = w[6]
    out = bytearray(raw)
    out += b"\0" * (-len(out) % (1 << shift))
    offset = len(out)
    out += apt
    # The entry's row in the table: header, type list, then fixed-size rows of flags, type,
    # id, offset, size, delta and name.
    hsz = struct.unpack_from("<I", raw, 0x10)[0]
    ntypes = struct.unpack_from("<I", raw, 0x28)[0]
    row = 1 + sum(w[1:6]) + arc.namelen
    o = hsz + 4 * ntypes + row * arc.entries.index(e)
    fields = [(o + 1 + sum(w[1:k]), w[k]) for k in range(1, 6)]  # type, id, offset, csize, delta
    for (at, width), value in zip(fields[2:], (offset >> shift, len(apt), 0)):
        if value >= 1 << (8 * width):
            raise ValueError(f"value {value} doesn't fit {width} bytes")
        out[at:at + width] = value.to_bytes(width, "little")
    out[o] &= 0xFE  # not compressed
    return bytes(out), done


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["list", "mod"])
    ap.add_argument("out", nargs="?")
    ap.add_argument("--game", default=GAME)
    a = ap.parse_args()
    if a.cmd == "mod" and not a.out:
        ap.error("mod needs OUT_DIR")
    for movie in MOVIES:
        raw = open(os.path.join(a.game, FE, movie), "rb").read()
        patched, done = patch_archive(movie, raw)
        print(f"{movie}: " + ("; ".join(done) if done else "nothing to change"))
        if a.cmd == "mod" and patched:
            assert apt_entry(bgfa.Archive.parse(patched)) is not None  # reads back
            dest = os.path.join(a.out, FE, movie)
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            open(dest, "wb").write(patched)


if __name__ == "__main__":
    main()
