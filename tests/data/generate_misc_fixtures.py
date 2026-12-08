#!/usr/bin/env python3
"""Generates TGA, ICO/CUR, PNM and QOI fixtures in tests/data/{tga,ico,pnm,qoi}
(needs Pillow, dev only). Each <file> gets a <stem>.rgba with the expected
straight RGBA pixels. Files Pillow can write are decoded by Pillow; the
hand-made ones (header variants Pillow can't write) get references computed
here from the pixel source, and are cross-checked with Pillow where it reads
them. Run: python3 tests/data/generate_misc_fixtures.py
"""
import io
import os
import struct
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def photo(w, h, mode="RGB"):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), (x * 7 + y * 3) % 256, (x * 13 + y * 5) % 256)
    return im.convert(mode) if mode != "RGBA" else im


class Folder:
    def __init__(self, name):
        self.dir = os.path.join(HERE, name)
        os.makedirs(self.dir, exist_ok=True)
        self.lines = []

    def add(self, file, data, expected=None):
        """data: bytes of the file; expected: RGBA Image (None: Pillow decodes the file)."""
        path = os.path.join(self.dir, file)
        with open(path, "wb") as fh:
            fh.write(data)
        pil = None
        try:
            pil = Image.open(path).convert("RGBA")
        except Exception:
            pass
        if expected is None:
            expected = pil
        elif pil is not None and pil.tobytes() != expected.tobytes():
            print(f"  note: Pillow reads {file} differently (expected: our own reference)")
        with open(os.path.join(self.dir, file.rsplit(".", 1)[0] + ".rgba"), "wb") as fh:
            fh.write(expected.tobytes())
        self.lines.append(f"{file} {expected.width} {expected.height}")

    def write(self):
        with open(os.path.join(self.dir, "manifest.txt"), "w") as fh:
            fh.write("\n".join(self.lines) + "\n")


def saved(im, fmt, **kw):
    b = io.BytesIO()
    im.save(b, fmt, **kw)
    return b.getvalue()


def tga():
    f = Folder("tga")
    for mode in ("L", "LA", "RGB", "RGBA"):
        im = photo(23, 17, mode)
        f.add(f"{mode.lower()}_raw.tga", saved(im, "TGA", rle=False))
        f.add(f"{mode.lower()}_rle.tga", saved(im, "TGA", rle=True))
    f.add("rgb_bottom_up.tga", saved(photo(23, 17), "TGA", orientation=-1))
    f.add("rgb_top_down.tga", saved(photo(23, 17), "TGA", orientation=1))
    pal = photo(20, 12).quantize(32)
    f.add("palette.tga", saved(pal, "TGA"))
    f.add("palette_rle.tga", saved(pal, "TGA", rle=True))
    # flat areas for long RLE runs
    flat = Image.new("RGB", (300, 4), (10, 20, 30))
    flat.paste((200, 100, 0), (100, 0, 250, 4))
    f.add("rle_long_runs.tga", saved(flat, "TGA", rle=True))

    # hand-made: 16-bit 5-5-5 with 1 alpha bit, right-to-left + top-down
    w, h = 9, 5
    exp = Image.new("RGBA", (w, h))
    body = b""
    for y in range(h):
        for x in range(w):
            r, g, b, a = (x * 3) % 32, (y * 6) % 32, (x + y) % 32, (x + y) % 2
            body += struct.pack("<H", (a << 15) | (r << 10) | (g << 5) | b)
            e = lambda c: (c << 3) | (c >> 2)
            exp.putpixel((w - 1 - x, y), (e(r), e(g), e(b), 255 if a else 0))
    hdr = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 16, 0x30 | 1)
    f.add("rgb16_alpha_rtl.tga", hdr + body, exp)
    # hand-made: 32-bit with all-zero alpha = written without alpha -> opaque
    src = photo(7, 4)
    body = b"".join(bytes((b, g, r, 0)) for (r, g, b) in src.getdata())
    hdr = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, 7, 4, 32, 0x20)
    f.add("rgba_zero_alpha.tga", hdr + body, src.convert("RGBA"))
    f.write()


