#!/usr/bin/env python3
"""Generates the layered PSD fixtures in tests/data/psd_layers (dev only; needs
Pillow and GIMP 2.10 on PATH).

1. A small writer below makes layered files with exactly known content: offsets,
   opacity, blend modes, a hidden layer, groups (pass-through and isolated), a
   layer mask with its own place and default color, a disabled mask, a clipping
   mask, a Unicode name (luni), an adjustment layer, RLE / ZIP / ZIP+prediction
   channels, 16 bit (Lr16 block) and PSB.
2. GIMP builds a layered image with Script-Fu and saves it as PSD (an
   independent writer); it also exports every layer and the flattened picture.

manifest.json: per file the layers (bottom to top, as in the file) with their
fields; pixels in <stem>.<index>.rgba (straight RGBA), masks in
<stem>.<index>.mask (gray); "composite": a reference of the whole picture.
Run: python3 tests/data/generate_psd_layer_fixtures.py
"""
import json
import os
import struct
import subprocess
import tempfile
import zlib
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "psd_layers")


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


def to_depth(plane, depth):
    return plane if depth == 8 else b"".join(struct.pack(">H", v * 257) for v in plane)


def predict(data, w, h, depth):
    out = bytearray()
    bpr = w * depth // 8
    for y in range(h):
        row = data[y * bpr:(y + 1) * bpr]
        if depth == 8:
            out += bytes([row[0]] + [(row[x] - row[x - 1]) & 255 for x in range(1, w)])
        else:
            vals = [struct.unpack(">H", row[2 * x:2 * x + 2])[0] for x in range(w)]
            out += b"".join(struct.pack(">H", (vals[x] - (vals[x - 1] if x else 0)) & 0xFFFF) for x in range(w))
    return bytes(out)


def channel(plane, w, h, depth, comp, psb):
    """compression + data of one channel"""
    data = to_depth(plane, depth)
    bpr = w * depth // 8
    if comp == 0:
        body = data
    elif comp == 1:
        rows = [packbits(data[y * bpr:(y + 1) * bpr]) for y in range(h)]
        body = b"".join(struct.pack(">I" if psb else ">H", len(r)) for r in rows) + b"".join(rows)
    elif comp == 2:
        body = zlib.compress(data)
    else:
        body = zlib.compress(predict(data, w, h, depth))
    return struct.pack(">H", comp) + body


def block(key, data, psb=False):
    long = psb and key in (b"LMsk", b"Lr16", b"Lr32", b"Layr")
    if len(data) % 2:
        data += b"\0"
    return b"8BIM" + key + (struct.pack(">Q", len(data)) if long else struct.pack(">I", len(data))) + data


def pascal4(name):
    b = name.encode("latin-1", "replace")[:255]
    s = bytes((len(b),)) + b
    while len(s) % 4:
        s += b"\0"
    return s


