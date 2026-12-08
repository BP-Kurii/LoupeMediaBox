#!/usr/bin/env python3
"""Generates the decoder test fixtures in tests/data (Python standard library only).

The generated files are committed. Run this again only when changing the
fixtures:  python3 tests/data/generate_fixtures.py

For every image fixture there is a `<name>.rgba` file with the expected
decoded pixels (straight 8-bit RGBA, row by row) and a line
`<name> <width> <height>` in the folder's manifest.txt.
The expected values are computed here, independently of the C++ decoders.
"""
import os
import random
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def sample(x, y, c, maxv):
    return (x * 37 + y * 91 + c * 53 + x * y * 7 + 11) % (maxv + 1)


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


class Manifest:
    def __init__(self, folder):
        self.folder = folder
        self.lines = []
        os.makedirs(folder, exist_ok=True)

    def add(self, name, ext, data, w, h, rgba):
        assert len(rgba) == w * h * 4, name
        write(os.path.join(self.folder, name + ext), data)
        write(os.path.join(self.folder, name + ".rgba"), bytes(rgba))
        self.lines.append(f"{name}{ext} {w} {h}")

    def save(self):
        write(os.path.join(self.folder, "manifest.txt"), ("\n".join(self.lines) + "\n").encode())


# --------------------------------------------------------------------------- PNG

CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}
ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def chunk(t, data):
    return struct.pack(">I", len(data)) + t + data + struct.pack(">I", zlib.crc32(t + data) & 0xFFFFFFFF)