def ico():
    f = Folder("ico")
    src = photo(48, 48, "RGBA")
    f.add("png_sizes.ico", saved(src, "ICO", sizes=[(16, 16), (32, 32), (48, 48)]))
    f.add("bmp_sizes.ico", saved(src, "ICO", sizes=[(16, 16), (32, 32)], bitmap_format="bmp"))
    # hand-made: 4-bit DIB with AND mask, plus a smaller 1-bit entry (the larger must win)
    def dib(w, h, bpp, palette, index_of, mask_of):
        row = ((w * bpp + 31) // 32) * 4
        mrow = ((w + 31) // 32) * 4
        xor = b""
        andm = b""
        for y in reversed(range(h)):
            bits = 0
            r = bytearray(row)
            m = bytearray(mrow)
            for x in range(w):
                v = index_of(x, y)
                if bpp == 4:
                    r[x // 2] |= v << (4 if x % 2 == 0 else 0)
                else:
                    r[x // 8] |= v << (7 - x % 8)
                if mask_of(x, y):
                    m[x // 8] |= 0x80 >> (x % 8)
            xor += bytes(r)
            andm += bytes(m)
        pal = b"".join(bytes((b, g, r, 0)) for (r, g, b) in palette)
        hdr = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, bpp, 0, 0, 0, 0, len(palette), 0)
        return hdr + pal + xor + andm

    pal16 = [((i * 37) % 256, (i * 91) % 256, (i * 53) % 256) for i in range(16)]
    w, h = 20, 14
    idx = lambda x, y: (x + 2 * y) % 16
    msk = lambda x, y: (x - 10) ** 2 + (y - 7) ** 2 > 40
    big = dib(w, h, 4, pal16, idx, msk)
    small = dib(8, 8, 1, [(0, 0, 0), (255, 255, 255)], lambda x, y: (x + y) % 2, lambda x, y: False)
    exp = Image.new("RGBA", (w, h))
    for y in range(h):
        for x in range(w):
            exp.putpixel((x, y), (0, 0, 0, 0) if msk(x, y) else pal16[idx(x, y)] + (255,))
    entries = [(8, 8, 2, 1, small), (w, h, 16, 4, big)]
    head = struct.pack("<HHH", 0, 1, len(entries))
    off = 6 + 16 * len(entries)
    blob = b""
    for (ew, eh, colors, bpp, data) in entries:
        head += struct.pack("<BBBBHHII", ew, eh, colors, 0, 1, bpp, len(data), off + len(blob))
        blob += data
    f.add("dib4_mask.ico", head + blob, exp)
    # the same as a cursor (type 2, hotspot instead of planes/bits)
    cur = bytearray(head + blob)
    cur[2] = 2
    f.add("dib4_mask.cur", bytes(cur), exp)
    f.write()


def pnm():
    f = Folder("pnm")
    f.add("gray.pgm", saved(photo(19, 11, "L"), "PPM"))
    f.add("rgb.ppm", saved(photo(19, 11), "PPM"))
    f.add("bits.pbm", saved(photo(19, 11, "L").point(lambda v: 255 if v > 100 else 0).convert("1"), "PPM"))
    # hand-made ASCII with comments
    src = photo(5, 3)
    txt = "P3\n# comment\n5 3\n# another\n255\n" + "\n".join(" ".join(str(c) for c in p) for p in src.getdata()) + "\n"
    f.add("ascii_rgb.ppm", txt.encode(), src.convert("RGBA"))
    g = photo(5, 3, "L")
    f.add("ascii_gray.pgm", ("P2 5 3 255\n" + " ".join(str(v) for v in g.getdata()) + "\n").encode(), g.convert("RGBA"))
    bits = [(x + y) % 3 == 0 for y in range(3) for x in range(5)]
    pbm = "P1\n5 3\n" + "".join("1" if b else "0" for b in bits) + "\n"  # digits without spaces are allowed
    exp = Image.new("RGBA", (5, 3))
    exp.putdata([(0, 0, 0, 255) if b else (255, 255, 255, 255) for b in bits])
    f.add("ascii_bits.pbm", pbm.encode(), exp)
    # hand-made: 16-bit samples with an odd maxval
    mx = 1000
    vals = [((x * 97 + y * 31) % (mx + 1), (x * 13) % (mx + 1), (y * 211) % (mx + 1)) for y in range(4) for x in range(6)]
    body = b"".join(struct.pack(">HHH", *v) for v in vals)
    exp = Image.new("RGBA", (6, 4))
    exp.putdata([tuple((c * 255 + mx // 2) // mx for c in v) + (255,) for v in vals])
    f.add("maxval1000.ppm", b"P6\n6 4\n1000\n" + body, exp)
    # hand-made: small maxval in 8 bit
    vals = [(x + y) % 16 for y in range(3) for x in range(7)]
    exp = Image.new("RGBA", (7, 3))
    exp.putdata([((v * 255 + 7) // 15,) * 3 + (255,) for v in vals])
    f.add("maxval15.pgm", b"P5 7 3 15\n" + bytes(vals), exp)
    # hand-made PAM
    src = photo(6, 5, "RGBA")
    pam = b"P7\nWIDTH 6\nHEIGHT 5\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n" + src.tobytes()
    f.add("rgba.pam", pam, src)
    la = photo(6, 5, "LA")
    pam = b"P7\nWIDTH 6\nHEIGHT 5\nDEPTH 2\nMAXVAL 255\nTUPLTYPE GRAYSCALE_ALPHA\nENDHDR\n" + la.tobytes()
    f.add("gray_alpha.pam", pam, la.convert("RGBA"))
    f.write()


def qoi_encode(im):
    """Straightforward port of the reference encoder (qoi.h)."""
    w, h = im.size
    channels = 4 if im.mode == "RGBA" else 3
    px_src = list(im.convert("RGBA").getdata())
    out = bytearray(b"qoif" + struct.pack(">II", w, h) + bytes((channels, 0)))
    index = [(0, 0, 0, 0)] * 64
    prev = (0, 0, 0, 255)
    run = 0
    for i, px in enumerate(px_src):
        if px == prev:
            run += 1
            if run == 62 or i == len(px_src) - 1:
                out.append(0xC0 | (run - 1))
                run = 0
            continue
        if run:
            out.append(0xC0 | (run - 1))
            run = 0
        hsh = (px[0] * 3 + px[1] * 5 + px[2] * 7 + px[3] * 11) % 64
        if index[hsh] == px:
            out.append(hsh)
        else:
            index[hsh] = px
            if px[3] == prev[3]:
                d = lambda a, b: ((a - b + 128) % 256) - 128
                dr, dg, db = d(px[0], prev[0]), d(px[1], prev[1]), d(px[2], prev[2])
                if -3 < dr < 2 and -3 < dg < 2 and -3 < db < 2:
                    out.append(0x40 | (dr + 2) << 4 | (dg + 2) << 2 | (db + 2))
                elif -9 < dr - dg < 8 and -33 < dg < 32 and -9 < db - dg < 8:
                    out += bytes((0x80 | (dg + 32), (dr - dg + 8) << 4 | (db - dg + 8)))
                else:
                    out += bytes((0xFE,) + px[:3])
            else:
                out += bytes((0xFF,) + px)
        prev = px
    return bytes(out + b"\0" * 7 + b"\1")


def qoi():
    f = Folder("qoi")
    f.add("rgb.qoi", qoi_encode(photo(37, 21)))
    f.add("rgba.qoi", qoi_encode(photo(37, 21, "RGBA")))
    flat = Image.new("RGB", (200, 3), (1, 2, 3))
    flat.paste((4, 3, 2), (50, 0, 150, 3))
    f.add("runs.qoi", qoi_encode(flat))
    f.write()


if __name__ == "__main__":
    tga()
    ico()
    pnm()
    qoi()
    print("TGA/ICO/PNM/QOI fixtures written")
