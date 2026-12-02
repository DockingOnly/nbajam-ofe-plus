#!/usr/bin/env python3
"""List or extract the files in an Xbox 360 STFS package (LIVE / PIRS / CON).

Block addressing follows Xenia's StfsContainerDevice (ported from the 3on3NHL-recomp
launcher's StfsPackage.cs). Standard library only.

    python tools/stfs_extract.py PACKAGE --info
    python tools/stfs_extract.py PACKAGE --list
    python tools/stfs_extract.py PACKAGE -o game/extracted
"""
import argparse
import os
import sys

BLOCK = 0x1000
PER_LEVEL = 0xAA
HEAD_SIZE = 0x971A


def u24le(b):
    return b[0] | (b[1] << 8) | (b[2] << 16)


def u24be(b):
    return (b[0] << 16) | (b[1] << 8) | b[2]


def be(b, off, n):
    return int.from_bytes(b[off:off + n], "big")


class Stfs:
    def __init__(self, path):
        self.f = open(path, "rb")
        head = self.f.read(HEAD_SIZE)
        self.magic = head[:4].decode("ascii", "replace")
        if self.magic not in ("LIVE", "PIRS", "CON "):
            raise ValueError(f"not an STFS package (magic {head[:4]!r})")
        header_size = be(head, 0x340, 4)
        self.content_type = be(head, 0x344, 4)
        self.content_size = be(head, 0x34C, 8)
        self.media_id = be(head, 0x354, 4)
        self.version = be(head, 0x358, 4)
        self.base_version = be(head, 0x35C, 4)
        self.title_id = be(head, 0x360, 4)
        self.display_name = head[0x411:0x491].decode("utf-16-be").split("\0")[0]
        self.title_name = head[0x1691:0x1711].decode("utf-16-be").split("\0")[0]
        vd = head[0x379:0x379 + 0x24]
        read_only = (vd[2] & 1) != 0
        self.table_blocks = int.from_bytes(vd[3:5], "little")
        self.table_start = u24le(vd[5:8])
        self.data_start = (header_size + 0xFFF) & ~0xFFF
        single = read_only or ((header_size + 0xFFF) & 0xB000) == 0xB000
        self.tables_per_hash = 1 if single else 2
        self.step0 = 0xAB if single else 0xAC

    def block_offset(self, index):
        block = index
        level_base = PER_LEVEL
        for _ in range(3):
            block += ((index + level_base) // level_base) * self.tables_per_hash
            if index < level_base:
                break
            level_base *= PER_LEVEL
        return self.data_start + block * BLOCK

    def hash_table_offset(self, index):
        if index < PER_LEVEL:
            block = 0
        else:
            block = (index // PER_LEVEL) * self.step0
            block += ((index // 0x70E4) + 1) * self.tables_per_hash
            if index >= 0x70E4:
                block += self.tables_per_hash
        return self.data_start + block * BLOCK

    def next_block(self, index):
        self.f.seek(self.hash_table_offset(index) + (index % PER_LEVEL) * 0x18 + 0x15)
        return u24be(self.f.read(3))

    def read_block(self, index):
        self.f.seek(self.block_offset(index))
        return self.f.read(BLOCK)

    def chain(self, start, count, contiguous):
        index = start
        for _ in range(count):
            yield index
            index = index + 1 if contiguous else self.next_block(index)

    def entries(self):
        raw = []
        for index in self.chain(self.table_start, self.table_blocks, False):
            block = self.read_block(index)
            for pos in range(0, BLOCK, 0x40):
                e = block[pos:pos + 0x40]
                flags = e[0x28]
                if flags & 0x3F == 0:
                    continue
                raw.append({
                    "name": e[:flags & 0x3F].decode("latin-1"),
                    "dir": bool(flags & 0x80),
                    "contig": bool(flags & 0x40),
                    "blocks": u24le(e[0x29:0x2C]),
                    "start": u24le(e[0x2F:0x32]),
                    "parent": int.from_bytes(e[0x32:0x34], "big", signed=True),
                    "size": be(e, 0x34, 4),
                })
        for idx, r in enumerate(raw):
            parts, i = [], idx
            while i != -1:
                parts.append(raw[i]["name"])
                i = raw[i]["parent"]
            r["path"] = "/".join(reversed(parts))
        return raw

    def extract(self, entry, dest):
        remaining = entry["size"]
        with open(dest, "wb") as out:
            for index in self.chain(entry["start"], entry["blocks"], entry["contig"]):
                if remaining <= 0:
                    break
                data = self.read_block(index)
                n = min(remaining, BLOCK)
                out.write(data[:n])
                remaining -= n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("package")
    ap.add_argument("-o", "--out", help="extract every file into this folder")
    ap.add_argument("--list", action="store_true", help="list files")
    ap.add_argument("--info", action="store_true", help="print the package header")
    a = ap.parse_args()

    p = Stfs(a.package)
    if a.info or not (a.list or a.out):
        print(f"magic         {p.magic}")
        print(f"title id      {p.title_id:08X}")
        print(f"name          {p.display_name}")
        print(f"content type  {p.content_type:08X}")
        print(f"media id      {p.media_id:08X}")
        print(f"version       {p.version:08X} (base {p.base_version:08X})")
        print(f"content size  {p.content_size:,} bytes")
    entries = p.entries()
    if a.list:
        for e in entries:
            print(f"{'<dir>' if e['dir'] else format(e['size'], ',d'):>14}  {e['path']}")
    if a.out:
        total = sum(e["size"] for e in entries if not e["dir"])
        done = 0
        for e in entries:
            dest = os.path.join(a.out, *e["path"].split("/"))
            if e["dir"]:
                os.makedirs(dest, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            p.extract(e, dest)
            done += e["size"]
            print(f"\r{done * 100 // max(total, 1):3d}%  {e['path'][:60]:<60}", end="", file=sys.stderr)
        print(f"\nextracted {sum(not e['dir'] for e in entries)} files, {total:,} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
