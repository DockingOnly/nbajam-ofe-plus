#!/usr/bin/env python3
"""Convert PS3 textures (EA's GTF and DDS) to Xbox 360 XPR2 textures, as the game's 360 build
stores them. Standard library only.

The 360 GPU (Xenos) reads textures tiled in 32x32-block tiles, with 16-bit (DXT) or 32-bit
(8888) byte swapping, and the mip levels after the base stored from the fetch constant's mip
address, the smallest packed together into one tile. The tiling and packing math is the SDK's
(src/graphics/pipeline/texture/util.cpp: GetTiledOffset2D, GetPackedMipOffset,
GetGuestTextureLayout), which is xenia's.

A PS3 GTF texture is a linear chain of mip levels in the same block formats (DXT blocks are
stored little-endian on both consoles; the 360 swaps them back when it reads), so converting is
re-laying out the same blocks. For a texture the mod didn't change, the result is byte-identical
to the 360 game's own file; tools/mod_import.py uses that to keep the base game's copy.

    python tools/xenos_tex.py info FILE        describe an XPR2, GTF or DDS texture
"""
import struct
import sys

# Our format names -> (Xenos format, block size in texels, bytes per block, endian, swizzle)
#   endian: 1 = 8in16 (DXT), 2 = 8in32 (8888)
XENOS = {
    "dxt1": (0x12, 4, 8, 1, 0xD10),
    "dxt3": (0x13, 4, 16, 1, 0xD10),
    "dxt5": (0x14, 4, 16, 1, 0xD10),
    "argb8": (0x06, 1, 4, 2, 0xC14),
}
XENOS_BY_FMT = {v[0]: k for k, v in XENOS.items()}

# GTF (CELL_GCM_TEXTURE_*) format byte, without the LN (0x20) / UN (0x40) flags.
GTF_FORMATS = {0x86: "dxt1", 0x87: "dxt3", 0x88: "dxt5", 0x85: "argb8"}
DDS_FOURCC = {b"DXT1": "dxt1", b"DXT3": "dxt3", b"DXT5": "dxt5"}

TILE = 32          # tile size in blocks
SUBRES_ALIGN = 4096


class Texture:
    """A 2D texture as a list of mip levels, each level's blocks in row-major order, with
    blocks in the canonical (little-endian, PC) byte order."""

    def __init__(self, fmt, width, height, levels):
        self.fmt = fmt
        self.width = width
        self.height = height
        self.levels = levels

    @property
    def block(self):
        return XENOS[self.fmt][1]

    @property
    def bpb(self):
        return XENOS[self.fmt][2]

    def level_blocks(self, level):
        b = self.block
        w = max(1, self.width >> level)
        h = max(1, self.height >> level)
        return (w + b - 1) // b, (h + b - 1) // b

    def level_size(self, level):
        wb, hb = self.level_blocks(level)
        return wb * hb * self.bpb


def log2_ceil(v):
    return (v - 1).bit_length() if v > 1 else 0


def next_pow2(v):
    return 1 << log2_ceil(v)


def align(v, a):
    return (v + a - 1) // a * a


# ---------------------------------------------------------------- reading PS3 / PC textures

def read_gtf(data):
    """EA's PS3 texture: a CellGtf header (big-endian) over the linear mip chain."""
    ver, size, num = struct.unpack_from(">III", data, 0)
    if num != 1:
        raise ValueError("GTF with %d textures" % num)
    _tid, off, tsize = struct.unpack_from(">III", data, 12)
    fmt_b, mips, dim, cube, _remap, w, h, depth, _loc, _pad, pitch, _o = struct.unpack_from(
        ">BBBBIHHHBBII", data, 24)
    if dim != 2 or cube or depth != 1:
        raise ValueError("GTF dimension %d cube %d depth %d not supported" % (dim, cube, depth))
    linear = bool(fmt_b & 0x20)
    fmt = GTF_FORMATS.get(fmt_b & ~0x60)
    if fmt is None:
        raise ValueError("GTF format 0x%02x not supported" % fmt_b)
    tex = Texture(fmt, w, h, [])
    pos = off
    for level in range(mips):
        wb, hb = tex.level_blocks(level)
        row = wb * tex.bpb
        if fmt == "argb8":
            # Uncompressed: linear (LN) rows are `pitch` bytes apart at every level; a swizzled
            # (non-LN) texture would need deswizzling, which we haven't met.
            if not linear:
                raise ValueError("swizzled GTF argb8 not supported")
            p = pitch or row
            lvl = b"".join(data[pos + y * p:pos + y * p + row] for y in range(hb))
            # PS3 stores A,R,G,B bytes (big-endian 0xAARRGGBB); canonical (PC) order is B,G,R,A.
            lvl = bytes(_swap32(lvl))
            pos += p * hb
        else:
            lvl = data[pos:pos + row * hb]
            pos += row * hb
        if len(lvl) != row * hb:
            raise ValueError("GTF data short at level %d" % level)
        tex.levels.append(lvl)
    return tex


