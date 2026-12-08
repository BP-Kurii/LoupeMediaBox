#!/usr/bin/env python3
"""Generates the WebP test fixtures in tests/data/webp (needs Pillow with libwebp, dev only).

libwebp (via Pillow) encodes the files and decodes the reference pixels.
Animated files store every composed frame as <name>.f<N>.rgba.
Run: python3 tests/data/generate_webp_fixtures.py   (the output is committed)
"""
import os
from PIL import Image, ImageSequence

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "webp")


def photo(w, h, mode="RGB"):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), (x * y + x // 3) % 256, (x * 9 + y * 13) % 256)
    return im.convert(mode)


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add(name, save):
        path = os.path.join(OUT, name + ".webp")
        save(path)
        im = Image.open(path)
        frames = [f.convert("RGBA") for f in ImageSequence.Iterator(im)]
        for i, f in enumerate(frames):
            with open(os.path.join(OUT, f"{name}.f{i}.rgba"), "wb") as fh:
                fh.write(f.tobytes())
        lines.append(f"{name}.webp {frames[0].width} {frames[0].height} {len(frames)}")

    rgb = photo(67, 45)
    for method in range(7):
        add(f"lossless_m{method}", lambda p, m=method: rgb.save(p, lossless=True, method=m, quality=100))
    add("lossless_alpha", lambda p: photo(67, 45, "RGBA").save(p, lossless=True, method=4))
    for colors in (2, 3, 4, 16, 200):
        q = photo(53, 31).quantize(colors).convert("RGB")
        add(f"lossless_palette{colors}", lambda p, q=q: q.save(p, lossless=True, method=6))
    add("lossless_1x1", lambda p: photo(1, 1).save(p, lossless=True))
    big = photo(300, 200)
    add("lossless_300x200", lambda p: big.save(p, lossless=True, method=5))

    # lossy (VP8): qualities, methods, odd sizes, alpha
    for q in (5, 50, 90, 100):
        add(f"lossy_q{q}", lambda p, q=q: rgb.save(p, quality=q, method=4))
    for method in (0, 6):
        add(f"lossy_m{method}", lambda p, m=method: rgb.save(p, quality=75, method=m))
    add("lossy_odd_17x9", lambda p: photo(17, 9).save(p, quality=80))
    add("lossy_300x200", lambda p: big.save(p, quality=70))
    add("lossy_alpha", lambda p: photo(67, 45, "RGBA").save(p, quality=80))

    frames = []
    for i, color in enumerate([(255, 0, 0, 255), (0, 200, 0, 160), (0, 0, 255, 255)]):
        f = Image.new("RGBA", (24, 16), (0, 0, 0, 0))
        for y in range(3 + i * 3, 11 + i * 2):
            for x in range(2 + i * 5, 11 + i * 4):
                f.putpixel((x, y), color)
        frames.append(f)
    add("anim_lossless", lambda p: frames[0].save(p, save_all=True, append_images=frames[1:], duration=[100, 200, 300],
                                                  loop=0, lossless=True))

    with open(os.path.join(OUT, "manifest.txt"), "w") as fh:
        fh.write("\n".join(lines) + "\n")
    print("WebP fixtures written to", OUT)


if __name__ == "__main__":
    main()