def pack(samples, bd):
    if bd == 8:
        return bytes(samples)
    if bd == 16:
        return b"".join(struct.pack(">H", s) for s in samples)
    out, acc, nbits = bytearray(), 0, 0
    for s in samples:
        acc = (acc << bd) | s
        nbits += bd
        if nbits == 8:
            out.append(acc)
            acc, nbits = 0, 0
    if nbits:
        out.append(acc << (8 - nbits))
    return bytes(out)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filter_row(ftype, raw, prev, bpp):
    out = bytearray([ftype])
    for i in range(len(raw)):
        a = raw[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        v = [raw[i], raw[i] - a, raw[i] - b, raw[i] - ((a + b) >> 1), raw[i] - paeth(a, b, c)][ftype]
        out.append(v & 0xFF)
    return bytes(out)


def scanlines(pixels, w, h, ct, bd, interlace, filter_seed):
    ch = CHANNELS[ct]
    bpp = max(1, ch * bd // 8)
    out = bytearray()
    n = filter_seed
    for xs, ys, dx, dy in (ADAM7 if interlace else [(0, 0, 1, 1)]):
        pw = (w - xs + dx - 1) // dx if w > xs else 0
        ph = (h - ys + dy - 1) // dy if h > ys else 0
        if pw == 0 or ph == 0:
            continue
        prev = bytes(len(pack([0] * (pw * ch), bd)))
        for py in range(ph):
            y = ys + py * dy
            row = []
            for px in range(pw):
                row.extend(pixels[y][xs + px * dx])
            raw = pack(row, bd)
            out += filter_row(n % 5, raw, prev, bpp)
            n += 1
            prev = raw
    return bytes(out)


def to8(v, bd):
    return {1: v * 255, 2: v * 85, 4: v * 17, 8: v, 16: (v * 255 + 32767) // 65535}[bd]


def make_palette(n):
    return [((i * 53) % 256, (i * 101 + 7) % 256, (i * 29 + 200) % 256) for i in range(n)]


def png_fixture(m, name, w, h, ct, bd, interlace=False, trns=None, level=6, split=None, filter_seed=0,
                palette_size=None):
    maxv = (1 << bd) - 1
    ch = CHANNELS[ct]
    plte = None
    if ct == 3:
        plte = make_palette(palette_size or (1 << bd))
        pixels = [[(sample(x, y, 0, len(plte) - 1),) for x in range(w)] for y in range(h)]
    else:
        pixels = [[tuple(sample(x, y, c, maxv) for c in range(ch)) for x in range(w)] for y in range(h)]

    if trns == "key":  # make the color of pixel (0, 0) transparent
        trns = pixels[0][0][0] if ct == 0 else pixels[0][0]

    rgba = bytearray()
    for y in range(h):
        for x in range(w):
            s = pixels[y][x]
            if ct == 0:
                v = to8(s[0], bd)
                rgba += bytes([v, v, v, 0 if trns is not None and s[0] == trns else 255])
            elif ct == 2:
                rgba += bytes([to8(s[0], bd), to8(s[1], bd), to8(s[2], bd), 0 if trns is not None and tuple(s) == trns else 255])
            elif ct == 3:
                r, g, b = plte[s[0]]
                a = trns[s[0]] if trns is not None and s[0] < len(trns) else 255
                rgba += bytes([r, g, b, a])
            elif ct == 4:
                v = to8(s[0], bd)
                rgba += bytes([v, v, v, to8(s[1], bd)])
            else:
                rgba += bytes(to8(v, bd) for v in s)

    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, bd, ct, 0, 0, 1 if interlace else 0))
    data += chunk(b"tEXt", b"Comment\x00LoupeMediaBox test fixture")  # ancillary chunk, must be skipped
    if plte:
        data += chunk(b"PLTE", b"".join(bytes(c) for c in plte))
    if trns is not None:
        if ct == 3:
            data += chunk(b"tRNS", bytes(trns))
        elif ct == 0:
            data += chunk(b"tRNS", struct.pack(">H", trns))
        else:
            data += chunk(b"tRNS", struct.pack(">HHH", *trns))
    z = zlib.compress(scanlines(pixels, w, h, ct, bd, interlace, filter_seed), level)
    parts = [z[i:i + split] for i in range(0, len(z), split)] if split else [z]
    for part in parts:
        data += chunk(b"IDAT", part)
    data += chunk(b"IEND", b"")
    m.add(name, ".png", data, w, h, rgba)
    return data


def generate_png():
    m = Manifest(os.path.join(HERE, "png"))
    W, H = 13, 11
    for ct, bd in [(0, 1), (0, 2), (0, 4), (0, 8), (0, 16), (2, 8), (2, 16), (3, 1), (3, 2), (3, 4), (3, 8),
                   (4, 8), (4, 16), (6, 8), (6, 16)]:
        kind = {0: "gray", 2: "rgb", 3: "pal", 4: "graya", 6: "rgba"}[ct]
        png_fixture(m, f"{kind}{bd}", W, H, ct, bd, filter_seed=bd)
        png_fixture(m, f"{kind}{bd}_interlaced", W, H, ct, bd, interlace=True, filter_seed=bd + 1)

    png_fixture(m, "gray2_trns", W, H, 0, 2, trns="key")
    png_fixture(m, "gray8_trns", W, H, 0, 8, trns="key")
    png_fixture(m, "gray16_trns", W, H, 0, 16, trns="key")
    png_fixture(m, "rgb8_trns", W, H, 2, 8, trns="key")
    png_fixture(m, "rgb16_trns", W, H, 2, 16, trns="key")
    png_fixture(m, "pal2_trns", W, H, 3, 2, trns=[0, 128, 255])
    png_fixture(m, "pal8_trns", W, H, 3, 8, trns=[(i * 7) % 256 for i in range(150)], palette_size=200)

    png_fixture(m, "rgba8_level0", W, H, 6, 8, level=0)
    png_fixture(m, "rgba8_level1", W, H, 6, 8, level=1)
    png_fixture(m, "rgba8_level9", W, H, 6, 8, level=9)
    png_fixture(m, "rgb8_split_idat", W, H, 2, 8, split=7)
    png_fixture(m, "rgba8_1x1", 1, 1, 6, 8)
    png_fixture(m, "rgba8_1x1_interlaced", 1, 1, 6, 8, interlace=True)
    png_fixture(m, "gray4_3x2_interlaced", 3, 2, 0, 4, interlace=True)
    png_fixture(m, "gray1_37x5", 37, 5, 0, 1)
    good = png_fixture(m, "rgba8_128x96", 128, 96, 6, 8, filter_seed=3)
    m.save()

    bad = os.path.join(HERE, "png_bad")
    os.makedirs(bad, exist_ok=True)
    idat = good.index(b"IDAT")
    corrupt = bytearray(good)
    corrupt[idat + 10] ^= 0xFF  # inside the IDAT data, CRC now wrong
    write(os.path.join(bad, "crc_error.png"), bytes(corrupt))
    write(os.path.join(bad, "truncated.png"), good[: len(good) // 2])
    write(os.path.join(bad, "only_signature.png"), good[:8])
    write(os.path.join(bad, "not_an_image.png"), b"this is not an image\n")


# --------------------------------------------------------------------------- BMP

def bmp_file(w, h, bpp, rows, palette=None, compression=0, masks=None, header="v3", top_down=False,
             pixel_data=None, clr_used=0, palette_entry=4):
    """rows: top-down list of unpadded row bytes (ignored when pixel_data is given)."""
    if pixel_data is None:
        stride = ((w * bpp + 31) // 32) * 4
        stored = rows if top_down else rows[::-1]
        pixel_data = b"".join(r + bytes(stride - len(r)) for r in stored)
    hh = -h if top_down else h
    if header == "core":
        dib = struct.pack("<IHHHH", 12, w, h, 1, bpp)
    else:
        dib = struct.pack("<IiiHHIIiiII", 40, w, hh, 1, bpp, compression, len(pixel_data), 2835, 2835, clr_used, 0)
        if header in ("v4", "v5"):
            r, g, b, a = (masks or (0, 0, 0, 0)) + (0,) * (4 - len(masks or ()))
            dib += struct.pack("<IIII", r, g, b, a) + struct.pack("<I", 0x73524742) + bytes(36) + bytes(12)
            if header == "v5":
                dib += struct.pack("<IIII", 4, 0, 0, 0)
            dib = struct.pack("<I", len(dib)) + dib[4:]
        elif masks:
            dib += b"".join(struct.pack("<I", x) for x in masks)
    pal = b""
    if palette:
        pal = b"".join(bytes([b, g, r] + ([0] if palette_entry == 4 else [])) for r, g, b in palette)
    offset = 14 + len(dib) + len(pal)
    return b"BM" + struct.pack("<IHHI", offset + len(pixel_data), 0, 0, offset) + dib + pal + pixel_data


def pack_indices(indices, bpp):
    return pack(indices, bpp) if bpp < 8 else bytes(indices)


def rle_encode(rows_indices, bpp, w, delta=None, end_after=None):
    """rows_indices: bottom-up rows. delta = (row, x, dx): jump inside that row.
    end_after: stop with end-of-bitmap after that many rows."""
    out = bytearray()

    def literal(vals):
        if len(vals) < 3:
            for v in vals:
                out.extend([1, v if bpp == 8 else (v << 4)])
            return
        out.extend([0, len(vals)])
        data = bytes(vals) if bpp == 8 else pack(vals, 4)
        out.extend(data)
        if len(data) % 2:
            out.append(0)

    def encode(vals):
        i = 0
        lit = []
        while i < len(vals):
            j = i
            while j < len(vals) and vals[j] == vals[i] and j - i < 255:
                j += 1
            if j - i >= 3:
                literal(lit)
                lit = []
                v = vals[i]
                out.extend([j - i, v if bpp == 8 else (v << 4) | v])
                i = j
            else:
                lit.append(vals[i])
                i += 1
                if len(lit) == 255:
                    literal(lit)
                    lit = []
        literal(lit)

    for r, row in enumerate(rows_indices):
        if end_after is not None and r == end_after:
            out.extend([0, 1])
            return bytes(out)
        if delta and delta[0] == r:
            _, x, dx = delta
            encode(row[:x])
            out.extend([0, 2, dx, 0])
            encode(row[x + dx:])
        else:
            encode(row)
        out.extend([0, 0])
    out.extend([0, 1])
    return bytes(out)


def generate_bmp():
    m = Manifest(os.path.join(HERE, "bmp"))
    W, H = 13, 11

    def rgb(x, y):
        return sample(x, y, 0, 255), sample(x, y, 1, 255), sample(x, y, 2, 255)

    def alpha(x, y):
        return sample(x, y, 3, 255)

    def expect(fn):
        out = bytearray()
        for y in range(H):
            for x in range(W):
                out += bytes(fn(x, y))
        return out

    # 24 bit, bottom-up and top-down, plus the OS/2 core header
    rows = [b"".join(bytes(rgb(x, y)[::-1]) for x in range(W)) for y in range(H)]
    exp = expect(lambda x, y: rgb(x, y) + (255,))
    m.add("rgb24", ".bmp", bmp_file(W, H, 24, rows), W, H, exp)
    m.add("rgb24_topdown", ".bmp", bmp_file(W, H, 24, rows, top_down=True), W, H, exp)
    m.add("rgb24_core", ".bmp", bmp_file(W, H, 24, rows, header="core"), W, H, exp)

    # 32 bit BI_RGB with alpha bytes (used) and with all-zero alpha (opaque)
    rows = [b"".join(bytes(rgb(x, y)[::-1] + (alpha(x, y),)) for x in range(W)) for y in range(H)]
    m.add("rgba32", ".bmp", bmp_file(W, H, 32, rows), W, H, expect(lambda x, y: rgb(x, y) + (alpha(x, y),)))
    rows0 = [b"".join(bytes(rgb(x, y)[::-1] + (0,)) for x in range(W)) for y in range(H)]
    m.add("rgb32_zero_alpha", ".bmp", bmp_file(W, H, 32, rows0), W, H, exp)

    # 32 bit V5 header with BI_BITFIELDS incl. alpha mask
    m.add("rgba32_v5_bitfields", ".bmp",
          bmp_file(W, H, 32, rows, compression=3, header="v5", masks=(0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)),
          W, H, expect(lambda x, y: rgb(x, y) + (alpha(x, y),)))

    # 32 bit, V3 header + 3 masks after it, unusual channel order, no alpha
    rows_rgbx = [b"".join(struct.pack("<I", (rgb(x, y)[0] << 24) | (rgb(x, y)[1] << 16) | (rgb(x, y)[2] << 8))
                          for x in range(W)) for y in range(H)]
    m.add("rgb32_v3_bitfields", ".bmp",
          bmp_file(W, H, 32, rows_rgbx, compression=3, masks=(0xFF000000, 0x00FF0000, 0x0000FF00)), W, H, exp)

    # 16 bit: 555 (BI_RGB) and 565 (BI_BITFIELDS)
    def scale(v, bits):
        mx = (1 << bits) - 1
        return (v * 255 + mx // 2) // mx

    def c16(x, y):
        return sample(x, y, 0, 31), sample(x, y, 1, 63), sample(x, y, 2, 31)

    rows555 = [b"".join(struct.pack("<H", (c16(x, y)[0] << 10) | ((c16(x, y)[1] & 31) << 5) | c16(x, y)[2])
                        for x in range(W)) for y in range(H)]
    m.add("rgb16_555", ".bmp", bmp_file(W, H, 16, rows555), W, H,
          expect(lambda x, y: (scale(c16(x, y)[0], 5), scale(c16(x, y)[1] & 31, 5), scale(c16(x, y)[2], 5), 255)))
    rows565 = [b"".join(struct.pack("<H", (c16(x, y)[0] << 11) | (c16(x, y)[1] << 5) | c16(x, y)[2])
                        for x in range(W)) for y in range(H)]
    m.add("rgb16_565", ".bmp", bmp_file(W, H, 16, rows565, compression=3, masks=(0xF800, 0x07E0, 0x001F)), W, H,
          expect(lambda x, y: (scale(c16(x, y)[0], 5), scale(c16(x, y)[1], 6), scale(c16(x, y)[2], 5), 255)))

    # palette images
    for bpp, n, clr in [(1, 2, 0), (4, 16, 0), (8, 256, 0), (8, 100, 100)]:
        pal = make_palette(n)
        idx = [[sample(x, y, 0, n - 1) for x in range(W)] for y in range(H)]
        rows = [pack_indices(idx[y], bpp) for y in range(H)]
        name = f"pal{bpp}" + ("_clrused" if clr else "")
        m.add(name, ".bmp", bmp_file(W, H, bpp, rows, palette=pal, clr_used=clr), W, H,
              expect(lambda x, y: pal[idx[y][x]] + (255,)))
    pal = make_palette(256)
    idx = [[sample(x, y, 0, 255) for x in range(W)] for y in range(H)]
    m.add("pal8_core", ".bmp", bmp_file(W, H, 8, [bytes(r) for r in idx], palette=pal, header="core", palette_entry=3),
          W, H, expect(lambda x, y: pal[idx[y][x]] + (255,)))

    # RLE8 / RLE4: runs, absolute runs, a delta (skipped pixels stay transparent)
    # and an early end-of-bitmap (the top row stays transparent).
    for bpp, n in [(8, 256), (4, 16)]:
        pal = make_palette(n)
        idx = [[((x // 4) * 3 + y) % n if y % 3 else sample(x, y, 0, n - 1) for x in range(W)] for y in range(H)]
        bottom_up = idx[::-1]
        delta = (2, 3, 4)  # stored row 2, skip 4 pixels from x=3
        data = rle_encode(bottom_up, bpp, W, delta=delta, end_after=H - 1)

        def px(x, y, idx=idx, pal=pal):
            stored_row = H - 1 - y
            if stored_row >= H - 1:
                return (0, 0, 0, 0)
            if stored_row == delta[0] and delta[1] <= x < delta[1] + delta[2]:
                return (0, 0, 0, 0)
            return pal[idx[y][x]] + (255,)

        m.add(f"rle{bpp}", ".bmp", bmp_file(W, H, bpp, None, palette=pal, compression=1 if bpp == 8 else 2,
                                            pixel_data=data), W, H, expect(px))

    # PNG inside a BMP (BI_PNG)
    png = open(os.path.join(HERE, "png", "rgba8.png"), "rb").read()
    png_rgba = open(os.path.join(HERE, "png", "rgba8.rgba"), "rb").read()
    m.add("embedded_png", ".bmp", bmp_file(W, H, 0, None, compression=5, pixel_data=png), W, H, png_rgba)
    m.save()


# --------------------------------------------------------------------------- zlib

def generate_zlib():
    folder = os.path.join(HERE, "zlib")
    os.makedirs(folder, exist_ok=True)
    rnd = random.Random(1234)
    text = (b"LoupeMediaBox zooms, pans and composes layers. " * 40 +
            bytes(rnd.choice(b"abcdefgh ") for _ in range(3000)))
    sources = {
        "text": text,
        "random": bytes(rnd.getrandbits(8) for _ in range(5000)),
        "zeros": bytes(70000),  # > 65535: several stored blocks, long matches
        "empty": b"",
        "one": b"x",
    }
    lines = []
    for name, raw in sources.items():
        write(os.path.join(folder, name + ".raw"), raw)
        variants = [("l0", 0, zlib.Z_DEFAULT_STRATEGY), ("l1", 1, zlib.Z_DEFAULT_STRATEGY),
                    ("l6", 6, zlib.Z_DEFAULT_STRATEGY), ("l9", 9, zlib.Z_DEFAULT_STRATEGY),
                    ("fixed", 6, zlib.Z_FIXED), ("huffman", 6, zlib.Z_HUFFMAN_ONLY), ("rle", 6, zlib.Z_RLE)]
        for suffix, level, strategy in variants:
            c = zlib.compressobj(level, zlib.DEFLATED, 15, 9, strategy)
            z = c.compress(raw) + c.flush()
            fname = f"{name}_{suffix}.z"
            write(os.path.join(folder, fname), z)
            lines.append(f"{fname} {name}.raw")
    write(os.path.join(folder, "manifest.txt"), ("\n".join(lines) + "\n").encode())


if __name__ == "__main__":
    generate_png()
    generate_bmp()
    generate_zlib()
    print("fixtures written to", HERE)