def read_dds(data):
    if data[:4] != b"DDS ":
        raise ValueError("not a DDS file")
    (size, flags, h, w, pitch, depth, mips) = struct.unpack_from("<7I", data, 4)
    pf_flags, fourcc, bits, rmask, gmask, bmask, amask = struct.unpack_from("<I4s5I", data, 0x50)
    if pf_flags & 4:
        fmt = DDS_FOURCC.get(fourcc)
        if fmt is None:
            raise ValueError("DDS fourcc %r not supported" % fourcc)
    elif bits == 32 and (rmask, gmask, bmask, amask) == (0xFF0000, 0xFF00, 0xFF, 0xFF000000):
        fmt = "argb8"
    else:
        raise ValueError("DDS pixel format not supported (flags %x bits %d)" % (pf_flags, bits))
    tex = Texture(fmt, w, h, [])
    pos = 4 + size
    for level in range(max(1, mips)):
        n = tex.level_size(level)
        tex.levels.append(data[pos:pos + n])
        if len(tex.levels[-1]) != n:
            raise ValueError("DDS data short at level %d" % level)
        pos += n
    return tex


def read_ps3(data):
    if data[:4] == b"DDS ":
        return read_dds(data)
    return read_gtf(data)


def _swap16(b):
    a = bytearray(b)
    a[0::2], a[1::2] = b[1::2], b[0::2]
    return a


def _swap32(b):
    a = bytearray(b)
    a[0::4], a[1::4], a[2::4], a[3::4] = b[3::4], b[2::4], b[1::4], b[0::4]
    return a


# ---------------------------------------------------------------- decoding (for comparisons)

