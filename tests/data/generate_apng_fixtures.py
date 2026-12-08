#!/usr/bin/env python3
"""Generates the APNG test fixtures in tests/data/apng (needs Pillow, dev only).

Pillow writes the files; ffmpeg decodes the composed reference frames
(<name>.f<N>.rgba). Pillow's APNG reader is not used for references: it
blends "over" frames with paste(mask), which also interpolates alpha and
breaks the spec.
Run: python3 tests/data/generate_apng_fixtures.py   (needs Pillow + ffmpeg)
"""
import os
import subprocess
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "apng")


def frames(n, w=32, h=20, alpha=255):
    out = []
    for i in range(n):
        f = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        for y in range(2 + i * 2, 12 + i):
            for x in range(2 + i * 5, 14 + i * 4):
                f.putpixel((x, y), ((90 * i + x * 5) % 256, (y * 12) % 256, 255 - 60 * i, alpha if (x + y) % 3 else 255))
        out.append(f)
    return out


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add(name, save):
        path = os.path.join(OUT, name + ".png")
        save(path)
        w, h = Image.open(path).size
        raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-fps_mode", "passthrough", "-f", "rawvideo",
                              "-pix_fmt", "rgba", "-"], check=True, capture_output=True).stdout
        n = w * h * 4
        count = len(raw) // n
        for i in range(count):
            with open(os.path.join(OUT, f"{name}.f{i}.rgba"), "wb") as fh:
                fh.write(raw[i * n:(i + 1) * n])
        lines.append(f"{name}.png {w} {h} {count}")

    for disposal in (0, 1, 2):
        for blend in (0, 1):
            fr = frames(4, alpha=140)
            add(f"anim_d{disposal}_b{blend}", lambda p, fr=fr, d=disposal, b=blend: fr[0].save(
                p, save_all=True, append_images=fr[1:], duration=[50, 100, 150, 200], loop=0, disposal=d, blend=b))
    # RGB frames of different content (Pillow crops changed regions into sub-frames)
    rgb = [f.convert("RGB") for f in frames(3)]
    add("anim_rgb", lambda p: rgb[0].save(p, save_all=True, append_images=rgb[1:], duration=80))
    # gray + alpha and interlaced frames
    la = [f.convert("LA") for f in frames(3, alpha=100)]
    add("anim_gray_alpha", lambda p: la[0].save(p, save_all=True, append_images=la[1:], duration=80))
    # a plain PNG is one frame
    add("still", lambda p: frames(1)[0].save(p))

    with open(os.path.join(OUT, "manifest.txt"), "w") as fh:
        fh.write("\n".join(lines) + "\n")
    print("APNG fixtures written to", OUT)


if __name__ == "__main__":
    main()
