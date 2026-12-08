#!/usr/bin/env python3
"""Generates tests/data/psd_layers/effects.psd: layers with Photoshop layer effects (dev only;
needs Pillow). A small descriptor writer after Adobe's "Photoshop File Formats Specification"
(Descriptor structure, Object Based Effects Layer Info "lfx2", the CC multi-effects "lmfx",
Patterns "Patt" with a Virtual Memory Array List, image resources 1037/1049 = global light).

The layers (bottom to top):
  0 "Background"  opaque gray, no effects
  1 "Effects"     a white square; every effect of lfx2 with known values (see test_psd_effects.cpp)
  2 "Multi"       a square with lmfx: two drop shadows (the first is shown), fill opacity 40 % (iOpa)
  3 "Old"         lrFX only (the old Photoshop 5/6 format): common state, drop shadow (v2),
                  outer glow (v0), inner glow (v2, inverted), bevel (v2), solid fill
  4 "Broken"      a cut lrFX block (not read: a note)
Run: python3 tests/data/generate_psd_effects_fixtures.py
"""
import os
import struct
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import generate_psd_layer_fixtures as base  # noqa: E402

OUT = base.OUT


# ---- descriptors ----

def uni(s):
    s += "\0"
    return struct.pack(">I", len(s.encode("utf-16-be")) // 2) + s.encode("utf-16-be")


def key(k):
    b = k.encode("ascii")
    return struct.pack(">I", 0) + b if len(b) == 4 else struct.pack(">I", len(b)) + b


def value(v):
    t = v[0]
    if t == "doub":
        return b"doub" + struct.pack(">d", v[1])
    if t == "UntF":
        return b"UntF" + v[1].encode() + struct.pack(">d", v[2])
    if t == "bool":
        return b"bool" + bytes((1 if v[1] else 0,))
    if t == "long":
        return b"long" + struct.pack(">i", v[1])
    if t == "enum":
        return b"enum" + key(v[1]) + key(v[2])
    if t == "TEXT":
        return b"TEXT" + uni(v[1])
    if t == "Objc":
        return b"Objc" + descriptor(v[1], v[2])
    if t == "VlLs":
        return b"VlLs" + struct.pack(">I", len(v[1])) + b"".join(value(x) for x in v[1])
    raise ValueError(t)


def descriptor(cls, items, name=""):
    return uni(name) + key(cls) + struct.pack(">I", len(items)) + b"".join(key(k) + value(v) for k, v in items)


def pct(x):
    return ("UntF", "#Prc", x)


def px(x):
    return ("UntF", "#Pxl", x)


def ang(x):
    return ("UntF", "#Ang", x)


def rgb(r, g, b):
    return ("Objc", "RGBC", [("Rd  ", ("doub", r)), ("Grn ", ("doub", g)), ("Bl  ", ("doub", b))])


def mode(m):
    return ("enum", "BlnM", m)


def contour(name, points):
    return ("Objc", "ShpC", [("Nm  ", ("TEXT", name)),
                             ("Crv ", ("VlLs", [("Objc", "CrPt", [("Hrzn", ("doub", x)), ("Vrtc", ("doub", y))]) for x, y in points]))])


def gradient(colors, opacities):
    return ("Objc", "Grdn", [
        ("Nm  ", ("TEXT", "Custom")), ("GrdF", ("enum", "GrdF", "CstS")), ("Intr", ("doub", 4096.0)),
        ("Clrs", ("VlLs", [("Objc", "Clrt", [("Clr ", c), ("Type", ("enum", "Clry", "UsrS")), ("Lctn", ("long", at)), ("Mdpn", ("long", 50))])
                           for at, c in colors])),
        ("Trns", ("VlLs", [("Objc", "TrnS", [("Opct", pct(o)), ("Lctn", ("long", at)), ("Mdpn", ("long", 50))]) for at, o in opacities])),
    ])


def pattern_ref(name, ident):
    return ("Objc", "Ptrn", [("Nm  ", ("TEXT", name)), ("Idnt", ("TEXT", ident))])


def effects_block(items):
    return struct.pack(">II", 0, 16) + descriptor("null", items)


ALL_EFFECTS = [
    ("Scl ", pct(100.0)),
    ("masterFXSwitch", ("bool", True)),
    ("DrSh", ("Objc", "DrSh", [
        ("enab", ("bool", True)), ("Md  ", mode("Mltp")), ("Clr ", rgb(10, 20, 30)), ("Opct", pct(60.0)),
        ("uglg", ("bool", False)), ("lagl", ang(45.0)), ("Dstn", px(7.0)), ("Ckmt", px(20.0)), ("blur", px(9.0)),
        ("Nose", pct(5.0)), ("AntA", ("bool", True)), ("TrnS", contour("Linear", [(0, 0), (255, 255)])),
        ("layerConceals", ("bool", False))])),
    ("IrSh", ("Objc", "IrSh", [
        ("enab", ("bool", False)), ("Md  ", mode("Nrml")), ("Clr ", ("Objc", "Grsc", [("Gry ", ("doub", 100.0))])),
        ("Opct", pct(30.0)), ("uglg", ("bool", True)), ("lagl", ang(120.0)), ("Dstn", px(3.0)), ("Ckmt", px(10.0)), ("blur", px(4.0))])),
    ("OrGl", ("Objc", "OrGl", [
        ("enab", ("bool", True)), ("Md  ", mode("Scrn")),
        ("Grad", gradient([(0, rgb(255, 0, 0)), (4096, rgb(0, 0, 255))], [(0, 100.0), (4096, 0.0)])),
        ("Opct", pct(80.0)), ("GlwT", ("enum", "BETE", "PrBL")), ("Ckmt", px(15.0)), ("blur", px(12.0)), ("Nose", pct(0.0)),
        ("ShdN", pct(25.0)), ("AntA", ("bool", False)), ("Inpr", pct(60.0)),
        ("TrnS", contour("Smooth", [(0, 0), (128, 200), (255, 255)]))])),
    ("IrGl", ("Objc", "IrGl", [
        ("enab", ("bool", True)), ("Md  ", mode("linearDodge")),
        ("Clr ", ("Objc", "HSBC", [("H   ", ang(120.0)), ("Strt", ("doub", 100.0)), ("Brgh", ("doub", 100.0))])),
        ("Opct", pct(50.0)), ("GlwT", ("enum", "BETE", "SfBL")), ("glwS", ("enum", "IGSr", "SrcC")), ("Ckmt", px(0.0)), ("blur", px(6.0))])),
    ("ebbl", ("Objc", "ebbl", [
        ("enab", ("bool", True)), ("hglM", mode("Scrn")), ("hglC", rgb(255, 255, 200)), ("hglO", pct(70.0)),
        ("sdwM", mode("Mltp")), ("sdwC", rgb(40, 0, 0)), ("sdwO", pct(65.0)), ("bvlT", ("enum", "bvlT", "Slmt")),
        ("bvlS", ("enum", "BESl", "PlEb")), ("uglg", ("bool", True)), ("lagl", ang(30.0)), ("Lald", ang(40.0)),
        ("srgR", pct(250.0)), ("blur", px(8.0)), ("bvlD", ("enum", "BESs", "Out ")), ("Sftn", px(2.0)),
        ("useShape", ("bool", True)), ("MpgS", contour("Cone", [(0, 0), (128, 255), (255, 0)])), ("Inpr", pct(70.0)),
        ("useTexture", ("bool", True)), ("Ptrn", pattern_ref("Tile", "0123-tile")), ("Scl ", pct(200.0)),
        ("textureDepth", pct(-150.0)), ("InvT", ("bool", True)), ("Algn", ("bool", False))])),
    ("ChFX", ("Objc", "ChFX", [
        ("enab", ("bool", True)), ("Md  ", mode("Ovrl")), ("Clr ", rgb(0, 128, 0)), ("Opct", pct(40.0)), ("lagl", ang(-60.0)),
        ("Dstn", px(6.0)), ("blur", px(10.0)), ("Invr", ("bool", False)), ("AntA", ("bool", True))])),
    ("SoFi", ("Objc", "SoFi", [("enab", ("bool", True)), ("Md  ", mode("Clr ")), ("Clr ", rgb(200, 100, 50)), ("Opct", pct(90.0))])),
    ("GrFl", ("Objc", "GrFl", [
        ("enab", ("bool", True)), ("Md  ", mode("SftL")), ("Opct", pct(75.0)),
        ("Grad", gradient([(0, rgb(0, 0, 0)), (2048, rgb(255, 255, 255)), (4096, rgb(0, 0, 0))], [(0, 100.0), (4096, 50.0)])),
        ("Angl", ang(30.0)), ("Type", ("enum", "GrdT", "Dmnd")), ("Rvrs", ("bool", True)), ("Dthr", ("bool", True)),
        ("Scl ", pct(80.0)), ("Algn", ("bool", False)),
        ("Ofst", ("Objc", "Pnt ", [("Hrzn", pct(10.0)), ("Vrtc", pct(-20.0))]))])),
    ("patternFill", ("Objc", "patternFill", [
        ("enab", ("bool", True)), ("Md  ", mode("Mltp")), ("Opct", pct(55.0)), ("Ptrn", pattern_ref("Tile", "0123-tile")),
        ("Scl ", pct(150.0)), ("Algn", ("bool", True)),
        ("phase", ("Objc", "Pnt ", [("Hrzn", ("doub", 3.0)), ("Vrtc", ("doub", 4.0))]))])),
    ("FrFX", ("Objc", "FrFX", [
        ("enab", ("bool", True)), ("Styl", ("enum", "FStl", "CtrF")), ("PntT", ("enum", "FrFl", "GrFl")), ("Md  ", mode("Nrml")),
        ("Opct", pct(100.0)), ("Sz  ", px(5.0)), ("Clr ", rgb(0, 0, 0)),
        ("Grad", gradient([(0, rgb(255, 255, 0)), (4096, rgb(0, 255, 255))], [(0, 100.0), (4096, 100.0)])),
        ("Angl", ang(90.0)), ("Type", ("enum", "GrdT", "Lnr ")), ("Rvrs", ("bool", False)), ("Scl ", pct(100.0)), ("Algn", ("bool", True))])),
]

MULTI = [
    ("Scl ", pct(100.0)),
    ("masterFXSwitch", ("bool", True)),
    ("dropShadowMulti", ("VlLs", [
        ("Objc", "DrSh", [("enab", ("bool", True)), ("Md  ", mode("Nrml")), ("Clr ", rgb(255, 0, 0)), ("Opct", pct(100.0)),
                          ("uglg", ("bool", True)), ("lagl", ang(120.0)), ("Dstn", px(4.0)), ("Ckmt", px(0.0)), ("blur", px(2.0))]),
        ("Objc", "DrSh", [("enab", ("bool", True)), ("Md  ", mode("Nrml")), ("Clr ", rgb(0, 0, 255)), ("Opct", pct(100.0)),
                          ("uglg", ("bool", True)), ("lagl", ang(120.0)), ("Dstn", px(8.0)), ("Ckmt", px(0.0)), ("blur", px(2.0))]),
    ])),
]


def lrfx_color(r, g, b):
    return struct.pack(">H4H", 0, r * 257, g * 257, b * 257, 0)


def lrfx_block():
    """The old effects block (Adobe's PSD specification, "Effects Layer")."""
    def rec(key, body):
        return b"8BIM" + key + struct.pack(">I", len(body)) + body
    recs = [
        rec(b"cmnS", struct.pack(">IB2x", 0, 1)),
        # drop shadow v2: blur 6, intensity 20, angle 135, distance 7, color, mode, enabled, global, opacity, native color
        rec(b"dsdw", struct.pack(">IIIiI", 2, 6, 20, 135, 7) + lrfx_color(0, 0, 0) + b"8BIMmul " + bytes((1, 0, 191))
            + lrfx_color(10, 20, 30)),
        # outer glow v0: blur 9, intensity 0, color, mode, enabled, opacity
        rec(b"oglw", struct.pack(">III", 0, 9, 0) + lrfx_color(255, 255, 0) + b"8BIMscrn" + bytes((1, 128))),
        # inner glow v2: ... invert, native color
        rec(b"iglw", struct.pack(">III", 2, 4, 50) + lrfx_color(0, 0, 255) + b"8BIMnorm" + bytes((1, 255, 1))
            + lrfx_color(0, 0, 250)),
        # bevel v2: angle 60, strength 10, blur 3, highlight / shadow modes, colors, style 3 (emboss),
        # opacities, enabled, global angle, down; the real colors
        rec(b"bevl", struct.pack(">IiII", 2, 60, 10, 3) + b"8BIMscrn" + b"8BIMmul " + lrfx_color(255, 255, 255)
            + lrfx_color(0, 0, 0) + bytes((3, 200, 100, 1, 0, 1)) + lrfx_color(250, 250, 250) + lrfx_color(5, 5, 5)),
        # solid fill (version 2): mode, color, opacity, enabled, native color
        rec(b"sofi", struct.pack(">I", 2) + b"8BIMover" + lrfx_color(0, 255, 0) + bytes((64, 1)) + lrfx_color(0, 255, 0)),
    ]
    return struct.pack(">HH", 0, len(recs)) + b"".join(recs)


def resource(rid, data):
    if len(data) % 2:
        data += b"\0"
    return b"8BIM" + struct.pack(">H", rid) + b"\0\0" + struct.pack(">I", len(data)) + data


def patt_block():
    """One 8x4 RGB pattern "Tile" (id "0123-tile") with transparency in the user-mask channel."""
    w, h = 8, 4
    planes = [bytes((x * 30) % 256 for y in range(h) for x in range(w)),
              bytes((y * 60) % 256 for y in range(h) for x in range(w)),
              bytes(200 for _ in range(w * h)),
              bytes(255 if x < 6 else 0 for y in range(h) for x in range(w))]  # the user mask: alpha

    def vma(data):
        body = struct.pack(">I", 8) + struct.pack(">4I", 0, 0, h, w) + struct.pack(">HB", 8, 0) + data
        return struct.pack(">II", 1, len(body)) + body

    vmal_body = struct.pack(">4I", 0, 0, h, w) + struct.pack(">I", 3) + b"".join(vma(p) for p in planes) + struct.pack(">I", 0)
    vmal = struct.pack(">II", 3, len(vmal_body)) + vmal_body
    ident = b"0123-tile"
    body = struct.pack(">II", 1, 3) + struct.pack(">hh", h, w) + uni("Tile") + bytes((len(ident),)) + ident + vmal
    entry = struct.pack(">I", len(body)) + body
    while len(entry) % 4:
        entry += b"\0"
    data = entry
    return b"8BIM" + b"Patt" + struct.pack(">I", len(data)) + data


def main():
    W, H = 64, 48
    bg = Image.new("RGBA", (W, H), (128, 128, 128, 255))
    square = Image.new("RGBA", (20, 20), (255, 255, 255, 255))
    layers = [
        {"name": "Background", "rgba": bg},
        {"name": "Effects", "rgba": square, "left": 10, "top": 10, "blocks": [(b"lfx2", effects_block(ALL_EFFECTS))]},
        {"name": "Multi", "rgba": square, "left": 36, "top": 20,
         "blocks": [(b"lmfx", effects_block(MULTI)), (b"iOpa", bytes((102, 0, 0, 0)))]},
        {"name": "Old", "rgba": Image.new("RGBA", (6, 6), (0, 0, 0, 255)), "left": 2, "top": 2, "blocks": [(b"lrFX", lrfx_block())]},
        {"name": "Broken", "rgba": Image.new("RGBA", (4, 4), (0, 0, 0, 255)), "left": 50, "top": 2, "blocks": [(b"lrFX", lrfx_block()[:40])]},
    ]
    resources = resource(1037, struct.pack(">i", 90)) + resource(1049, struct.pack(">i", 45))
    data = base.layered_psd(W, H, layers, bg, resources=resources, tail=patt_block())
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "effects.psd"), "wb") as fh:
        fh.write(data)
    print("wrote", os.path.join(OUT, "effects.psd"))


if __name__ == "__main__":
    main()
