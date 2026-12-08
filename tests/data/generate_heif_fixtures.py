#!/usr/bin/env python3
"""Generates the HEIF fixtures in tests/data/heif (dev only; needs Pillow and an ffmpeg with
libx265 and libaom-av1).

HEIC: x265 encodes the images; the HEIF container (ftyp, meta: hdlr, pitm, iinf, iloc, iref,
iprp/ipco/ipma, mdat) is written here: a single image, a 2x2 grid cropped to its output size,
rotation + mirroring, an alpha auxiliary image, an ICC profile (colr prof) and an EXIF item.
AVIF: written by ffmpeg's own muxer (an independent writer).

Expected pixels: ffmpeg decodes each raw coded stream; the container logic (grid placement,
crop, rotation, mirroring, alpha) is applied here in Python.
manifest.txt: "file width height"; pixels in <stem>.rgba (straight RGBA).
Run: python3 tests/data/generate_heif_fixtures.py
"""
import os
import struct
import subprocess
import tempfile
from PIL import Image, ImageCms

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "heif")


def photo(w, h, seed=0):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            px[x, y] = ((x * 255) // max(1, w - 1), (y * 255) // max(1, h - 1), (x * 5 + y * 3 + seed * 70) % 256)
    return im


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-v", "error", "-y", *args], check=True)


def hevc(tmp, im, name, gray=False):
    """x265 still image -> (Annex B bytes, decoded RGBA image)"""
    src = os.path.join(tmp, name + ".png")
    im.save(src)
    raw = os.path.join(tmp, name + ".hevc")
    ffmpeg("-i", src, "-c:v", "libx265", "-x265-params", "log-level=error", "-pix_fmt", "gray" if gray else "yuv420p",
           "-frames:v", "1", "-f", "hevc", raw)
    dec = os.path.join(tmp, name + ".rgba")
    ffmpeg("-i", raw, "-f", "rawvideo", "-pix_fmt", "rgba", dec)
    w, h = im.size
    # x265 pads to a multiple of 8: the decoded size can be larger
    data = open(dec, "rb").read()
    dw = w
    dh = len(data) // (dw * 4)
    return open(raw, "rb").read(), Image.frombytes("RGBA", (dw, dh), data[:dw * dh * 4])


def nals(annexb):
    out, i = [], 0
    starts = []
    while True:
        j = annexb.find(b"\x00\x00\x01", i)
        if j < 0:
            break
        starts.append(j + 3)
        i = j + 3
    for k, s in enumerate(starts):
        e = starts[k + 1] - 3 if k + 1 < len(starts) else len(annexb)
        nal = annexb[s:e].rstrip(b"\x00") if k + 1 < len(starts) else annexb[s:e]
        out.append(nal)
    return out


def box(t, payload):
    return struct.pack(">I", 8 + len(payload)) + t + payload


def fullbox(t, v, flags, payload):
    return box(t, struct.pack(">I", (v << 24) | flags) + payload)


def hvcc(param_nals):
    arrays = b""
    for nt in (32, 33, 34):  # VPS, SPS, PPS
        group = [n for n in param_nals if (n[0] >> 1) & 63 == nt]
        if not group:
            continue
        arrays += bytes((0x80 | nt,)) + struct.pack(">H", len(group)) + b"".join(struct.pack(">H", len(n)) + n for n in group)
    head = bytes((1, 1)) + b"\x60\x00\x00\x00" + b"\x90\x00\x00\x00\x00\x00" + bytes((90,)) + b"\xf0\x00" + bytes((0xfc, 0xfd, 0xf8, 0xf8)) + b"\x00\x00" + bytes((0x0f,))
    return box(b"hvcC", head + bytes((len([n for n in param_nals]) and 3,)) + arrays) if False else box(b"hvcC", head + bytes((len(set((n[0] >> 1) & 63 for n in param_nals if (n[0] >> 1) & 63 in (32, 33, 34))),)) + arrays)


def heic(items, primary, props, assoc, refs, extra_meta=b""):
    """items: list of (id, type, data); props: list of property boxes; assoc: {id: [prop indexes 1-based]};
    refs: list of (type, from, [to])"""
    ftyp = box(b"ftyp", b"heic" + struct.pack(">I", 0) + b"mif1heic")
    hdlr = fullbox(b"hdlr", 0, 0, b"\0\0\0\0pict" + b"\0" * 12 + b"\0")
    pitm = fullbox(b"pitm", 0, 0, struct.pack(">H", primary))
    infes = b"".join(fullbox(b"infe", 2, 0, struct.pack(">HH", i, 0) + t + b"\0") for i, t, _ in items)
    iinf = fullbox(b"iinf", 0, 0, struct.pack(">H", len(items)) + infes)
    iref = fullbox(b"iref", 0, 0, b"".join(box(t, struct.pack(">HH", f, len(to)) + b"".join(struct.pack(">H", x) for x in to)) for t, f, to in refs)) if refs else b""
    ipco = box(b"ipco", b"".join(props))
    entries = b"".join(struct.pack(">HB", i, len(p)) + bytes((0x80 | x if k == 0 else x) for k, x in enumerate(p)) for i, p in sorted(assoc.items()))
    ipma = fullbox(b"ipma", 0, 0, struct.pack(">I", len(assoc)) + entries)
    iprp = box(b"iprp", ipco + ipma)

    def build(offsets):
        locs = b"".join(struct.pack(">HHHII", i, 0, 1, offsets[i], len(d)) for i, _, d in items)  # (no base offset)
        iloc = fullbox(b"iloc", 0, 0, bytes((0x44, 0x00)) + struct.pack(">H", len(items)) + locs)
        meta = fullbox(b"meta", 0, 0, hdlr + pitm + iloc + iinf + iref + iprp + extra_meta)
        return ftyp + meta

    head = build({i: 0 for i, _, _ in items})
    pos = len(head) + 8
    offsets = {}
    for i, _, d in items:
        offsets[i] = pos
        pos += len(d)
    out = build(offsets)
    assert len(out) == len(head)
    return out + box(b"mdat", b"".join(d for _, _, d in items))


def coded(annexb):
    ns = nals(annexb)
    params = [n for n in ns if (n[0] >> 1) & 63 in (32, 33, 34)]
    slices = [n for n in ns if (n[0] >> 1) & 63 not in (32, 33, 34, 35, 39, 40)]
    return params, b"".join(struct.pack(">I", len(n)) + n for n in slices)


def ispe(w, h):
    return fullbox(b"ispe", 0, 0, struct.pack(">II", w, h))


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def add(name, data, expected):
        with open(os.path.join(OUT, name), "wb") as f:
            f.write(data)
        with open(os.path.join(OUT, name.rsplit(".", 1)[0] + ".rgba"), "wb") as f:
            f.write(expected.convert("RGBA").tobytes())
        lines.append(f"{name} {expected.width} {expected.height}")

    with tempfile.TemporaryDirectory() as tmp:
        # 1. a single image
        im = photo(64, 48)
        raw, dec = hevc(tmp, im, "single")
        params, data = coded(raw)
        add("single.heic", heic([(1, b"hvc1", data)], 1, [hvcc(params), ispe(64, 48)], {1: [1, 2]}, []), dec.crop((0, 0, 64, 48)))

        # 2. a 2x2 grid of 64x48 tiles, output 120 x 90 (cropped)
        big = photo(128, 96, 1)
        tiles, exp = [], Image.new("RGBA", (128, 96))
        props = []
        assoc = {}
        for k in range(4):
            tx, ty = (k % 2) * 64, (k // 2) * 48
            raw, dec = hevc(tmp, big.crop((tx, ty, tx + 64, ty + 48)), f"tile{k}")
            params, data = coded(raw)
            tiles.append((10 + k, b"hvc1", data))
            props += [hvcc(params), ispe(64, 48)]
            assoc[10 + k] = [len(props) - 1, len(props)]
            exp.paste(dec.crop((0, 0, 64, 48)), (tx, ty))
        grid = bytes((0, 0, 1, 1)) + struct.pack(">HH", 120, 90)
        props.append(ispe(120, 90))
        assoc[1] = [len(props)]
        add("grid.heic", heic([(1, b"grid", grid)] + tiles, 1, props, assoc, [(b"dimg", 1, [10, 11, 12, 13])]), exp.crop((0, 0, 120, 90)))

        # 3. rotation (irot 1 = 90 degrees counter-clockwise) then mirroring (imir 0: left-right)
        im = photo(64, 48, 2)
        raw, dec = hevc(tmp, im, "turned")
        params, data = coded(raw)
        exp = dec.crop((0, 0, 64, 48)).transpose(Image.ROTATE_90).transpose(Image.FLIP_LEFT_RIGHT)
        add("turned.heic", heic([(1, b"hvc1", data)], 1, [hvcc(params), ispe(64, 48), box(b"irot", bytes((1,))), box(b"imir", bytes((0,)))],
                                {1: [1, 2, 3, 4]}, []), exp)

        # 4. alpha: a gray HEVC auxiliary image, plus an ICC profile and an EXIF item
        im = photo(64, 48, 3)
        alpha = Image.new("L", (64, 48))
        alpha.putdata([(x * 4) % 256 if y % 2 else 255 - (x * 3) for y in range(48) for x in range(64)])
        raw, dec = hevc(tmp, im, "color")
        araw, adec = hevc(tmp, alpha.convert("RGB"), "alpha", gray=True)
        params, data = coded(raw)
        aparams, adata = coded(araw)
        icc = ImageCms.ImageCmsProfile(ImageCms.createProfile("sRGB")).tobytes()
        tiff = b"II*\0" + struct.pack("<I", 8) + struct.pack("<H", 1) + struct.pack("<HHII", 0x010F, 2, 4, 0x00636261) + struct.pack("<I", 0)
        exif = struct.pack(">I", 0) + tiff
        urn = fullbox(b"auxC", 0, 0, b"urn:mpeg:hevc:2015:auxid:1\0")
        props = [hvcc(params), ispe(64, 48), box(b"colr", b"prof" + icc), hvcc(aparams), urn]
        rgba = dec.crop((0, 0, 64, 48)).copy()
        rgba.putalpha(adec.crop((0, 0, 64, 48)).getchannel("G"))
        add("alpha.heic", heic([(1, b"hvc1", data), (2, b"hvc1", adata), (3, b"Exif", exif)], 1, props, {1: [1, 2, 3], 2: [4, 2, 5]},
                               [(b"auxl", 2, [1]), (b"cdsc", 3, [1])]), rgba)

        # 5. AVIF by ffmpeg's muxer
        src = os.path.join(tmp, "avif.png")
        photo(70, 50, 4).save(src)
        avif = os.path.join(tmp, "a.avif")
        ffmpeg("-i", src, "-c:v", "libaom-av1", "-still-picture", "1", "-crf", "20", avif)
        dec = os.path.join(tmp, "a.rgba")
        ffmpeg("-i", avif, "-f", "rawvideo", "-pix_fmt", "rgba", dec)
        add("ffmpeg.avif", open(avif, "rb").read(), Image.frombytes("RGBA", (70, 50), open(dec, "rb").read()))

    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("HEIF fixtures written to", OUT)


if __name__ == "__main__":
    main()
