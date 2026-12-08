#!/usr/bin/env python3
"""Generates the JPEG test fixtures in tests/data/jpeg (needs Pillow, dev only).

JPEG can't be encoded with the standard library, so Pillow (libjpeg) encodes
the files and its decoded pixels are the reference. The C++ test allows a
small tolerance: our float IDCT differs from libjpeg's integer IDCT by a few
levels. EXIF orientation is applied to the reference (like our decoder).

Run: python3 tests/data/generate_jpeg_fixtures.py   (the output is committed)
"""
import io
import os

from PIL import Image, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "jpeg")


def pattern(w, h, mode="RGB"):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), ((x // 4 + y // 4) % 2) * 200 + 30)
    return im.convert(mode)


def exif_with_orientation(o):
    e = Image.Exif()
    e[0x0112] = o
    return e.tobytes()


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add(name, im, **save):
        buf = io.BytesIO()
        im.save(buf, "JPEG", **save)
        data = buf.getvalue()
        with open(os.path.join(OUT, name + ".jpg"), "wb") as f:
            f.write(data)
        ref = Image.open(io.BytesIO(data))
        ref.load()
        ref = ImageOps.exif_transpose(ref).convert("RGBA")
        with open(os.path.join(OUT, name + ".rgba"), "wb") as f:
            f.write(ref.tobytes())
        lines.append(f"{name}.jpg {ref.width} {ref.height}")

    base = pattern(61, 37)
    add("baseline_444", base, quality=90, subsampling=0)
    add("baseline_422", base, quality=90, subsampling=1)
    add("baseline_420", base, quality=90, subsampling=2)
    add("baseline_q100", base, quality=100, subsampling=0)
    add("baseline_q20", base, quality=20, subsampling=2)
    add("baseline_optimized", base, quality=85, optimize=True)
    add("gray", pattern(61, 37, "L"), quality=90)
    add("progressive_420", base, quality=85, progressive=True, subsampling=2)
    add("progressive_444", base, quality=95, progressive=True, subsampling=0)
    add("progressive_gray", pattern(61, 37, "L"), quality=85, progressive=True)
    add("restart_420", base, quality=85, restart_marker_blocks=3)
    add("restart_progressive", base, quality=85, progressive=True, restart_marker_rows=1)
    add("cmyk", pattern(40, 24, "CMYK"), quality=95)
    add("tiny_1x1", pattern(1, 1), quality=90)
    add("odd_size_17x9", pattern(17, 9), quality=90, subsampling=2)
    add("large_320x200", pattern(320, 200), quality=80)
    for o in (3, 6, 8):
        add(f"exif_orientation_{o}", pattern(30, 20), quality=95, subsampling=0, exif=exif_with_orientation(o))

    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")

    good = open(os.path.join(OUT, "baseline_420.jpg"), "rb").read()
    bad = os.path.join(HERE, "jpeg_bad")
    os.makedirs(bad, exist_ok=True)
    with open(os.path.join(bad, "truncated_header.jpg"), "wb") as f:
        f.write(good[:100])
    with open(os.path.join(bad, "truncated_data.jpg"), "wb") as f:
        f.write(good[: len(good) * 2 // 3])
    print("JPEG fixtures written to", OUT)


if __name__ == "__main__":
    main()
