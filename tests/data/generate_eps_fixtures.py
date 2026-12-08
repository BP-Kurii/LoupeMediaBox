#!/usr/bin/env python3
"""Generates the EPS fixtures in tests/data/eps (dev only; needs Pillow and
Ghostscript).

- shapes.eps: rendered by the Ghostscript command line exactly as the
  library calls it (reference shapes.gs.rgba, 96 dpi, cropped).
- epsi1.eps / epsi8.eps: EPSI hex previews (1 and 8 bit, 0 = white as in
  Ghostscript's ps2epsi.ps); expected pixels computed here.
- dos_tiff.eps: DOS EPS binary header with a TIFF preview made by Pillow.
- nopreview.eps: no preview (an error without Ghostscript).
Run: python3 tests/data/generate_eps_fixtures.py
"""
import io
import os
import struct
import subprocess
import tempfile
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "eps")

SHAPES = b"""%!PS-Adobe-3.0 EPSF-3.0
%%BoundingBox: 0 0 120 90
%%EndComments
0.9 0.2 0.1 setrgbcolor
10 10 50 40 rectfill
0 0.4 0.8 setrgbcolor
newpath 85 45 30 0 360 arc fill
0 setgray 3 setlinewidth
newpath 10 80 moveto 40 60 80 85 110 70 curveto stroke
/Helvetica findfont 14 scalefont setfont
12 62 moveto (EPS) show
showpage
%%EOF
"""


def epsi(w, h, depth, values, ps_body=b"0 0 1 1 rectfill\n"):
    """values: rows of samples 0..2^depth-1 (0 = white)."""
    lines = []
    for row in values:
        bits = ""
        for v in row:
            bits += format(v, f"0{depth}b")
        bits += "0" * (-len(bits) % 8)
        hexs = "".join(f"{int(bits[i:i + 8], 2):02X}" for i in range(0, len(bits), 8))
        lines.append("%" + hexs)
    head = f"%!PS-Adobe-3.0 EPSF-3.0\n%%BoundingBox: 0 0 {w} {h}\n%%EndComments\n"
    head += f"%%BeginPreview: {w} {h} {depth} {len(lines)}\n" + "\n".join(lines) + "\n%%EndPreview\n"
    exp = Image.new("RGBA", (w, h))
    m = (1 << depth) - 1
    exp.putdata([(255 - v * 255 // m,) * 3 + (255,) for row in values for v in row])
    return head.encode() + ps_body + b"%%EOF\n", exp


def main():
    os.makedirs(OUT, exist_ok=True)

    def save(name, data, exp=None):
        with open(os.path.join(OUT, name), "wb") as fh:
            fh.write(data)
        if exp is not None:
            with open(os.path.join(OUT, name.rsplit(".", 1)[0] + ".rgba"), "wb") as fh:
                fh.write(exp.tobytes())
            print(f"  {name}: {exp.width}x{exp.height}")

    save("shapes.eps", SHAPES)
    tmp = tempfile.mkdtemp()
    png = os.path.join(tmp, "out.png")
    subprocess.run(["gs", "-q", "-dSAFER", "-dBATCH", "-dNOPAUSE", "-dEPSCrop", "-dFirstPage=1", "-dLastPage=1", "-sDEVICE=pngalpha",
                    "-r96", "-dTextAlphaBits=4", "-dGraphicsAlphaBits=4", f"-sOutputFile={png}", "-f", os.path.join(OUT, "shapes.eps")],
                   check=True)
    ref = Image.open(png).convert("RGBA")
    with open(os.path.join(OUT, "shapes.gs.rgba"), "wb") as fh:
        fh.write(ref.tobytes())
    print(f"  shapes.eps (Ghostscript {ref.width}x{ref.height})")

    w, h = 13, 7
    save("epsi1.eps", *epsi(w, h, 1, [[(x + y) % 2 if x < 9 else 1 for x in range(w)] for y in range(h)]))
    save("epsi8.eps", *epsi(w, h, 8, [[(x * 19 + y * 7) % 256 for x in range(w)] for y in range(h)]))

    prev = Image.new("RGB", (24, 16))
    prev.putdata([(x * 10, y * 15, 128) for y in range(16) for x in range(24)])
    tb = io.BytesIO()
    prev.save(tb, "TIFF")
    tiff = tb.getvalue()
    ps = SHAPES
    header = struct.pack("<4sIIIIIIH", b"\xC5\xD0\xD3\xC6", 30, len(ps), 0, 0, 30 + len(ps), len(tiff), 0xFFFF)
    save("dos_tiff.eps", header + ps + tiff, prev.convert("RGBA"))
    save("nopreview.eps", b"%!PS-Adobe-3.0 EPSF-3.0\n%%BoundingBox: 0 0 10 10\n0 0 5 5 rectfill\n%%EOF\n")
    print("EPS fixtures written to", OUT)


if __name__ == "__main__":
    main()
