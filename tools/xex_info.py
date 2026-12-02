#!/usr/bin/env python3
"""Print the headers of an Xbox 360 XEX2 executable: format, addresses, execution info,
linked XDK static libraries and imported kernel/XAM libraries. Standard library only.

    python tools/xex_info.py game/extracted/default.xex
"""
import struct
import sys

KEYS = {
    0x000002FF: "resource_info",
    0x000003FF: "file_format_info",
    0x00010001: "original_base_address",
    0x00010100: "entry_point",
    0x00010201: "image_base_address",
    0x000103FF: "import_libraries",
    0x00018002: "checksum_timestamp",
    0x000183FF: "original_pe_name",
    0x000200FF: "static_libraries",
    0x00020104: "tls_info",
    0x00020200: "default_stack_size",
    0x00020301: "default_filesystem_cache_size",
    0x00020401: "default_heap_size",
    0x00030000: "system_flags",
    0x00040006: "execution_info",
    0x00040201: "title_workspace_size",
    0x00040310: "game_ratings",
    0x00040404: "lan_key",
    0x000405FF: "xbox360_logo",
    0x000406FF: "multidisc_media_ids",
    0x000407FF: "alternate_title_ids",
    0x00040801: "additional_title_memory",
    0x00E10402: "exports_by_name",
}
ENCRYPTION = {0: "none", 1: "normal (AES)"}
COMPRESSION = {0: "none", 1: "basic", 2: "normal (LZX)", 3: "delta"}


def u32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def u16(b, o):
    return struct.unpack_from(">H", b, o)[0]


def main(path):
    d = open(path, "rb").read()
    if d[:4] != b"XEX2":
        sys.exit(f"not an XEX2 file: {d[:4]!r}")
    module_flags, pe_offset, _, sec_offset, count = struct.unpack_from(">5I", d, 4)
    print(f"module flags      {module_flags:#010x}")
    print(f"pe data offset    {pe_offset:#x}   file size {len(d):,}")
    print(f"image size        {u32(d, sec_offset + 4):#x}")
    print(f"load address      {u32(d, sec_offset + 0x110):#010x}")
    print(f"region            {u32(d, sec_offset + 0x178):#010x}")
    pages = u32(d, sec_offset + 0x180)
    print(f"page descriptors  {pages}")

    for i in range(count):
        key, value = struct.unpack_from(">II", d, 0x18 + i * 8)
        name = KEYS.get(key, f"{key:#010x}")
        size = key & 0xFF
        if size in (0, 1):
            print(f"{name:<30} {value:#010x}")
            continue
        o = value
        if name == "file_format_info":
            enc, comp = u16(d, o + 4), u16(d, o + 6)
            print(f"{name:<30} encryption={ENCRYPTION.get(enc, enc)} compression={COMPRESSION.get(comp, comp)}")
        elif name == "execution_info":
            media, ver, base, tid = struct.unpack_from(">4I", d, o)
            print(f"{name:<30} title {tid:08X} media {media:08X} version {ver:#x} base {base:#x}"
                  f" disc {d[o + 0x12]}/{d[o + 0x13]}")
        elif name == "original_pe_name":
            n = u32(d, o)
            print(f"{name:<30} {d[o + 4:o + n].split(b'\0')[0].decode()}")
        elif name == "static_libraries":
            n = u32(d, o)
            print(f"{name}:")
            for p in range(o + 4, o + n, 16):
                lib = d[p:p + 8].split(b"\0")[0].decode()
                maj, mnr, bld, qfe = struct.unpack_from(">4H", d, p + 8)
                print(f"    {lib:<10} {maj}.{mnr}.{bld}.{qfe & 0xFF}")
        elif name == "import_libraries":
            n, strsize, strcount = struct.unpack_from(">3I", d, o)
            names = d[o + 12:o + 12 + strsize].split(b"\0")
            names = [x.decode() for x in names if x][:strcount]
            p = o + 12 + strsize
            print(f"{name}:")
            while p < o + n:
                lib_size = u32(d, p)
                ver, ver_min = u32(d, p + 0x1C), u32(d, p + 0x20)
                name_idx, rec_count = u16(d, p + 0x24), u16(d, p + 0x26)
                v = lambda x: f"{x >> 28}.{(x >> 24) & 0xF}.{(x >> 8) & 0xFFFF}.{x & 0xFF}"
                print(f"    {names[name_idx]:<14} {v(ver)} (min {v(ver_min)})  {rec_count} records")
                p += lib_size
        elif name == "tls_info":
            slots, raw, rsize, dsize = struct.unpack_from(">4I", d, o)
            print(f"{name:<30} slots={slots} raw={raw:#x} raw_size={rsize:#x} data_size={dsize:#x}")
        else:
            print(f"{name:<30} @ {o:#x}")


if __name__ == "__main__":
    main(sys.argv[1])
