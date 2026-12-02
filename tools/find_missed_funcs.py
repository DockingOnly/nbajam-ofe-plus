#!/usr/bin/env python3
"""Find functions ReXGlue's analysis merged into the function before them: code pointers in
.rdata/.data that land inside a recompiled function instead of at a start. An indirect call
to such an address has no recompiled entry and crashes at run time.

A pointer counts as a candidate when
  - it isn't a known function start (generated/default/nbajam_register.cpp, + nbajam_functions.toml),
  - it isn't part of a jump table (a neighbouring pointer in the same run lands in the same function),
  - the instruction before it ends a function (blr, b, bctr, or zero padding),
  - no branch inside the containing function, before it, reaches it or beyond (crossing branches).

Prints TOML lines for nbajam_functions.toml, each sized up to the next known start (function,
candidate or .pdata entry) without trailing padding. Review with tools/ppc_dis.py before adding.

    python tools/find_missed_funcs.py
"""
import bisect
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(__file__))
from ppc_dis import Image  # noqa: E402

BLR, BCTR = 0x4E800020, 0x4E800420


def is_terminator(w):
    return w in (BLR, BCTR, 0) or (w >> 26) == 18 and (w & 1) == 0  # b (no link)


def branch_target(a, w):
    op = w >> 26
    if op == 18:  # b/bl
        off = w & 0x03FFFFFC
        if off & 0x02000000:
            off -= 0x04000000
        return off if w & 2 else a + off
    if op == 16:  # bc
        off = w & 0xFFFC
        if off & 0x8000:
            off -= 0x10000
        return off if w & 2 else a + off
    return None


def main():
    img = Image()
    starts = set()
    for line in open("generated/default/nbajam_register.cpp"):
        m = re.search(r"SetFunction\(0x([0-9A-Fa-f]+)", line)
        if m:
            starts.add(int(m.group(1), 16))
    for line in open("nbajam_functions.toml"):
        m = re.match(r'\s*"0x([0-9A-Fa-f]+)"', line)
        if m:
            starts.add(int(m.group(1), 16))
    sorted_starts = sorted(starts)
    text = next(s for s in img.sections if s[0] == ".text")
    t0, t1 = text[1], text[1] + text[2]

    def func_of(a):
        i = bisect.bisect_right(sorted_starts, a) - 1
        return sorted_starts[i] if i >= 0 else None

    def next_start(a):
        i = bisect.bisect_right(sorted_starts, a)
        return sorted_starts[i] if i < len(sorted_starts) else t1

    candidates = {}
    for name, va, size in img.sections:
        if name not in (".rdata", ".data"):
            continue
        ptrs = []
        for a in range(va, va + size - 3, 4):
            p = img.word(a)
            ptrs.append((a, p if t0 <= p < t1 and p % 4 == 0 else None))
        for i, (a, p) in enumerate(ptrs):
            if p is None or p in starts:
                continue
            f = func_of(p)
            if f is None:
                continue
            # Jump table: a neighbour in the same run of code pointers is inside the same function.
            jt = False
            for j in (i - 1, i + 1):
                if 0 <= j < len(ptrs) and ptrs[j][1] is not None and ptrs[j][1] not in starts \
                        and func_of(ptrs[j][1]) == f:
                    jt = True
            if jt or not is_terminator(img.word(p - 4)):
                continue
            # Crossing branches: code of f before p that branches to p or later (inside f).
            end = next_start(p)
            crossing = False
            for x in range(f, p, 4):
                t = branch_target(x, img.word(x))
                if t is not None and p <= t < end and (img.word(x) & 1) == 0:
                    crossing = True
                    break
            if crossing:
                continue
            candidates.setdefault(p, []).append(a)

    # Size: up to the next known start, candidate or .pdata start, without trailing padding.
    bounds = sorted(starts | set(candidates) | set(img.starts))
    for p in sorted(candidates):
        i = bisect.bisect_right(bounds, p)
        x = bounds[i] if i < len(bounds) else t1
        while x > p + 4 and img.word(x - 4) == 0:
            x -= 4
        refs = ", ".join(f"{r:08X}" for r in candidates[p][:3])
        print(f'"0x{p:08X}" = {{ size = 0x{x - p:X} }}  # in sub_{func_of(p):08X}; referenced from {refs}')
    print(f"# {len(candidates)} candidates", file=sys.stderr)


if __name__ == "__main__":
    main()
