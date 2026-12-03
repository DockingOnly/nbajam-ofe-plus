#!/usr/bin/env python3
"""Disassemble the dumped image (out/default.pe, from tools/xex_dump) and answer questions
about .pdata function ranges. Needs capstone (`pip install capstone`). VMX128 opcodes
show as `.long`: Capstone doesn't know them.

    python tools/ppc_dis.py 0x822AE5C8           # 32 instructions from there, with owner
    python tools/ppc_dis.py 0x822AE5C8 -n 64 -b 16
    python tools/ppc_dis.py --func 0x822AE5C8    # the whole .pdata function holding it
    python tools/ppc_dis.py --xref 0x82020D08    # code that builds this address (lis + addi,
                                                 # ori, or a load/store offset)
"""
import argparse
import bisect
import struct

BASE = 0x82000000


class Image:
    def __init__(self, path="out/default.pe"):
        self.d = open(path, "rb").read()
        pe = struct.unpack_from("<I", self.d, 0x3C)[0]
        nsec = struct.unpack_from("<H", self.d, pe + 6)[0]
        opt = struct.unpack_from("<H", self.d, pe + 20)[0]
        self.sections = []
        for i in range(nsec):
            name, vs, va = struct.unpack_from("<8sII", self.d, pe + 24 + opt + i * 40)
            self.sections.append((name.rstrip(b"\0").decode(), BASE + va, vs))
        exc_rva, exc_size = struct.unpack_from("<II", self.d, pe + 24 + 96 + 3 * 8)
        # Xbox 360 .pdata: BeginAddress, then prolog length (8 bits), function length in
        # words (22 bits), 32-bit flag, exception flag; big-endian.
        self.pdata = []
        for o in range(exc_rva, exc_rva + exc_size, 8):
            begin, w = struct.unpack_from(">II", self.d, o)
            if begin:
                self.pdata.append((begin, begin + ((w >> 8) & 0x3FFFFF) * 4))
        self.pdata.sort()
        self.starts = [p[0] for p in self.pdata]
        import capstone
        self.md = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_64 | capstone.CS_MODE_BIG_ENDIAN)

    def word(self, a):
        return struct.unpack_from(">I", self.d, a - BASE)[0]

    def text(self, a):
        w = self.d[a - BASE:a - BASE + 4]
        ins = list(self.md.disasm(w, a))
        return f"{ins[0].mnemonic} {ins[0].op_str}" if ins else f".long 0x{w.hex()}"

    def owner(self, a):
        """(start, end) of the .pdata function containing a, or None."""
        i = bisect.bisect_right(self.starts, a) - 1
        if i >= 0 and self.pdata[i][0] <= a < self.pdata[i][1]:
            return self.pdata[i]
        return None

    def neighbours(self, a):
        i = bisect.bisect_right(self.starts, a)
        prev = self.pdata[i - 1] if i > 0 else None
        nxt = self.pdata[i] if i < len(self.pdata) else None
        return prev, nxt


def xrefs(img, target, window=64):
    """Instructions that complete `target` from a preceding lis of the same register."""
    text = next(sec for sec in img.sections if sec[0] == ".text")
    start, end = text[1], text[1] + text[2]
    d, out = img.d, []
    for a in range(start, end, 4):
        w = struct.unpack_from(">I", d, a - BASE)[0]
        if w >> 26 != 15 or (w >> 16) & 31:
            continue  # not lis
        reg, hi = (w >> 21) & 31, (w & 0xFFFF) << 16
        for b in range(a + 4, min(a + 4 * window, end), 4):
            v = struct.unpack_from(">I", d, b - BASE)[0]
            op, rd, ra, imm = v >> 26, (v >> 21) & 31, (v >> 16) & 31, v & 0xFFFF
            simm = imm - 0x10000 if imm & 0x8000 else imm
            if op == 24 and rd == reg:  # ori rA, rS, uimm
                got = hi | imm
            elif op in (58, 62) and ra == reg:  # ld/std (DS form)
                got = (hi + (simm & ~3)) & 0xFFFFFFFF
            elif (op == 14 or 32 <= op <= 55) and ra == reg:
                got = (hi + simm) & 0xFFFFFFFF
            else:
                if rd == reg and op not in (36, 37, 38, 39, 44, 45, 47, 52, 53, 54, 55, 62):
                    break  # register overwritten
                continue
            if got == target:
                out.append(b)
            if op == 14 and rd == reg or 32 <= op <= 35 and rd == reg or op == 24 and ra == reg:
                break
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("addr", type=lambda s: int(s, 0))
    ap.add_argument("--xref", action="store_true", help="list code that builds addr")
    ap.add_argument("-n", type=int, default=32, help="instructions to show")
    ap.add_argument("-b", type=int, default=0, help="instructions to show before addr")
    ap.add_argument("--func", action="store_true", help="show the whole .pdata function")
    ap.add_argument("--image", default="out/default.pe")
    a = ap.parse_args()
    img = Image(a.image)
    if a.xref:
        for x in xrefs(img, a.addr):
            own = img.owner(x)
            print(f"{x:08X}  in {own[0]:08X}  {img.text(x)}" if own else f"{x:08X}  {img.text(x)}")
        return
    own = img.owner(a.addr)
    prev, nxt = img.neighbours(a.addr)
    fmt = lambda r: f"{r[0]:08X}-{r[1]:08X}" if r else "none"
    print(f"{a.addr:08X}: in .pdata function {fmt(own)}; previous {fmt(prev)}, next {fmt(nxt)}")
    if a.func and own:
        start, count = own[0], (own[1] - own[0]) // 4
    else:
        start, count = a.addr - a.b * 4, a.n + a.b
    starts = set(img.starts)
    for k in range(count):
        x = start + k * 4
        mark = ">" if x == a.addr else " "
        label = "  <- .pdata start" if x in starts else ""
        print(f"{mark} {x:08X}: {img.word(x):08X}  {img.text(x)}{label}")


if __name__ == "__main__":
    main()