def layer_info(layers, depth, psb):
    recs = b""
    data = b""
    for L in layers:
        kind = L.get("kind", "image")
        im = L.get("rgba")
        left, top = L.get("left", 0), L.get("top", 0)
        w, h = (im.width, im.height) if im else (0, 0)
        comp = L.get("comp", 1)
        chs = []
        if im:
            for cid, band in ((-1, 3), (0, 0), (1, 1), (2, 2)):
                chs.append((cid, channel(im.getchannel(band).tobytes(), w, h, depth, comp, psb)))
        else:
            for cid in (-1, 0, 1, 2):
                chs.append((cid, struct.pack(">H", 0)))
        mask = L.get("mask")
        if mask:
            mim = mask["gray"]
            chs.append((-2, channel(mim.tobytes(), mim.width, mim.height, depth, comp, psb)))
        rec = struct.pack(">iiiiH", top, left, top + h, left + w, len(chs))
        for cid, d in chs:
            rec += struct.pack(">hQ" if psb else ">hI", cid, len(d))
        flags = 0x02 if L.get("hidden") else 0
        rec += b"8BIM" + L.get("key", "norm").encode() + bytes((L.get("opacity", 255), 1 if L.get("clipping") else 0, flags, 0))
        if mask:
            mt, ml = mask["top"], mask["left"]
            md = struct.pack(">iiiiBBxx", mt, ml, mt + mask["gray"].height, ml + mask["gray"].width, mask["default"], 0x02 if mask.get("disabled") else 0)
        else:
            md = b""
        extra = struct.pack(">I", len(md)) + md + struct.pack(">I", 0) + pascal4(L.get("pascal", L["name"]))
        if L.get("unicode", True):
            u = L["name"].encode("utf-16-be")
            extra += block(b"luni", struct.pack(">I", len(u) // 2) + u)
        if kind in ("group", "divider"):
            t = 3 if kind == "divider" else 1
            extra += block(b"lsct", struct.pack(">I", t) + (b"8BIM" + L.get("key", "pass").encode() if kind == "group" else b""))
        if L.get("special"):
            extra += block(L["special"].encode(), b"\0" * 8)
        for k, d in L.get("blocks", ()):  # more additional layer info (lfx2, iOpa, ...)
            extra += block(k, d)
        rec += struct.pack(">I", len(extra)) + extra
        recs += rec
        data += b"".join(d for _, d in chs)
    info = struct.pack(">h", len(layers)) + recs + data
    while len(info) % (4 if psb else 2):
        info += b"\0"
    return info


def layered_psd(w, h, layers, composite, depth=8, psb=False, lr16=False, resources=b"", tail=b""):
    """resources: image resource blocks; tail: global additional layer info after the layers (Patt, ...)."""
    if lr16:  # 16-bit: the layers in an Lr16 block, the plain layer info empty
        info = layer_info(layers, depth, psb)
        section = (struct.pack(">Q", 0) if psb else struct.pack(">I", 0)) + struct.pack(">I", 0) + block(b"Lr16", info, psb)
    else:
        info = layer_info(layers, depth, psb)
        section = (struct.pack(">Q", len(info)) if psb else struct.pack(">I", len(info))) + info + struct.pack(">I", 0) + tail
    out = bytearray(b"8BPS" + struct.pack(">H", 2 if psb else 1) + b"\0" * 6 + struct.pack(">HIIHH", 3, h, w, depth, 3))
    out += struct.pack(">I", 0) + struct.pack(">I", len(resources)) + resources
    out += (struct.pack(">Q", len(section)) if psb else struct.pack(">I", len(section))) + section
    rgb = composite.convert("RGB")
    out += struct.pack(">H", 0)
    for i in range(3):
        out += to_depth(rgb.getchannel(i).tobytes(), depth)
    return bytes(out)


def pattern(w, h, seed, alpha=None):
    im = Image.new("RGBA", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            a = 255 if alpha is None else alpha(x, y)
            px[x, y] = ((x * 23 + seed * 50) % 256, (y * 31 + seed * 20) % 256, ((x ^ y) * 9 + seed) % 256, a)
    return im


def write_case(manifest, stem, data, layers, composite):
    with open(os.path.join(OUT, stem + ".psd" if not stem.endswith("_psb") else stem[:-4] + ".psb"), "wb") as fh:
        fh.write(data)
    entries = []
    for i, L in enumerate(layers):
        e = {"kind": L.get("kind", "image"), "name": L["name"], "left": L.get("left", 0), "top": L.get("top", 0),
             "visible": not L.get("hidden"), "opacity": L.get("opacity", 255), "key": L.get("key", "pass" if L.get("kind") == "group" else "norm"),
             "clipping": bool(L.get("clipping")), "special": L.get("special", "")}
        if L.get("rgba"):
            e["width"], e["height"] = L["rgba"].size
            with open(os.path.join(OUT, f"{stem}.{i}.rgba"), "wb") as fh:
                fh.write(L["rgba"].tobytes())
        m = L.get("mask")
        if m:
            e["mask"] = {"left": m["left"], "top": m["top"], "width": m["gray"].width, "height": m["gray"].height,
                         "default": m["default"], "disabled": bool(m.get("disabled"))}
            with open(os.path.join(OUT, f"{stem}.{i}.mask"), "wb") as fh:
                fh.write(m["gray"].tobytes())
        entries.append(e)
    manifest[stem] = {"file": os.path.basename(stem if not stem.endswith("_psb") else stem[:-4]) + (".psb" if stem.endswith("_psb") else ".psd"),
                      "width": composite.width, "height": composite.height, "layers": entries}


# ---- GIMP ----
def gimp_case(manifest, tmp):
    W, H = 48, 32
    srcs = {
        "bg": pattern(W, H, 1),
        "offset": pattern(17, 11, 2, lambda x, y: (x * 15) % 256),
        "mul": pattern(14, 14, 3),
        "masked": pattern(20, 16, 4),
        "hidden": pattern(10, 10, 5),
        "inner": pattern(12, 9, 6, lambda x, y: 255 if (x + y) % 3 else 90),
    }
    paths = {}
    for k, im in srcs.items():
        p = os.path.join(tmp, k + ".png")
        im.save(p)
        paths[k] = p
    psd = os.path.join(OUT, "gimp_layers.psd")
    out_dir = tmp
    sf = f'''
(let* ((img (car (gimp-image-new {W} {H} RGB)))
       (bg (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['bg']}")))
       (off (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['offset']}")))
       (mul (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['mul']}")))
       (msk (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['masked']}")))
       (hid (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['hidden']}")))
       (grp (car (gimp-layer-group-new img)))
       (inn (car (gimp-file-load-layer RUN-NONINTERACTIVE img "{paths['inner']}"))))
  ; (legacy modes blend in perceptual sRGB like Photoshop; GIMP 2.10's new ones blend in linear light)
  (for-each (lambda (l) (gimp-layer-set-mode l LAYER-MODE-NORMAL-LEGACY)) (list bg off msk hid inn))
  (gimp-image-insert-layer img bg 0 0)
  (gimp-item-set-name bg "Background")
  (gimp-image-insert-layer img off 0 0)
  (gimp-item-set-name off "Offset")
  (gimp-layer-set-offsets off 5 4)
  (gimp-layer-set-opacity off 70)
  (gimp-image-insert-layer img mul 0 0)
  (gimp-item-set-name mul "Multiply")
  (gimp-layer-set-offsets mul 26 12)
  (gimp-layer-set-mode mul LAYER-MODE-MULTIPLY-LEGACY)
  (gimp-image-insert-layer img msk 0 0)
  (gimp-item-set-name msk "Masked")
  (gimp-layer-set-offsets msk 12 10)
  (let ((m (car (gimp-layer-create-mask msk ADD-MASK-WHITE))))
    (gimp-layer-add-mask msk m)
    (gimp-image-select-rectangle img CHANNEL-OP-REPLACE 15 12 8 6)
    (gimp-context-set-foreground '(0 0 0))
    (gimp-drawable-edit-fill m FILL-FOREGROUND)
    (gimp-selection-none img))
  (gimp-image-insert-layer img hid 0 0)
  (gimp-item-set-name hid "Hidden")
  (gimp-item-set-visible hid FALSE)
  (gimp-image-insert-layer img grp 0 0)
  (gimp-item-set-name grp "Group")
  (gimp-layer-set-mode grp LAYER-MODE-PASS-THROUGH)
  (gimp-image-insert-layer img inn grp 0)
  (gimp-item-set-name inn "Inner")
  (gimp-layer-set-offsets inn 30 2)
  (file-psd-save RUN-NONINTERACTIVE img bg "{psd}" "{psd}" 1 0)
  (gimp-file-save RUN-NONINTERACTIVE img (car (gimp-image-merge-visible-layers (car (gimp-image-duplicate img)) CLIP-TO-IMAGE)) "{out_dir}/flat.png" "{out_dir}/flat.png"))
'''
    r = subprocess.run(["gimp", "-i", "-n", "-d", "-f", "-b", sf, "-b", "(gimp-quit 0)"], capture_output=True, text=True, timeout=600)
    if not os.path.exists(psd):
        raise SystemExit("GIMP did not write the layered PSD:\n" + r.stderr[-2000:])
    flat = Image.open(os.path.join(out_dir, "flat.png")).convert("RGBA")
    flat.save(os.path.join(OUT, "gimp_layers.composite.png"))
    with open(os.path.join(OUT, "gimp_layers.composite.rgba"), "wb") as fh:
        fh.write(flat.tobytes())
    # expected layers in file order (bottom to top); GIMP writes a group as divider .. children .. group
    exp = [("Background", srcs["bg"], 0, 0, True, 255, "norm"), ("Offset", srcs["offset"], 5, 4, True, round(0.70 * 255), "norm"),
           ("Multiply", srcs["mul"], 26, 12, True, 255, "mul "), ("Masked", srcs["masked"], 12, 10, True, 255, "norm"),
           ("Hidden", srcs["hidden"], 0, 0, False, 255, "norm")]
    entries = []
    for i, (name, im, l, t, vis, op, key) in enumerate(exp):
        with open(os.path.join(OUT, f"gimp_layers.{len(entries)}.rgba"), "wb") as fh:
            fh.write(im.tobytes())
        entries.append({"kind": "image", "name": name, "left": l, "top": t, "visible": vis, "opacity": op, "key": key,
                        "width": im.width, "height": im.height, "clipping": False, "special": "", "gimp": True})
    entries.append({"kind": "divider", "name": "", "gimp": True})
    with open(os.path.join(OUT, f"gimp_layers.{len(entries)}.rgba"), "wb") as fh:
        fh.write(srcs["inner"].tobytes())
    entries.append({"kind": "image", "name": "Inner", "left": 30, "top": 2, "visible": True, "opacity": 255, "key": "norm",
                    "width": 12, "height": 9, "clipping": False, "special": "", "gimp": True})
    entries.append({"kind": "group", "name": "Group", "gimp": True})
    manifest["gimp_layers"] = {"file": "gimp_layers.psd", "width": W, "height": H, "layers": entries, "composite": "gimp_layers.composite.rgba",
                               "masked": {"index": 3, "hole": [15, 12, 8, 6]}}


def main():
    os.makedirs(OUT, exist_ok=True)
    manifest = {}
    W, H = 40, 30
    bg = pattern(W, H, 0)
    mask = Image.new("L", (12, 8))
    mask.putdata([(x * 21 + y * 7) % 256 for y in range(8) for x in range(12)])
    layers = [
        {"name": "Background", "rgba": bg, "comp": 1},
        {"name": "Offset", "rgba": pattern(15, 10, 1, lambda x, y: (x * 17 + 40) % 256), "left": 5, "top": 4, "opacity": 200, "comp": 2},
        {"name": "Multiply", "rgba": pattern(12, 12, 2), "left": 22, "top": 11, "key": "mul ", "comp": 3},
        {"name": "Hidden", "rgba": pattern(6, 6, 3), "left": 1, "top": 1, "hidden": True},
        {"name": "", "kind": "divider"},
        {"name": "Ébène ✓", "pascal": "Ebene", "rgba": pattern(16, 12, 4), "left": 3, "top": 15,
         "mask": {"gray": mask, "left": 6, "top": 17, "default": 255}},
        {"name": "Off mask", "rgba": pattern(8, 8, 5), "left": 25, "top": 2,
         "mask": {"gray": Image.new("L", (4, 4), 0), "left": 26, "top": 3, "default": 0, "disabled": True}},
        {"name": "Group", "kind": "group", "key": "norm", "opacity": 180},
        {"name": "Base", "rgba": pattern(10, 10, 6, lambda x, y: 255 if x < 6 else 0), "left": 28, "top": 18},
        {"name": "Clipped", "rgba": pattern(10, 6, 7), "left": 30, "top": 20, "clipping": True, "key": "scrn"},
        {"name": "Levels", "special": "levl"},
    ]
    write_case(manifest, "layers8", layered_psd(W, H, layers, bg), layers, bg)
    write_case(manifest, "layers16", layered_psd(W, H, layers, bg, depth=16, lr16=True), layers, bg)
    write_case(manifest, "layers8_psb", layered_psd(W, H, layers, bg, psb=True), layers, bg)
    with tempfile.TemporaryDirectory() as tmp:
        gimp_case(manifest, tmp)
    with open(os.path.join(OUT, "manifest.json"), "w") as fh:
        json.dump(manifest, fh, indent=1, ensure_ascii=False)
    print("layered PSD fixtures written to", OUT)


if __name__ == "__main__":
    main()
