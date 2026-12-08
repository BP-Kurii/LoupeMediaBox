#!/usr/bin/env python3
"""Generates the GIF test fixtures in tests/data/gif (needs Pillow, dev only).

Pillow encodes the files and decodes the reference pixels (an independent
decoder). Animated files store every composed frame as <name>.f<N>.rgba.
Run: python3 tests/data/generate_gif_fixtures.py   (the output is committed)
"""
import os
from PIL import Image, ImageSequence

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "gif")


def photo(w, h):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // (w - 1), (y * 255) // (h - 1), (x * y) % 256)
    return im


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add(name, save):
        path = os.path.join(OUT, name + ".gif")
        save(path)
        im = Image.open(path)
        frames = [f.convert("RGBA") for f in ImageSequence.Iterator(im)]
        for i, f in enumerate(frames):
            with open(os.path.join(OUT, f"{name}.f{i}.rgba"), "wb") as fh:
                fh.write(f.tobytes())
        lines.append(f"{name}.gif {frames[0].width} {frames[0].height} {len(frames)}")

    q = photo(61, 37).quantize(256)
    add("photo_256", lambda p: q.save(p))
    add("photo_256_interlaced", lambda p: q.save(p, interlace=True))
    small = photo(33, 21).quantize(4)
    add("four_colors", lambda p: small.save(p))
    t = photo(30, 20).quantize(16)
    add("transparent", lambda p: t.save(p, transparency=3))

    # animation: frames with different disposal methods and local palettes
    def anim(p, disposal):
        frames = []
        for i, color in enumerate([(255, 0, 0), (0, 200, 0), (0, 0, 255)]):
            f = Image.new("RGBA", (24, 16), (0, 0, 0, 0))
            for y in range(4 + i * 3, 12 + i * 2):
                for x in range(3 + i * 5, 12 + i * 4):
                    f.putpixel((x, y), color + (255,))
            frames.append(f)
        frames[0].save(p, save_all=True, append_images=frames[1:], duration=[100, 200, 300], loop=0, disposal=disposal)

    add("anim_keep", lambda p: anim(p, 1))
    add("anim_background", lambda p: anim(p, 2))

    with open(os.path.join(OUT, "manifest.txt"), "w") as fh:
        fh.write("\n".join(lines) + "\n")
    print("GIF fixtures written to", OUT)


if __name__ == "__main__":
    main()