def _rgb565(c):
    r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def _color_block(blk, out, stride, ox, oy, dxt1):
    c0, c1, idx = struct.unpack_from("<HHI", blk, 0)
    p0, p1 = _rgb565(c0), _rgb565(c1)
    if c0 > c1 or not dxt1:
        p2 = tuple((2 * a + b) // 3 for a, b in zip(p0, p1))
        p3 = tuple((a + 2 * b) // 3 for a, b in zip(p0, p1))
        pal = (p0 + (255,), p1 + (255,), p2 + (255,), p3 + (255,))
    else:
        p2 = tuple((a + b) // 2 for a, b in zip(p0, p1))
        pal = (p0 + (255,), p1 + (255,), p2 + (255,), (0, 0, 0, 0))
    for i in range(16):
        px = pal[(idx >> (2 * i)) & 3]
        o = ((oy + i // 4) * stride + ox + i % 4) * 4
        out[o:o + 4] = bytes(px)


def _alpha5(blk, out, stride, ox, oy):
    a0, a1 = blk[0], blk[1]
    bits = int.from_bytes(blk[2:8], "little")
    if a0 > a1:
        pal = [a0, a1] + [((6 - i) * a0 + (1 + i) * a1) // 7 for i in range(6)]
    else:
        pal = [a0, a1] + [((4 - i) * a0 + (1 + i) * a1) // 5 for i in range(4)] + [0, 255]
    for i in range(16):
        out[((oy + i // 4) * stride + ox + i % 4) * 4 + 3] = pal[(bits >> (3 * i)) & 7]


def decode_rgba(tex, level=0):
    """RGBA8 pixels of one level (padded to whole blocks): (bytes, width, height)."""
    wb, hb = tex.level_blocks(level)
    data = tex.levels[level]
    if tex.fmt == "argb8":
        w, h = wb, hb
        out = bytearray(len(data))
        out[0::4], out[1::4], out[2::4], out[3::4] = data[2::4], data[1::4], data[0::4], data[3::4]
        return bytes(out), w, h
    w, h = wb * 4, hb * 4
    out = bytearray(w * h * 4)
    bpb = tex.bpb
    for by in range(hb):
        for bx in range(wb):
            blk = data[(by * wb + bx) * bpb:(by * wb + bx + 1) * bpb]
            if tex.fmt == "dxt1":
                _color_block(blk, out, w, bx * 4, by * 4, True)
            else:
                _color_block(blk[8:], out, w, bx * 4, by * 4, False)
                if tex.fmt == "dxt5":
                    _alpha5(blk[:8], out, w, bx * 4, by * 4)
                else:
                    a = int.from_bytes(blk[:8], "little")
                    for i in range(16):
                        out[((by * 4 + i // 4) * w + bx * 4 + i % 4) * 4 + 3] = ((a >> (4 * i)) & 15) * 17
    return bytes(out), w, h


def crop(tex, width, height):
    """The top-left width x height of a single-level texture, cut on block boundaries."""
    b = tex.block
    if width % b or height % b or width > tex.width or height > tex.height:
        raise ValueError("can't crop %dx%d to %dx%d" % (tex.width, tex.height, width, height))
    wb, _hb = tex.level_blocks(0)
    row = (width // b) * tex.bpb
    src = tex.levels[0]
    lvl = b"".join(src[y * wb * tex.bpb:y * wb * tex.bpb + row] for y in range(height // b))
    return Texture(tex.fmt, width, height, [lvl])


def compare(a, b):
    """How different two textures' base levels look: (share of pixels off by more than 48 in
    some channel, largest difference), or None when their sizes differ."""
    if (a.width, a.height) != (b.width, b.height) or a.fmt is None or b.fmt is None:
        return None
    pa, _w, _h = decode_rgba(a)
    pb, _w, _h = decode_rgba(b)
    big = worst = 0
    for i in range(0, len(pa), 4):
        d = max(abs(pa[i] - pb[i]), abs(pa[i + 1] - pb[i + 1]), abs(pa[i + 2] - pb[i + 2]),
                abs(pa[i + 3] - pb[i + 3]))
        if d > 48:
            big += 1
        if d > worst:
            worst = d
    return big / max(1, len(pa) // 4), worst


def looks_same(a, b):
    """True when b is a re-compression of a: EA's PS3 front-end art was compressed separately
    from the 360's, so unchanged images differ slightly. Measured over the three published mods:
    unchanged images never had more than 0.3% of pixels off by over 48, or any pixel off by
    more than 64; edited ones had at least 0.8% and a difference near 255."""
    if a.levels == b.levels and (a.width, a.height) == (b.width, b.height):
        return True
    c = compare(a, b)
    return c is not None and c[0] <= 0.004 and c[1] <= 96


# ---------------------------------------------------------------- Xenos layout

def tiled_offset_2d(x, y, pitch, log2_bpb):
    """Byte offset of block (x, y) in a tiled surface `pitch` blocks wide (SDK GetTiledOffset2D)."""
    pitch = align(pitch, TILE)
    macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (log2_bpb + 7)
    micro = ((x & 7) + ((y & 0xE) << 2)) << log2_bpb
    offset = macro + ((micro & ~0xF) << 1) + (micro & 0xF) + ((y & 1) << 4)
    return (((offset & ~0x1FF) << 3) + ((y & 16) << 7) + ((offset & 0x1C0) << 2)
            + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (offset & 0x3F))


_offset_cache = {}


def _offsets(wb, hb, x0, y0, pitch, log2_bpb):
    key = (wb, hb, x0, y0, pitch, log2_bpb)
    t = _offset_cache.get(key)
    if t is None:
        t = [tiled_offset_2d(x0 + x, y0 + y, pitch, log2_bpb) for y in range(hb) for x in range(wb)]
        if len(_offset_cache) > 256:
            _offset_cache.clear()
        _offset_cache[key] = t
    return t


def packed_mip_level(width, height):
    s = log2_ceil(min(width, height))
    return s - 4 if s > 4 else 0


def packed_mip_offset(width, height, level, block):
    """Block offset of `level` inside the packed mip tail (SDK GetPackedMipOffset), or None."""
    lw, lh = log2_ceil(width), log2_ceil(height)
    ls = min(lw, lh)
    if ls > 4 + level:
        return None
    base = ls - 4 if ls > 4 else 0
    pm = level - base
    if pm < 3:
        if lw > lh:
            x, y = 0, 16 >> pm
        else:
            x, y = 16 >> pm, 0
    else:
        if lw > lh:
            x, y = (1 << (lw - base)) >> (pm - 2), 0
        else:
            x, y = 0, (1 << (lh - base)) >> (pm - 2)
    return x // block, y // block


def layout(tex, packed=True):
    """Where each level goes: (base_size, mips_size, [(region, region_offset, pitch_blocks,
    x_blocks, y_blocks)]) with region 0 = base, 1 = mips."""
    block, bpb = tex.block, tex.bpb
    max_level = len(tex.levels) - 1
    plevel = packed_mip_level(tex.width, tex.height) if packed else 1 << 30
    # Base: pitch from the texture width, rows tile-aligned.
    base_pitch = align(align(tex.width, block) // block, TILE)
    base_rows = align(align(tex.height, block) // block, TILE)
    base_size = align(base_pitch * base_rows * bpb, SUBRES_ALIGN)
    places = []
    mip_off = {}
    mip_pitch = {}
    pos = 0
    if plevel == 0:
        # The whole chain fits one packed tail: EA's tool stores just that tail at the base,
        # every level at its packed offset, with no separate mips (mip address 0).
        for level in range(max_level + 1):
            x, y = packed_mip_offset(tex.width, tex.height, level, block)
            places.append((0, 0, base_pitch, x, y))
        return base_size, 0, places
    # Mips: levels 1 .. packed level, each in its own tile-aligned slot.
    for level in range(1, min(max_level, plevel) + 1):
        pw = max(next_pow2(tex.width) >> level, 1)
        ph = max(next_pow2(tex.height) >> level, 1)
        pitch = align(align(pw, block) // block, TILE)
        rows = align(align(ph, block) // block, TILE)
        mip_off[level] = pos
        mip_pitch[level] = pitch
        pos += align(pitch * rows * bpb, SUBRES_ALIGN)
    mips_size = pos
    for level in range(max_level + 1):
        if level == 0:
            region, off, pitch = 0, 0, base_pitch
        else:
            lv = min(level, plevel)
            region, off, pitch = 1, mip_off[lv], mip_pitch[lv]
        xy = packed_mip_offset(tex.width, tex.height, level, block) if level >= plevel else None
        x, y = xy if xy else (0, 0)
        places.append((region, off, pitch, x, y))
    return base_size, mips_size, places


def tile(tex, packed=True):
    """Lay the texture out as the 360 stores it: returns (data, base_size, mips_size)."""
    base_size, mips_size, places = layout(tex, packed)
    out = bytearray(base_size + mips_size)
    bpb = tex.bpb
    log2_bpb = bpb.bit_length() - 1
    endian = XENOS[tex.fmt][3]
    for level, (region, off, pitch, x0, y0) in enumerate(places):
        wb, hb = tex.level_blocks(level)
        src = tex.levels[level]
        src = _swap16(src) if endian == 1 else _swap32(src) if endian == 2 else src
        start = (0 if region == 0 else base_size) + off
        offs = _offsets(wb, hb, x0, y0, pitch, log2_bpb)
        mv = memoryview(src)
        for i, o in enumerate(offs):
            d = start + o
            out[d:d + bpb] = mv[i * bpb:(i + 1) * bpb]
    return bytes(out), base_size, mips_size


def read_xpr2(data):
    """Decode a 360 texture back to a Texture (every level, canonical block order)."""
    x = Xpr2(data)
    if x.fmt is None or not x.tiled:
        raise ValueError("XPR2 format 0x%x tiled=%d not supported" % (x.xformat, x.tiled))
    levels = [b""] * (x.max_level + 1)
    tex = Texture(x.fmt, x.width, x.height, levels)
    base_size, _mips_size, places = layout(tex, x.packed)
    body = data[x.data_start:]
    mip_base = x.mip_address
    bpb = tex.bpb
    log2_bpb = bpb.bit_length() - 1
    endian = XENOS[x.fmt][3]
    for level, (region, off, pitch, x0, y0) in enumerate(places):
        if level == 0:
            pitch = align(x.pitch // tex.block, TILE)
        wb, hb = tex.level_blocks(level)
        start = (0 if region == 0 else mip_base) + off
        offs = _offsets(wb, hb, x0, y0, pitch, log2_bpb)
        out = bytearray(wb * hb * bpb)
        for i, o in enumerate(offs):
            out[i * bpb:(i + 1) * bpb] = body[start + o:start + o + bpb]
        levels[level] = bytes(_swap16(out) if endian == 1 else _swap32(out) if endian == 2 else out)
    return tex


def same_texture(a, b):
    return (a.fmt, a.width, a.height, a.levels) == (b.fmt, b.width, b.height, b.levels)


# ---------------------------------------------------------------- XPR2

class Xpr2:
    """One-texture XPR2 resource: header fields kept so a texture can be rebuilt like it."""

    def __init__(self, data):
        if data[:4] != b"XPR2":
            raise ValueError("not XPR2")
        self.hsz, self.dsz, n = struct.unpack_from(">III", data, 4)
        if n != 1:
            raise ValueError("XPR2 with %d resources" % n)
        self.rtype, self.ro, self.rs, self.rn = struct.unpack_from(">4sIII", data, 16)
        self.name = data[12 + self.rn:12 + self.ro].split(b"\0")[0]
        hdr = data[12 + self.ro:12 + self.ro + self.rs]
        self.d3d = struct.unpack_from(">7I", hdr, 0)
        self.fetch = list(struct.unpack_from(">6I", hdr, 0x1C))
        self.raw = data
        f = self.fetch
        self.tiled = bool(f[0] >> 31)
        self.pitch = ((f[0] >> 22) & 0x1FF) * 32
        self.xformat = f[1] & 0x3F
        self.fmt = XENOS_BY_FMT.get(self.xformat)
        self.width = (f[2] & 0x1FFF) + 1
        self.height = ((f[2] >> 13) & 0x1FFF) + 1
        self.max_level = (f[4] >> 6) & 0xF
        self.packed = bool(f[5] & 0x800)
        self.mip_address = (f[5] >> 12) << 12
        self.data_start = 12 + self.hsz

    @property
    def fe_style(self):
        """Front-end textures were written by a different tool: "strName", no header padding,
        data size counting the header, and the file padded to 2 KB."""
        return self.hsz == self.ro + self.rs


def build_xpr2(tex, like=None, name=b"", fe_style=False):
    """An XPR2 for `tex`. `like` (an Xpr2) supplies the name, the style and the fetch bits we
    don't derive (filters, clamps, signs); without it, the base game's usual values are used."""
    if like is not None:
        name, fe_style = like.name, like.fe_style
    xfmt, block, bpb, endian, swizzle = XENOS[tex.fmt]
    max_level = len(tex.levels) - 1
    packed = max_level > 0 or (like is not None and like.packed)
    data, base_size, mips_size = tile(tex, packed)
    pitch_blocks = align(align(tex.width, block) // block, TILE)
    pitch_texels = pitch_blocks * block
    f = list(like.fetch) if like is not None else [0x2, 0, 0, swizzle, 0, 0x8 | (1 << 9)]
    f[0] = (f[0] & 0x003FFFFF) | ((pitch_texels // 32) << 22) | (1 << 31)
    f[1] = (f[1] & ~0xFF & ~0xFFFFF000) | xfmt | (endian << 6)
    f[2] = (tex.width - 1) | ((tex.height - 1) << 13)
    if like is None or like.fmt != tex.fmt:
        f[3] = (f[3] & ~0x1FFE) | (swizzle & 0x1FFE)
    f[4] = (f[4] & ~0x3FC) | (max_level << 6)
    mip_addr = base_size if mips_size else 0
    f[5] = (f[5] & 0x7FF) | (0x800 if packed else 0) | mip_addr
    if like is None:
        f[5] |= 0x8 if max_level > 0 else 0   # tri_clamp, as the base game's mipped textures
    if fe_style:
        name = name or b"strName"
    ro = 0x18 + len(name) + 1
    ro = align(ro, 16) if not fe_style else align(ro, 8)
    rs = 0x34
    hsz = ro + rs if fe_style else ro + rs + 12
    d3d = (3, 1, 0, 0, 0, 0xFFFF0000, 0xFFFF0000)
    hdr = bytearray()
    hdr += b"XPR2"
    dsz = len(data) + (12 + hsz if fe_style else 0)
    hdr += struct.pack(">III", hsz, dsz, 1)
    hdr += struct.pack(">4sIII", b"TX2D", ro, rs, 0x18)
    hdr += bytes(12 + 0x18 - len(hdr))
    hdr += name + b"\0"
    hdr += bytes(12 + ro - len(hdr))
    hdr += struct.pack(">7I", *d3d)
    hdr += struct.pack(">6I", *f)
    hdr += bytes(12 + hsz - len(hdr))
    out = bytes(hdr) + data
    if fe_style:
        out += bytes(align(len(out), 2048) - len(out))
    return out


def describe(data):
    if data[:4] == b"XPR2":
        x = Xpr2(data)
        return ("XPR2 %s %dx%d tiled=%d max_level=%d packed=%d mip_addr=0x%x hsz=0x%x dsz=0x%x "
                "len=0x%x name=%r fetch=%s" % (x.fmt or hex(x.xformat), x.width, x.height,
                                              x.tiled, x.max_level, x.packed, x.mip_address,
                                              x.hsz, x.dsz, len(data), x.name,
                                              " ".join("%08x" % v for v in x.fetch)))
    t = read_ps3(data)
    return "%s %s %dx%d levels=%d" % ("DDS" if data[:4] == b"DDS " else "GTF", t.fmt, t.width,
                                      t.height, len(t.levels))


def main():
    if len(sys.argv) != 3 or sys.argv[1] != "info":
        print(__doc__)
        return 2
    with open(sys.argv[2], "rb") as f:
        print(describe(f.read()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
