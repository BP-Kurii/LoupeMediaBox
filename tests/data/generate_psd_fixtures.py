#!/usr/bin/env python3
"""Generates the PSD/PSB fixtures in tests/data/psd (dev only; needs Pillow
and GIMP 2.10 on PATH).

1. GIMP writes PSDs from source images (an independent writer). Expected
   pixels: the source image itself.
2. A small writer below makes the variants GIMP doesn't write (16/32 bit,
   CMYK, Lab, bitmap, PSB, ZIP, ZIP with prediction, transparency index).
   Expected pixels are computed here from the source; every file is then
   loaded by GIMP (an independent reader) and compared, mismatches printed.
   Known GIMP 2.10 gaps: no ZIP composite, no PSB, wrong
   32-bit float composite, ignores the transparency index (resource 1047).

Each <file> gets <stem>.rgba (straight RGBA). manifest.txt: "file w h tolerance".
Run: python3 tests/data/generate_psd_fixtures.py
"""
import os
import struct
import subprocess
import tempfile
import zlib
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "psd")


def photo(w, h, mode="RGB"):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // (w - 1), (y * 255) // (h - 1), (x * 7 + y * 3) % 256, (x * 13 + y * 5) % 256)
    return im if mode == "RGBA" else im.convert(mode)


def packbits(row):
    out = bytearray()
    i = 0
    while i < len(row):
        run = 1
        while i + run < len(row) and run < 128 and row[i + run] == row[i]:
            run += 1
        if run >= 2:
            out += bytes((257 - run, row[i]))
            i += run
            continue
        lit = 1
        while i + lit < len(row) and lit < 128 and not (i + lit + 1 < len(row) and row[i + lit] == row[i + lit + 1]):
            lit += 1
        out += bytes((lit - 1,)) + bytes(row[i:i + lit])
        i += lit
    return bytes(out)


def predict(plane, w, h, depth):
    out = bytearray()
    bpr = w * depth // 8
    for y in range(h):
        row = bytearray(plane[y * bpr:(y + 1) * bpr])
        if depth == 8:
            row = bytearray([row[0]] + [(row[x] - row[x - 1]) % 256 for x in range(1, w)])
        elif depth == 16:
            v = [struct.unpack(">H", row[2 * x:2 * x + 2])[0] for x in range(w)]
            row = b"".join(struct.pack(">H", (v[x] - (v[x - 1] if x else 0)) % 65536) for x in range(w))
        else:  # 32: split bytes into planes, then byte deltas over the row
            split = bytearray(4 * w)
            for x in range(w):
                for k in range(4):
                    split[k * w + x] = row[4 * x + k]
            row = bytearray([split[0]] + [(split[i] - split[i - 1]) % 256 for i in range(1, 4 * w)])
        out += row
    return bytes(out)


def psd(w, h, depth, mode, planes, compression=1, psb=False, color_data=b"", resources=b"", layers=b""):
    """planes: list of bytes, one per channel (rows of w*depth/8 bytes)."""
    ver = 2 if psb else 1
    out = bytearray(b"8BPS" + struct.pack(">H", ver) + b"\0" * 6 + struct.pack(">HIIHH", len(planes), h, w, depth, mode))
    out += struct.pack(">I", len(color_data)) + color_data
    out += struct.pack(">I", len(resources)) + resources
    out += (struct.pack(">Q", len(layers)) if psb else struct.pack(">I", len(layers))) + layers
    out += struct.pack(">H", compression)
    bpr = (w * depth + 7) // 8
    if compression == 0:
        for p in planes:
            out += p
    elif compression == 1:
        rows = [packbits(p[y * bpr:(y + 1) * bpr]) for p in planes for y in range(h)]
        out += b"".join(struct.pack(">I" if psb else ">H", len(r)) for r in rows) + b"".join(rows)
    elif compression == 2:
        out += zlib.compress(b"".join(planes))
    else:
        out += zlib.compress(b"".join(predict(p, w, h, depth) for p in planes))
    return bytes(out)


def chans(im):
    return [im.getchannel(i).tobytes() for i in range(len(im.getbands()))]


def to16(plane):
    return b"".join(struct.pack(">H", v * 257) for v in plane)


