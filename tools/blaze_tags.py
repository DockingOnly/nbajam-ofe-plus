"""Lists the TDF members of a Blaze class from its recompiled visit function.

BlazeSDK's generated TDF classes have a visit(visitor, ...) method that calls the visitor once per
member, in wire order, with the member's tag in r6 (`lis r6,X` + `ori r6,r6,Y`) and a visitor
method picked by vtable offset (the member's type). This reads that pattern out of
generated/default/*.cpp, so the server can answer with exactly the members the game decodes.

    python tools/blaze_tags.py 826C0230 [826E2B90 ...]

Find a class's visit function from its name string: the class's vtable sits right before
its short name string, and visit is the vtable's second entry.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

GENERATED = Path(__file__).resolve().parent.parent / "generated" / "default"

# Visitor vtable offsets seen so far, by the member type they read (BlazeSDK 3.9 TdfVisitor).
VISIT_TYPES: dict[int, str] = {8: "object id", 16: "int list", 20: "union", 24: "struct",
                               28: "enum", 32: "blob",
                               36: "string", 40: "bitfield", 48: "uint64", 52: "int64", 56: "uint32",
                               60: "int32", 64: "uint16", 72: "uint8?", 76: "uint8", 80: "bool",
                               84: "map", 88: "list"}


def decode_tag(value: int) -> str:
    value >>= 8
    return "".join(chr(((value >> shift) & 0x3F) + 0x20) for shift in (18, 12, 6, 0)).rstrip()


def function_source(address: str) -> str:
    name = f"sub_{address.upper()}"
    start = re.compile(rf"DEFINE_REX_FUNC\({name}\) {{")
    for path in sorted(GENERATED.glob("nbajam_recomp.*.cpp")):
        text = path.read_text(errors="replace")
        m = start.search(text)
        if m:
            end = text.find("\n}\n", m.end())
            return text[m.start():end]
    raise SystemExit(f"{name} not found in {GENERATED}")


def members(source: str) -> list[tuple[str, int]]:
    """(tag, visitor vtable offset) per visitor call, in order. A call is everything up to its
    bctrl (or the tail call that ends the function); `ori` is left out when the low half is 0."""
    out = []
    hi = lo = offset = None
    for line in source.splitlines():
        line = line.strip()
        if m := re.match(r"// lis r6,(-?\d+)", line):
            hi, lo = int(m.group(1)) & 0xFFFF, 0
        elif m := re.match(r"// ori r6,r6,(\d+)", line):
            lo = int(m.group(1))
        elif m := re.match(r"// lwz r(\d+),(\d+)\(r\1\)", line):
            offset = int(m.group(2))  # the visitor method (r11 for a call, r10 for a tail call)
        elif line.startswith(("// bctr", "// b ")):
            if hi is not None:
                out.append((decode_tag((hi << 16) | lo), offset if offset is not None else -1))
            hi = lo = offset = None
    return out


IMAGE = Path(__file__).resolve().parent.parent / "out" / "default.pe"
BASE = 0x82000000


def visit_function(class_name: str) -> str:
    """The visit function of a TDF class, from the vtable that sits just before its name."""
    data = IMAGE.read_bytes()
    at = -1
    while True:
        at = data.find(class_name.encode() + b"\0", at + 1)
        if at < 0:
            raise SystemExit(f"no vtable found before a '{class_name}' string")
        if at % 4:
            continue
        # The vtable ends at the name: [dtor, visit, ?, ?, getName, getFullName, ?, ?].
        vtable = [int.from_bytes(data[at - 32 + 4 * k:at - 28 + 4 * k], "big") for k in range(8)]
        if all(0x82200000 <= v < 0x82B00000 for v in vtable):
            return f"{vtable[1]:08X}"


def main() -> None:
    for name in sys.argv[1:] or ["PreAuthResponse"]:
        address = name if re.fullmatch(r"[0-9A-Fa-f]{8}", name) else visit_function(name)
        print(f"{name} (visit sub_{address.upper()}):")
        for tag, offset in members(function_source(address)):
            print(f"  {tag:<4}  visitor +{offset} {VISIT_TYPES.get(offset, '')}")


if __name__ == "__main__":
    main()
