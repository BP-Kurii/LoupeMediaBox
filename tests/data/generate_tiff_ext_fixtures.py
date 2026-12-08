#!/usr/bin/env python3
"""Generates the extended TIFF fixtures in tests/data/tiff_ext (dev only; Pillow and
GIMP 2.10 for the cross-check): several pages (with a reduced-resolution preview
between them that is no page), float samples (16-bit half, 32-bit with Deflate and
the floating point predictor, big-endian, 64-bit gray) and uncompressed YCbCr with
2x2, 2x1 and 1x1 chroma subsampling.

Expected pixels are computed here (float: linear light -> sRGB; YCbCr: TIFF 6.0
section 21 with the default coefficients and reference black/white); GIMP (libtiff)
then reads every file and the differences are printed.
manifest.txt: "file page width height tolerance", pixels in <stem>.<page>.rgba.
Run: python3 tests/data/generate_tiff_ext_fixtures.py
"""
import os
import struct
import subprocess
import tempfile
import zlib
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "tiff_ext")


def photo(w, h, seed=0):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), (x * 7 + y * 3 + seed * 40) % 256)
    return im


def srgb_to_linear(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def linear_to_srgb8(v):
    v = min(max(v, 0.0), 1.0)
    s = 12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055
    return int(s * 255.0 + 0.5)


class Tiff:
    """A small TIFF writer: several IFDs, any tags. Entries: (tag, type, values)."""

    TYPES = {1: "B", 2: "s", 3: "H", 4: "I", 5: "II", 7: "B", 11: "f", 12: "d"}
    SIZES = {1: 1, 2: 1, 3: 2, 4: 4, 5: 8, 7: 1, 11: 4, 12: 8}

    def __init__(self, big_endian=False):
        self.e = ">" if big_endian else "<"
        self.out = bytearray(b"MM\0*\0\0\0\0" if big_endian else b"II*\0\0\0\0\0")
        self.last_next = 4  # where the next IFD's offset goes

    def data(self, b):
        at = len(self.out)
        self.out += b
        if len(self.out) % 2:
            self.out += b"\0"
        return at

    def ifd(self, entries):
        e = self.e
        packed = []
        for tag, typ, values in sorted(entries):
            if typ == 5:
                raw = b"".join(struct.pack(e + "II", n, d) for n, d in values)
                count = len(values)
            else:
                raw = b"".join(struct.pack(e + self.TYPES[typ], v) for v in values)
                count = len(values)
            if len(raw) <= 4:
                field = raw + b"\0" * (4 - len(raw))
            else:
                field = struct.pack(e + "I", self.data(raw))
            packed.append(struct.pack(e + "HHI", tag, typ, count) + field)
        at = len(self.out)
        self.out[self.last_next:self.last_next + 4] = struct.pack(e + "I", at)
        self.out += struct.pack(e + "H", len(packed)) + b"".join(packed)
        self.last_next = len(self.out)
        self.out += b"\0\0\0\0"

    def save(self, path):
        with open(path, "wb") as f:
            f.write(self.out)


def rgb_page(t, im, subfile=None):
    w, h = im.size
    at = t.data(im.tobytes())
    entries = [(256, 4, [w]), (257, 4, [h]), (258, 3, [8, 8, 8]), (259, 3, [1]), (262, 3, [2]), (273, 4, [at]), (277, 3, [3]),
               (278, 4, [h]), (279, 4, [w * h * 3])]
    if subfile is not None:
        entries.append((254, 4, [subfile]))
    t.ifd(entries)


def float_rows(values, w, h, spp, bps, e, predictor):
    """values: floats in row order (spp per pixel) -> the strip bytes"""
    fmt = {16: "e", 32: "f", 64: "d"}[bps]
    n = bps // 8
    out = bytearray()
    for y in range(h):
        row = values[y * w * spp:(y + 1) * w * spp]
        if predictor == 3:  # the bytes of each sample big-endian, regrouped into planes, then byte deltas with stride spp
            be = [struct.pack(">" + fmt, v) for v in row]
            planes = bytearray(b"".join(bytes(s[k] for s in be) for k in range(n)))
            for i in range(len(planes) - 1, spp - 1, -1):
                planes[i] = (planes[i] - planes[i - spp]) & 255
            out += planes
        else:
            out += b"".join(struct.pack(e + fmt, v) for v in row)
    return bytes(out)


def float_tiff(path, im, bps, spp, big_endian=False, compression=1, predictor=1, gray=False, icc=None):
    """Without a profile the floats are linear light; with one (icc) they are encoded in it."""
    w, h = im.size
    src = list(im.convert("L").getdata()) if gray else [c for p in im.getdata() for c in p]
    values = [v / 255.0 for v in src] if icc else [srgb_to_linear(v) for v in src]
    t = Tiff(big_endian)
    raw = float_rows(values, w, h, spp, bps, t.e, predictor)
    payload = zlib.compress(raw) if compression == 8 else raw
    at = t.data(payload)
    entries = [(256, 4, [w]), (257, 4, [h]), (258, 3, [bps] * spp), (259, 3, [compression]), (262, 3, [1 if gray else 2]), (273, 4, [at]),
               (277, 3, [spp]), (278, 4, [h]), (279, 4, [len(payload)]), (339, 3, [3] * spp)]
    if predictor != 1:
        entries.append((317, 3, [predictor]))
    if icc:
        entries.append((34675, 7, list(icc)))
    t.ifd(entries)
    t.save(path)
    # expected: the linear values back to sRGB (what they came from, up to the float's precision)
    if bps == 16:
        values = [struct.unpack("<e", struct.pack("<e", v))[0] for v in values]
    exp = [int(min(max(v, 0.0), 1.0) * 255.0 + 0.5) for v in values] if icc else [linear_to_srgb8(v) for v in values]
    out = Image.new("RGBA", (w, h))
    out.putdata([(exp[i], exp[i], exp[i], 255) for i in range(w * h)] if gray else
                [(exp[3 * i], exp[3 * i + 1], exp[3 * i + 2], 255) for i in range(w * h)])
    return out


def ycbcr_tiff(path, im, hs, vs):
    w, h = im.size
    px = im.load()
    kr, kb = 0.299, 0.114
    kg = 1 - kr - kb

    def ycc(r, g, b):
        y = kr * r + kg * g + kb * b
        return y, (b - y) / (2 - 2 * kb) + 128, (r - y) / (2 - 2 * kr) + 128

    data = bytearray()
    exp = Image.new("RGBA", (w, h))
    ep = exp.load()
    clamp = lambda v: max(0, min(255, int(round(v))))
    for uy in range(0, (h + vs - 1) // vs):
        for ux in range(0, (w + hs - 1) // hs):
            ys, cbs, crs = [], [], []
            for j in range(vs):
                for i in range(hs):
                    x, y = min(ux * hs + i, w - 1), min(uy * vs + j, h - 1)
                    Y, Cb, Cr = ycc(*px[x, y])
                    ys.append(clamp(Y))
                    cbs.append(Cb)
                    crs.append(Cr)
            cb, cr = clamp(sum(cbs) / len(cbs)), clamp(sum(crs) / len(crs))
            data += bytes(ys) + bytes((cb, cr))
            for j in range(vs):
                for i in range(hs):
                    x, y = ux * hs + i, uy * vs + j
                    if x < w and y < h:  # TIFF 6.0 section 21 back to RGB
                        Y = ys[j * hs + i]
                        R = (cr - 128) * (2 - 2 * kr) + Y
                        B = (cb - 128) * (2 - 2 * kb) + Y
                        G = (Y - kb * B - kr * R) / kg
                        ep[x, y] = (clamp(R), clamp(G), clamp(B), 255)
    t = Tiff()
    at = t.data(bytes(data))
    t.ifd([(256, 4, [w]), (257, 4, [h]), (258, 3, [8, 8, 8]), (259, 3, [1]), (262, 3, [6]), (273, 4, [at]), (277, 3, [3]), (278, 4, [h]),
           (279, 4, [len(data)]), (530, 3, [hs, vs]), (532, 5, [(0, 1), (255, 1), (128, 1), (255, 1), (128, 1), (255, 1)])])
    t.save(path)
    return exp


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []
    files = []  # (file, page, expected)

    def add(file, page, exp, tol=0):
        stem = file.rsplit(".", 1)[0]
        with open(os.path.join(OUT, f"{stem}.{page}.rgba"), "wb") as f:
            f.write(exp.convert("RGBA").tobytes())
        lines.append(f"{file} {page} {exp.width} {exp.height} {tol}")
        files.append((file, page, exp.convert("RGBA"), tol))

    # pages: 3 pages, a preview IFD (NewSubfileType 1) between page 1 and 2
    pages = [photo(21, 13, 0), photo(9, 17, 1), photo(30, 5, 2)]
    t = Tiff()
    rgb_page(t, pages[0], subfile=2)
    rgb_page(t, pages[1], subfile=2)
    rgb_page(t, photo(4, 4, 3), subfile=1)  # reduced resolution: not a page
    rgb_page(t, pages[2], subfile=2)
    t.save(os.path.join(OUT, "pages.tif"))
    for i, p in enumerate(pages):
        add("pages.tif", i, p)

    im = photo(19, 11)
    add("float32_rgb_deflate_pred.tif", 0, float_tiff(os.path.join(OUT, "float32_rgb_deflate_pred.tif"), im, 32, 3, compression=8, predictor=3), 1)
    add("float32_rgb_be.tif", 0, float_tiff(os.path.join(OUT, "float32_rgb_be.tif"), im, 32, 3, big_endian=True), 1)
    add("float16_rgb.tif", 0, float_tiff(os.path.join(OUT, "float16_rgb.tif"), im, 16, 3), 1)
    add("float64_gray.tif", 0, float_tiff(os.path.join(OUT, "float64_gray.tif"), im, 64, 1, gray=True), 1)
    from PIL import ImageCms
    srgb = ImageCms.ImageCmsProfile(ImageCms.createProfile("sRGB")).tobytes()
    add("float32_rgb_icc.tif", 0, float_tiff(os.path.join(OUT, "float32_rgb_icc.tif"), im, 32, 3, icc=srgb), 1)
    add("float16_rgb_pred.tif", 0, float_tiff(os.path.join(OUT, "float16_rgb_pred.tif"), im, 16, 3, compression=8, predictor=3), 1)

    yim = photo(23, 15, 4)
    for hs, vs in ((2, 2), (2, 1), (1, 1)):
        name = f"ycbcr_{hs}{vs}.tif"
        add(name, 0, ycbcr_tiff(os.path.join(OUT, name), yim, hs, vs), 1)

    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")

    # cross-check with GIMP (libtiff): the first page of each file, plus Pillow for the pages
    with tempfile.TemporaryDirectory() as tmp:
        script = ""
        for file, page, _, _ in files:
            if page:
                continue
            src = os.path.join(OUT, file)
            dst = os.path.join(tmp, file + ".png")
            script += (f'(let* ((img (car (gimp-file-load RUN-NONINTERACTIVE "{src}" "x"))) '
                       f'(d (car (gimp-image-merge-visible-layers img CLIP-TO-IMAGE)))) '
                       f'(if (not (= (car (gimp-image-get-precision img)) PRECISION-U8-GAMMA)) (gimp-image-convert-precision img PRECISION-U8-GAMMA)) '
                       f'(file-png-save-defaults RUN-NONINTERACTIVE img (car (gimp-image-get-active-drawable img)) "{dst}" "x"))')
        subprocess.run(["gimp", "-i", "-n", "-d", "-f", "-b", script, "-b", "(gimp-quit 0)"], capture_output=True, timeout=600)
        for file, page, exp, tol in files:
            if page:
                continue
            png = os.path.join(tmp, file + ".png")
            if not os.path.exists(png):
                print(f"  GIMP could not read {file}")
                continue
            g = Image.open(png).convert("RGBA")
            if g.size != exp.size:
                print(f"  GIMP {file}: size {g.size} != {exp.size}")
                continue
            worst = max(max(abs(a - b) for a, b in zip(x, y)) for x, y in zip(g.getdata(), exp.getdata()))
            print(f"  GIMP reads {file:30s} max diff {worst:3d}  {'ok' if worst <= max(tol, 1) else 'DIFFERENT'}")
    pil = Image.open(os.path.join(OUT, "pages.tif"))
    print("  Pillow pages:", [pil.seek(i) or pil.size for i in range(pil.n_frames)])
    print("extended TIFF fixtures written to", OUT)


if __name__ == "__main__":
    main()