def srgb_to_linear(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def to32(plane, linear=True):
    return b"".join(struct.pack(">f", srgb_to_linear(v) if linear else v / 255.0) for v in plane)


def layer_section(w, h, rgba):
    """One normal layer with raw channel data and a negative layer count
    (= the composite's first extra channel is its transparency)."""
    ch = [(-1, rgba.getchannel(3).tobytes())] + [(i, rgba.getchannel(i).tobytes()) for i in range(3)]
    rec = struct.pack(">iiiiH", 0, 0, h, w, len(ch))
    for cid, data in ch:
        rec += struct.pack(">hI", cid, 2 + len(data))
    name = b"\x05Layer\0\0"  # pascal string padded to 4
    extra = struct.pack(">I", 0) + struct.pack(">I", 0) + name
    rec += b"8BIMnorm" + bytes((255, 0, 0, 0)) + struct.pack(">I", len(extra)) + extra
    data = b"".join(struct.pack(">H", 0) + d for _, d in ch)
    info = struct.pack(">h", -1) + rec + data
    if len(info) % 2:
        info += b"\0"
    return struct.pack(">I", len(info)) + info + struct.pack(">I", 0)


def gimp_export_png(paths):
    """Loads each PSD with GIMP and exports a PNG next to it in a temp dir; returns {path: png}."""
    tmp = tempfile.mkdtemp()
    args = []  # one -b per file: a file GIMP can't read must not stop the others
    out = {}
    for i, p in enumerate(paths):
        png = os.path.join(tmp, f"{i}.png")
        out[p] = png
        args += ["-b", f'(let* ((img (car (gimp-file-load RUN-NONINTERACTIVE "{p}" "x"))) '
                   f'(d (car (gimp-image-merge-visible-layers img CLIP-TO-IMAGE)))) '
                   f'(file-png-save RUN-NONINTERACTIVE img d "{png}" "x" 0 9 0 0 0 0 0))']
    subprocess.run(["gimp", "-i", "-n", "-d", "-f"] + args + ["-b", "(gimp-quit 0)"], capture_output=True, timeout=600)
    return out


def gimp_save_psd(jobs):
    """jobs: list of (source png, target psd) written by GIMP."""
    script = ""
    for src, dst in jobs:
        script += (f'(let* ((img (car (gimp-file-load RUN-NONINTERACTIVE "{src}" "x"))) '
                   f'(d (car (gimp-image-get-active-drawable img)))) '
                   f'(file-psd-save RUN-NONINTERACTIVE img d "{dst}" "x" 1 0)) ')
    subprocess.run(["gimp", "-i", "-n", "-d", "-f", "-b", script, "-b", "(gimp-quit 0)"], capture_output=True, timeout=600)


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []
    checks = []  # (file, expected) checked with GIMP afterwards

    def add(file, data, expected, tolerance=0, gimp_check=True):
        path = os.path.join(OUT, file)
        if data is not None:
            with open(path, "wb") as fh:
                fh.write(data)
        expected = expected.convert("RGBA")
        with open(os.path.join(OUT, file.rsplit(".", 1)[0] + ".rgba"), "wb") as fh:
            fh.write(expected.tobytes())
        lines.append(f"{file} {expected.width} {expected.height} {tolerance}")
        if gimp_check:
            checks.append((path, expected, tolerance))

    # 1. written by GIMP from source images
    tmp = tempfile.mkdtemp()
    sources = {
        "gimp_rgba.psd": photo(41, 27, "RGBA"),
        "gimp_rgb.psd": photo(41, 27),
        "gimp_gray.psd": photo(41, 27, "L"),
        "gimp_indexed.psd": photo(41, 27).quantize(64),
    }
    jobs = []
    for name, im in sources.items():
        src = os.path.join(tmp, name + ".png")
        im.save(src)
        jobs.append((src, os.path.join(OUT, name)))
    gimp_save_psd(jobs)
    for name, im in sources.items():
        if not os.path.exists(os.path.join(OUT, name)):
            raise SystemExit(f"GIMP did not write {name}")
        add(name, None, im, tolerance=1, gimp_check=False)  # 1: un-matting from white rounds

    # 2. hand-made variants
    w, h = 23, 13
    rgb = photo(w, h)
    for comp, tag in ((0, "raw"), (1, "rle"), (2, "zip"), (3, "zippred")):
        add(f"rgb8_{tag}.psd", psd(w, h, 8, 3, chans(rgb), comp), rgb)
    add("rgb16_rle.psd", psd(w, h, 16, 3, [to16(p) for p in chans(rgb)], 1), rgb)
    add("rgb16_zippred.psd", psd(w, h, 16, 3, [to16(p) for p in chans(rgb)], 3), rgb)
    add("rgb32_raw.psd", psd(w, h, 32, 3, [to32(p) for p in chans(rgb)], 0), rgb, tolerance=1)
    add("rgb32_zippred.psd", psd(w, h, 32, 3, [to32(p) for p in chans(rgb)], 3), rgb, tolerance=1)
    add("rgb8.psb", psd(w, h, 8, 3, chans(rgb), 1, psb=True), rgb, gimp_check=False)  # GIMP 2.10 can't read PSB
    gray = photo(w, h, "L")
    add("gray16_rle.psd", psd(w, h, 16, 1, [to16(gray.tobytes())], 1), gray)
    add("duotone.psd", psd(w, h, 8, 8, [gray.tobytes()], 1, color_data=b"\0" * 524), gray, gimp_check=False)
    # extra channel with a non-negative layer count is a selection, not transparency
    sel = photo(w, h, "RGBA")
    add("rgb_extra_channel.psd", psd(w, h, 8, 3, chans(sel), 1), sel.convert("RGB"))
    # bitmap: 1 = black
    bits = Image.new("1", (w, h))
    bits.putdata([255 if (x * y) % 5 else 0 for y in range(h) for x in range(w)])
    inverted = bytes(255 - b for b in bits.tobytes())  # PIL "1": 1 = white
    add("bitmap.psd", psd(w, h, 1, 0, [inverted], 1), bits)
    # indexed with a transparency index (resource 1047)
    pal = photo(w, h).quantize(32)
    p = pal.getpalette()[:96] + [0] * (768 - 96)
    color_data = bytes(p[0::3] + p[1::3] + p[2::3])
    res = b"8BIM" + struct.pack(">H", 1047) + b"\0\0" + struct.pack(">IH", 2, 5)
    exp = pal.convert("RGBA")
    exp.putdata([(0, 0, 0, 0) if i == 5 else c for i, c in zip(pal.getdata(), exp.getdata())])
    add("indexed_transparent.psd", psd(w, h, 8, 2, [pal.tobytes()], 1, color_data=color_data, resources=res), exp)
    # CMYK (stored inverted, 255 = no ink); reference: Pillow's CMYK -> RGB
    cmyk = Image.merge("CMYK", [photo(w, h, "L"), photo(w, h).getchannel(1), photo(w, h).getchannel(2),
                                Image.new("L", (w, h), 40)])
    inv = [bytes(255 - v for v in c) for c in chans(cmyk)]
    add("cmyk8_rle.psd", psd(w, h, 8, 4, inv, 1), cmyk.convert("RGB"), gimp_check=False)
    add("cmyk16_rle.psd", psd(w, h, 16, 4, [to16(c) for c in inv], 1), cmyk.convert("RGB"), gimp_check=False)
    # Lab (D50). No independent Lab reader is available (GIMP 2.10 can't, and
    # ImageCms gives implausible results for Pillow's signed a/b bytes), so the
    # reference is published D50 Lab values of known sRGB colors (Bradford).
    known = [((255, 0, 0), (54.29, 80.80, 69.89)), ((0, 255, 0), (87.82, -79.29, 80.99)),
             ((0, 0, 255), (29.57, 68.30, -112.03)), ((255, 255, 255), (100.0, 0.0, 0.0)),
             ((0, 0, 0), (0.0, 0.0, 0.0)), ((128, 128, 128), (53.59, 0.0, 0.0))]
    lw, lh = 4 * len(known), 3
    ref = Image.new("RGB", (lw, lh))
    p8 = [bytearray(lw * lh) for _ in range(3)]
    p16 = [bytearray(2 * lw * lh) for _ in range(3)]
    for i, (srgb, (L, A, B)) in enumerate(known):
        for y in range(lh):
            for x in range(4 * i, 4 * i + 4):
                ref.putpixel((x, y), srgb)
                k = y * lw + x
                v8 = (round(L * 255 / 100), round(A) + 128, round(B) + 128)
                v16 = (round(L * 65535 / 100), round((A + 128) * 257), round((B + 128) * 257))
                for c in range(3):
                    p8[c][k] = v8[c]
                    p16[c][2 * k:2 * k + 2] = struct.pack(">H", v16[c])
    add("lab8_rle.psd", psd(lw, lh, 8, 9, [bytes(p) for p in p8], 1), ref, tolerance=10, gimp_check=False)  # 8-bit Lab steps near the gamut edge: green r 0 -> 10
    add("lab16_rle.psd", psd(lw, lh, 16, 9, [bytes(p) for p in p16], 1), ref, tolerance=2, gimp_check=False)
    # transparency with a layer (negative layer count), composite matted against white
    rgba = photo(w, h, "RGBA")
    matted = [bytes(round(c * a / 255 + 255 - a) for c, a in zip(rgba.getchannel(i).tobytes(), rgba.getchannel(3).tobytes()))
              for i in range(3)]
    add("rgba8_layer_matted.psd", psd(w, h, 8, 3, matted + [rgba.getchannel(3).tobytes()], 1, layers=layer_section(w, h, rgba)),
        rgba, tolerance=1)

    # cross-check the hand-made files with GIMP's reader
    pngs = gimp_export_png([c[0] for c in checks])
    pm = lambda p: tuple((c * p[3] + 127) // 255 for c in p[:3]) + (p[3],)
    for path, expected, tol in checks:
        png = pngs[path]
        if not os.path.exists(png):
            print(f"  GIMP could not read {os.path.basename(path)}")
            continue
        g = Image.open(png).convert("RGBA")
        worst = max(max(abs(a - b) for a, b in zip(pm(x), pm(y))) for x, y in zip(g.getdata(), expected.getdata()))
        status = "ok" if worst <= max(tol, 1) else "DIFFERENT"
        print(f"  GIMP reads {os.path.basename(path):26s} max diff {worst:3d}  {status}")

    with open(os.path.join(OUT, "manifest.txt"), "w") as fh:
        fh.write("\n".join(lines) + "\n")
    print("PSD fixtures written to", OUT)


if __name__ == "__main__":
    main()
