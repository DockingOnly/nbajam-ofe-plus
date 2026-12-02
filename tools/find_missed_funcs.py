#!/usr/bin/env python3
"""Find functions ReXGlue's analysis merged into the function before them: code pointers in
.rdata/.data that land inside a recompiled function instead of at a start. An indirect call
to such an address has no recompiled entry and crashes at run time.

Code pointers are words in .rdata/.data, and lis+addi/ori pairs in .text that build an address
in another function. A pointer counts as a candidate when
  - it isn't a known function start (generated/default/nbajam_register.cpp, + nbajam_functions.toml),
  - it isn't part of a jump table (a neighbouring pointer in the same run lands in the same function,
    and no pointer in the run is a known function start),
  - the instruction before it ends a function (blr, b, bctr, or zero padding),
  - no branch inside the containing function, before it, reaches it or beyond (crossing branches).

Prints TOML lines for nbajam_functions.toml. Each is sized up to the next .pdata start, candidate
or listed function, grown over its own forward branches (the analysis splits functions at branch
targets, so its starts are not bounds), without trailing padding. Review with tools/ppc_dis.py
before adding.

    python tools/find_missed_funcs.py            # new candidates
    python tools/find_missed_funcs.py --check    # listed functions whose size looks wrong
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


def listed_sizes():
    sizes = {}
    for line in open("nbajam_functions.toml"):
        m = re.match(r'\s*"0x([0-9A-Fa-f]+)"\s*=\s*\{\s*size\s*=\s*0x([0-9A-Fa-f]+)', line)
        if m:
            sizes[int(m.group(1), 16)] = int(m.group(2), 16)
    return sizes


def listed_starts():
    return listed_sizes().keys()


def main():
    check = "--check" in sys.argv[1:]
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

    def plausible_start(p, f):
        # The instruction before ends a function, and no branch in f before p reaches p or
        # beyond (inside f).
        if not is_terminator(img.word(p - 4)):
            return False
        end = next_start(p)
        for x in range(f, p, 4):
            t = branch_target(x, img.word(x))
            if t is not None and p <= t < end and (img.word(x) & 1) == 0:
                return False
        return True

    candidates = {}
    for name, va, size in img.sections:
        if name not in (".rdata", ".data"):
            continue
        ptrs = []
        for a in range(va, va + size - 3, 4):
            p = img.word(a)
            ptrs.append((a, p if t0 <= p < t1 and p % 4 == 0 else None))
        # Runs of consecutive code pointers. A run holding a known function start is a table of
        # functions (vtable, CRT initializer list), never a switch table.
        has_start = [False] * len(ptrs)
        i = 0
        while i < len(ptrs):
            if ptrs[i][1] is None:
                i += 1
                continue
            j = i
            while j < len(ptrs) and ptrs[j][1] is not None:
                j += 1
            any_start = any(ptrs[k][1] in starts for k in range(i, j))
            for k in range(i, j):
                has_start[k] = any_start
            i = j
        for i, (a, p) in enumerate(ptrs):
            if p is None or p in starts:
                continue
            f = func_of(p)
            if f is None:
                continue
            # Jump table: a neighbour in the same run of code pointers is inside the same
            # function, and the run holds no function start.
            jt = False
            for j in (i - 1, i + 1) if not has_start[i] else ():
                if 0 <= j < len(ptrs) and ptrs[j][1] is not None and ptrs[j][1] not in starts \
                        and func_of(ptrs[j][1]) == f:
                    jt = True
            if jt or not plausible_start(p, f):
                continue
            candidates.setdefault(p, []).append(a)

    # Pointers built in code: lis rD,hi followed by addi/ori rX,rD,lo within a few instructions
    # (callbacks passed to the allocator, thread starts, ...). A pointer into the function that
    # builds it is a switch table base or a label, not a function.
    for a in range(t0, t1 - 4, 4):
        w = img.word(a)
        if w >> 26 != 15 or (w >> 16) & 31:  # lis rD, hi  (addis rD, 0, hi)
            continue
        rd, hi = (w >> 21) & 31, (w & 0xFFFF) << 16
        for b in range(a + 4, min(a + 36, t1), 4):
            x = img.word(b)
            op, rx, ra, lo = x >> 26, (x >> 21) & 31, (x >> 16) & 31, x & 0xFFFF
            if op == 14 and ra == rd:  # addi
                p = (hi + (lo - 0x10000 if lo & 0x8000 else lo)) & 0xFFFFFFFF
            elif op == 24 and rx == rd:  # ori rA, rS, lo (rS is bits 21-25)
                p = hi | lo
            else:
                if rx == rd and op not in (36, 38, 44, 37, 39, 45, 47, 62):  # rD overwritten
                    break
                continue
            if t0 <= p < t1 and p % 4 == 0 and p not in starts:
                f = func_of(p)
                if f is not None and func_of(a) != f and plausible_start(p, f):
                    candidates.setdefault(p, []).append(a)
            break

    # Size: up to the next hard bound (a .pdata start, a candidate or a listed function), grown
    # over the function's own forward branches, but not past the bound. Starts that only the
    # analysis found are not bounds: it splits functions at branch targets (0x82482004 sat
    # inside 0x82481FF0), so a function may run over one.
    listed = set(listed_starts())
    hard = sorted(set(img.starts) | set(candidates) | listed)

    def size_of(p):
        i = bisect.bisect_right(hard, p)
        limit = hard[i] if i < len(hard) else t1
        i = bisect.bisect_right(sorted_starts, p)
        end = min(sorted_starts[i] if i < len(sorted_starts) else t1, limit)
        x = p
        while x < end:
            w = img.word(x)
            t = branch_target(x, w)
            if t is not None and (w & 1) == 0 and end <= t < limit:
                end = t + 4
            # A soft start reached by falling through (no terminator before it) is still ours.
            if x + 4 == end and end < limit and not is_terminator(w):
                end += 4
            x += 4
        # The last instruction must end the function; run on to the next terminator.
        while end < limit and not is_terminator(img.word(end - 4)):
            end += 4
        while end > p + 4 and img.word(end - 4) == 0:
            end -= 4
        return end - p

    if check:
        bad = 0
        for p, size in sorted(listed_sizes().items()):
            want = size_of(p)
            if want != size:
                bad += 1
                print(f'"0x{p:08X}" = {{ size = 0x{want:X} }}  # was 0x{size:X}')
        print(f"# {bad} listed functions sized differently", file=sys.stderr)
        return

    for p in sorted(candidates):
        refs = ", ".join(f"{r:08X}" for r in candidates[p][:3])
        print(f'"0x{p:08X}" = {{ size = 0x{size_of(p):X} }}  # in sub_{func_of(p):08X}; referenced from {refs}')
    print(f"# {len(candidates)} candidates", file=sys.stderr)


if __name__ == "__main__":
    main()
