#!/usr/bin/env python3
"""Generates the TIFF test fixtures in tests/data/tiff (needs Pillow, dev only).

Pillow writes the common variants and decodes the reference pixels. Tiled and
planar files are written by hand here (Pillow can't write them); their
reference pixels come from the source data.
Run: python3 tests/data/generate_tiff_fixtures.py   (the output is committed)
"""
import os
import struct
import zlib

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "tiff")


def photo(w, h, mode="RGB"):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // (w - 1), (y * 255) // (h - 1), (x * y) % 256, (x * 11 + y * 5) % 256)
    return im.convert(mode)


def write_tiff(path, w, h, spp, data_chunks, tile=None, planar=1, compression=1, extra=None):
    """Minimal little-endian TIFF writer (8-bit). data_chunks: list of bytes, in file order."""
    out = bytearray(b"II*\0\0\0\0\0")
    offsets, counts = [], []
    for c in data_chunks:
        payload = zlib.compress(c) if compression == 8 else c
        offsets.append(len(out))
        counts.append(len(payload))
        out += payload
        if len(out) % 2:
            out += b"\0"
    def arr(vals, fmt):
        nonlocal out
        at = len(out)
        out += b"".join(struct.pack("<" + fmt, v) for v in vals)
        if len(out) % 2:
            out += b"\0"
        return at
    bps_at = arr([8] * spp, "H")
    off_at = arr(offsets, "I")
    cnt_at = arr(counts, "I")
    entries = [(256, 4, 1, w), (257, 4, 1, h), (258, 3, spp, bps_at), (259, 3, 1, compression),
               (262, 3, 1, 2 if spp >= 3 else 1), (277, 3, 1, spp), (284, 3, 1, planar)]
    if tile:
        entries += [(322, 3, 1, tile[0]), (323, 3, 1, tile[1]), (324, 4, len(offsets), off_at), (325, 4, len(counts), cnt_at)]
    else:
        entries += [(273, 4, len(offsets), off_at), (278, 4, 1, h), (279, 4, len(counts), cnt_at)]
    if extra is not None:
        entries.append((338, 3, 1, extra))
    entries.sort()
    ifd = len(out)
    out[4:8] = struct.pack("<I", ifd)
    out += struct.pack("<H", len(entries))
    for tag, typ, count, value in entries:
        if typ == 3 and count == 1:
            out += struct.pack("<HHIHH", tag, typ, count, value, 0)
        else:
            out += struct.pack("<HHII", tag, typ, count, value)
    out += struct.pack("<I", 0)
    with open(path, "wb") as f:
        f.write(out)


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add_pil(name, im, **save):
        path = os.path.join(OUT, name + ".tif")
        im.save(path, **save)
        ref = Image.open(path)
        ref.load()
        ref = ref.convert("RGBA")
        with open(os.path.join(OUT, name + ".rgba"), "wb") as f:
            f.write(ref.tobytes())
        lines.append(f"{name}.tif {ref.width} {ref.height}")

    rgb = photo(41, 27)
    for comp in (None, "tiff_lzw", "tiff_deflate", "tiff_adobe_deflate", "packbits", "jpeg"):
        add_pil(f"rgb_{comp or 'none'}", rgb, compression=comp) if comp != "jpeg" else add_pil("rgb_jpeg", rgb, compression="jpeg", quality=95)
    add_pil("rgba_lzw", photo(41, 27, "RGBA"), compression="tiff_lzw")
    add_pil("gray_deflate", photo(41, 27, "L"), compression="tiff_deflate")
    add_pil("bilevel", photo(41, 27, "1"), compression=None)
    add_pil("bilevel_packbits", photo(41, 27, "1"), compression="packbits")
    add_pil("palette", photo(41, 27).quantize(64), compression="tiff_lzw")
    add_pil("cmyk", photo(41, 27, "CMYK"), compression=None)
    # 16-bit gray: real 16-bit values (x257); Pillow clips instead of scaling when converting
    # I;16 to RGBA, so the reference comes from the 8-bit source.
    g8 = photo(41, 27, "L")
    g16 = Image.frombytes("I;16", g8.size, b"".join(struct.pack("<H", v * 257) for v in g8.tobytes()))
    g16.save(os.path.join(OUT, "gray16.tif"))
    with open(os.path.join(OUT, "gray16.rgba"), "wb") as f:
        f.write(g8.convert("RGBA").tobytes())
    lines.append(f"gray16.tif {g8.width} {g8.height}")

    # hand-written: tiled (16x16 tiles) and planar RGB
    src = photo(40, 24)
    raw = src.tobytes()
    w, h = src.size
    tiles = []
    for ty in range(0, h, 16):
        for tx in range(0, w, 16):
            t = bytearray()
            for y in range(ty, ty + 16):
                for x in range(tx, tx + 16):
                    t += bytes(raw[(y * w + x) * 3:(y * w + x) * 3 + 3]) if x < w and y < h else b"\0\0\0"
            tiles.append(bytes(t))
    write_tiff(os.path.join(OUT, "tiled_deflate.tif"), w, h, 3, tiles, tile=(16, 16), compression=8)
    planes = [bytes(raw[i::3]) for i in range(3)]
    write_tiff(os.path.join(OUT, "planar.tif"), w, h, 3, planes, planar=2)
    for name in ("tiled_deflate", "planar"):
        with open(os.path.join(OUT, name + ".rgba"), "wb") as f:
            f.write(src.convert("RGBA").tobytes())
        lines.append(f"{name}.tif {w} {h}")

    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("TIFF fixtures written to", OUT)


if __name__ == "__main__":
    main()
