#!/usr/bin/env python3
"""Draws the toolbox icon of the .NET controls (a picture with a play button: images and video).

Writes LoupeMediaBoxControl.bmp (16x16, 24-bit, magenta = transparent, for WinForms'
ToolboxBitmap) and the WPF/Avalonia PNGs (16x16 and 32x32 with alpha). Stdlib only.

    python3 tools/dotnet/make_toolbox_icons.py
"""

import math
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DOTNET = ROOT / "adapters/dotnet"


def draw(n):
    """RGBA pixels (rows of tuples) of the icon at n x n, drawn with 4x4 supersampling."""
    s = n / 16.0
    fx0, fy0, fx1, fy1, border = 1.0 * s, 2.0 * s, 14.0 * s, 13.0 * s, 1.0 * s
    bx, by, br = 12.0 * s, 12.0 * s, 3.9 * s  # the play badge

    def in_triangle(x, y):
        # pointing right: (10.7, 10.3), (10.7, 13.7), (13.9, 12.0)
        ax, cx_, cy_ = 10.7 * s, 13.9 * s, 12.0 * s
        if x < ax:
            return False
        half = (1.7 * s) * (1 - (x - ax) / (cx_ - ax))
        return abs(y - cy_) <= half and x <= cx_

    def sample(x, y):
        db = math.hypot(x - bx, y - by)
        if db <= br:                        # the play badge: a ring, a blue disc, a white triangle
            if in_triangle(x, y):
                return (255, 255, 255, 255)
            if db > br - 0.8 * s:
                return (255, 255, 255, 255)
            return (30, 110, 210, 255)
        if fx0 <= x <= fx1 and fy0 <= y <= fy1:
            if x < fx0 + border or x > fx1 - border or y < fy0 + border or y > fy1 - border:
                return (70, 76, 86, 255)    # the frame
            if math.hypot(x - 4.6 * s, y - 5.2 * s) < 1.4 * s:
                return (255, 205, 60, 255)  # sun
            if y > 9.2 * s - 2.4 * s * math.sin((x - 2.0 * s) / (3.4 * s)):
                return (70, 160, 80, 255)   # hill
            return (130, 190, 240, 255)     # sky
        return (0, 0, 0, 0)

    k = 4
    rows = []
    for py in range(n):
        row = []
        for px in range(n):
            acc = [0, 0, 0, 0]
            for sy in range(k):
                for sx in range(k):
                    c = sample(px + (sx + 0.5) / k, py + (sy + 0.5) / k)
                    a = c[3]
                    acc[0] += c[0] * a
                    acc[1] += c[1] * a
                    acc[2] += c[2] * a
                    acc[3] += a
            a = acc[3] / (k * k)
            if acc[3] == 0:
                row.append((0, 0, 0, 0))
            else:
                row.append((round(acc[0] / acc[3]), round(acc[1] / acc[3]), round(acc[2] / acc[3]), round(a)))
        rows.append(row)
    return rows


def png(rows):
    n = len(rows)
    raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in rows)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def bmp(rows):
    """24-bit BMP; pixels under half coverage become magenta (the transparent color)."""
    n = len(rows)
    stride = (n * 3 + 3) & ~3
    data = bytearray()
    for row in reversed(rows):  # bottom-up
        line = bytearray()
        for r, g, b, a in row:
            if a < 128:
                line += bytes((255, 0, 255))
            else:  # over white where partly covered
                f = a / 255.0
                line += bytes((round(b * f + 255 * (1 - f)), round(g * f + 255 * (1 - f)), round(r * f + 255 * (1 - f))))
        data += line + b"\0" * (stride - len(line))
    header = struct.pack("<2sIHHI", b"BM", 54 + len(data), 0, 0, 54)
    info = struct.pack("<IiiHHIIiiII", 40, n, n, 1, 24, 0, len(data), 2835, 2835, 0, 0)
    # the top-left pixel decides the transparent color in MakeTransparent: keep it magenta
    return header + info + bytes(data)


def main():
    small, large = draw(16), draw(32)
    (DOTNET / "LoupeMediaBox.WinForms/LoupeMediaBoxControl.bmp").write_bytes(bmp(small))
    for name, rows in (("LoupeMediaBoxControl.Icon.16x16.png", small), ("LoupeMediaBoxControl.Icon.32x32.png", large)):
        (DOTNET / "LoupeMediaBox.Wpf" / name).write_bytes(png(rows))
    print("written")


if __name__ == "__main__":
    main()
