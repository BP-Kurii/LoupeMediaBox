#!/usr/bin/env python3
"""Generates the ICC color management fixtures in tests/data/icc (dev only, needs Pillow
with LittleCMS).

The profiles are written here (no third-party profile files): matrix/TRC profiles with
every curve type (gamma, table, parametric 0-4, v2 and v4), a gray profile, and
lookup-table profiles (lut8 'mft1', lut16 'mft2' with Lab PCS, lutAtoB 'mAB ' with XYZ
PCS and every element). LittleCMS (Pillow's ImageCms, perceptual intent: A2B0 where
there is one) converts a test pattern from each source into each destination; that is
the reference our own engine must match within a small tolerance (LittleCMS with NOTPRECALC, without its
8-bit optimization: that one is several levels off near black).

Matrix/TRC and gray conversions are checked against an exact float computation from the
profile definitions here (the values as stored: s15Fixed16 colorants, u8Fixed8 gammas,
16-bit tables); lookup-table sources against LittleCMS (NOTPRECALC, tetrahedral
interpolation like ours), with a mean limit too (grid interpolation scatters near black).

manifest.txt: source.icc destination.icc expected.rgba maxdiff maxmean (gray sources read pattern_gray.rgba)
Run: python3 tests/data/generate_icc_fixtures.py   (the output is committed)
"""
import io
import math
import os
import struct

from PIL import Image, ImageCms

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "icc")
D50 = (0.9642, 1.0, 0.8249)


def s15(v):
    return struct.pack(">i", int(round(v * 65536)))


def tag_xyz(v):
    return b"XYZ \0\0\0\0" + b"".join(s15(x) for x in v)


def tag_desc_v2(text):
    t = text.encode("ascii") + b"\0"
    return b"desc\0\0\0\0" + struct.pack(">I", len(t)) + t + b"\0" * 12 + b"\0" * 67


def tag_mluc(text):
    t = text.encode("utf-16-be")
    return b"mluc\0\0\0\0" + struct.pack(">II", 1, 12) + b"enUS" + struct.pack(">II", len(t), 28) + t


def curv_gamma(g):
    return b"curv\0\0\0\0" + struct.pack(">IH", 1, int(round(g * 256))) + b"\0\0"


def curv_table(f, n=1024):
    data = b"curv\0\0\0\0" + struct.pack(">I", n) + b"".join(struct.pack(">H", int(round(f(i / (n - 1)) * 65535))) for i in range(n))
    return data + b"\0" * (-len(data) % 4)


def para(fn, params):
    return b"para\0\0\0\0" + struct.pack(">HH", fn, 0) + b"".join(s15(p) for p in params)


def profile(version, cls, space, pcs, tags):
    """tags: list of (signature, bytes)"""
    body, table, offset = b"", [], 128 + 4 + 12 * len(tags)
    seen = {}
    for sig, data in tags:
        if data in seen:
            table.append((sig, seen[data], len(data)))
            continue
        pad = -offset % 4
        body += b"\0" * pad
        offset += pad
        table.append((sig, offset, len(data)))
        seen[data] = offset
        body += data
        offset += len(data)
    body += b"\0" * (-offset % 4)
    size = 128 + 4 + 12 * len(tags) + len(body)
    head = struct.pack(">I4sI4s4s4s", size, b"lmbt", version, cls, space, pcs) + b"\0" * 12 + b"acsp"
    head += b"\0" * (68 - len(head)) + b"".join(s15(v) for v in D50) + b"lmbt"
    head += b"\0" * (128 - len(head))
    tt = struct.pack(">I", len(tags)) + b"".join(struct.pack(">4sII", s, o, n) for s, o, n in table)
    return head + tt + body


def bradford_to_d50(white):
    m = [[0.8951, 0.2664, -0.1614], [-0.7502, 1.7135, 0.0367], [0.0389, -0.0685, 1.0296]]
    mi = inv(m)
    ws, wd = mul(m, white), mul(m, D50)
    s = [[wd[i] / ws[i] if i == j else 0 for j in range(3)] for i in range(3)]
    return mm(mi, mm(s, m))


def mul(m, v):
    return [sum(m[i][k] * v[k] for k in range(3)) for i in range(3)]


def mm(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def inv(m):
    a, b, c = m[0]
    d, e, f = m[1]
    g, h, i = m[2]
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    return [[(e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det],
            [(f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det],
            [(d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det]]


def colorants(primaries, white_xy):
    W = [white_xy[0] / white_xy[1], 1.0, (1 - white_xy[0] - white_xy[1]) / white_xy[1]]
    P = [[primaries[2 * c] / primaries[2 * c + 1] for c in range(3)], [1.0] * 3,
         [(1 - primaries[2 * c] - primaries[2 * c + 1]) / primaries[2 * c + 1] for c in range(3)]]
    S = mul(inv(P), W)
    M = [[P[r][c] * S[c] for c in range(3)] for r in range(3)]
    A = mm(bradford_to_d50(W), M)
    return [[A[r][c] for r in range(3)] for c in range(3)]  # columns: rXYZ, gXYZ, bXYZ


def matrix_profile(name, primaries, white, curves, version=0x02100000):
    cols = colorants(primaries, white)
    desc = tag_desc_v2(name) if version < 0x04000000 else tag_mluc(name)
    tags = [(b"desc", desc), (b"wtpt", tag_xyz(D50)), (b"rXYZ", tag_xyz(cols[0])), (b"gXYZ", tag_xyz(cols[1])),
            (b"bXYZ", tag_xyz(cols[2])), (b"rTRC", curves[0]), (b"gTRC", curves[1]), (b"bTRC", curves[2])]
    return profile(version, b"mntr", b"RGB ", b"XYZ ", tags)


SRGB_PRIM = (0.64, 0.33, 0.30, 0.60, 0.15, 0.06)
D65 = (0.3127, 0.3290)


def srgb_eotf(v):
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


def lab_from_xyz(x, y, z):
    def f(t):
        return t ** (1 / 3) if t > (6 / 29) ** 3 else t / (3 * (6 / 29) ** 2) + 4 / 29
    fx, fy, fz = f(x / D50[0]), f(y / D50[1]), f(z / D50[2])
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


def device_to_xyz(r, g, b):
    """A smooth, made-up device: sRGB-like curves, wider primaries, a twist in the blues."""
    cols = colorants((0.67, 0.32, 0.22, 0.70, 0.14, 0.05), D65)
    lr, lg, lb = r ** 2.0, g ** 2.3, b ** 1.9
    lb = lb * (1 - 0.15 * lr * (1 - lb))
    return [cols[0][i] * lr + cols[1][i] * lg + cols[2][i] * lb for i in range(3)]


def grid_points(n, inputs=3):
    for i in range(n ** inputs):
        idx, out = i, []
        for _ in range(inputs):
            out.append((idx % n) / (n - 1))
            idx //= n
        yield list(reversed(out))  # first input slowest


def lut_profile_mft2(grid=9):
    # input tables: a mild curve (applied before the CLUT); output tables: identity
    def inp(v):
        return v ** 1.1
    n_in, n_out = 256, 256
    body = b"mft2\0\0\0\0" + bytes([3, 3, grid, 0])
    body += b"".join(s15(1 if i == j else 0) for i in range(3) for j in range(3))
    body += struct.pack(">HH", n_in, n_out)
    for _ in range(3):
        body += b"".join(struct.pack(">H", int(round(inp(i / (n_in - 1)) * 65535))) for i in range(n_in))
    for p in grid_points(grid):
        dev = [v ** (1 / 1.1) for v in p]  # undo the input table: the CLUT sees inp(v)
        L, a, b = lab_from_xyz(*device_to_xyz(*dev))
        # legacy 16-bit Lab: L 0..100 -> 0..0xFF00, a/b -128..127.996 -> 0..0xFFFF (0x8000 = 0)
        enc = (L * 652.80, (a + 128) * 256, (b + 128) * 256)
        body += b"".join(struct.pack(">H", max(0, min(65535, int(round(v))))) for v in enc)
    for _ in range(3):
        body += b"".join(struct.pack(">H", int(round(i / (n_out - 1) * 65535))) for i in range(n_out))
    tags = [(b"desc", tag_desc_v2("lmb test lut16 Lab")), (b"wtpt", tag_xyz(D50)), (b"A2B0", body)]
    return profile(0x02100000, b"scnr", b"RGB ", b"Lab ", tags)


def lut_profile_mft1(grid=7):
    body = b"mft1\0\0\0\0" + bytes([3, 3, grid, 0])
    body += b"".join(s15(1 if i == j else 0) for i in range(3) for j in range(3))
    for _ in range(3):
        body += bytes(range(256))
    for p in grid_points(grid):
        L, a, b = lab_from_xyz(*device_to_xyz(*p))
        body += bytes(max(0, min(255, int(round(v)))) for v in (L * 255 / 100, a + 128, b + 128))
    for _ in range(3):
        body += bytes(range(256))
    tags = [(b"desc", tag_desc_v2("lmb test lut8 Lab")), (b"wtpt", tag_xyz(D50)), (b"A2B0", body)]
    return profile(0x02100000, b"scnr", b"RGB ", b"Lab ", tags)


def lut_profile_mab(grid=11):
    # A curves (gamma 1.2) -> CLUT (16 bit) -> M curves (identity) -> matrix (a small mix + offset) -> B curves (gamma 1/1.1)
    def a_curve(v):
        return v ** 1.2
    mat = [[0.98, 0.01, 0.01], [0.02, 0.97, 0.01], [0.0, 0.03, 0.97]]
    off = [0.002, 0.001, 0.0]
    mati = inv(mat)
    a_curves = curv_gamma(1.2) * 3
    m_curves = (b"curv\0\0\0\0" + struct.pack(">I", 0)) * 3
    b_curves = para(0, [1 / 1.1]) * 3
    clut = bytes([grid] * 3) + b"\0" * 13 + bytes([2, 0, 0, 0])
    for p in grid_points(grid):
        dev = [v ** (1 / 1.2) for v in p]
        xyz = device_to_xyz(*dev)
        # PCS XYZ encoded as 0..1 = X * 32768/65535; then undo B curves and the matrix
        enc = [v * 32768 / 65535 for v in xyz]
        pre_b = [max(0.0, v) ** 1.1 for v in enc]
        pre_m = mul(mati, [pre_b[i] - off[i] for i in range(3)])
        clut += b"".join(struct.pack(">H", max(0, min(65535, int(round(v * 65535))))) for v in pre_m)
    clut += b"\0" * (-len(clut) % 4)
    matrix = b"".join(s15(mat[i][j]) for i in range(3) for j in range(3)) + b"".join(s15(v) for v in off)
    parts = [b_curves, matrix, m_curves, clut, a_curves]
    offs, pos, data = [], 32, b""
    for part in parts:
        offs.append(pos)
        data += part
        pos += len(part)
    body = b"mAB \0\0\0\0" + bytes([3, 3, 0, 0]) + b"".join(struct.pack(">I", o) for o in offs) + data
    tags = [(b"desc", tag_mluc("lmb test lutAtoB XYZ")), (b"wtpt", tag_xyz(D50)), (b"A2B0", body)]
    return profile(0x04300000, b"scnr", b"RGB ", b"XYZ ", tags)


# ---- the exact reference for matrix/TRC and gray profiles (the stored, quantized values)

def q15(v):
    return round(v * 65536) / 65536


def q8(g):
    return round(g * 256) / 256


def gamma_curve(g):
    g = q8(g)
    return lambda x: x ** g


def table_curve(f, n=1024):
    t = [round(f(i / (n - 1)) * 65535) / 65535 for i in range(n)]

    def ev(x):
        pos = x * (n - 1)
        i = min(int(pos), n - 2)
        return t[i] + (t[i + 1] - t[i]) * (pos - i)
    return ev


def para_curve(fn, params):
    p = [q15(v) for v in params] + [0] * 7
    g, a, b, c, d, e, f = p[:7]

    def pw(v):
        return 0.0 if v <= 0 else v ** g
    if fn == 0:
        return lambda x: pw(x)
    if fn == 1:
        return lambda x: pw(a * x + b) if x >= -b / a else 0.0
    if fn == 2:
        return lambda x: pw(a * x + b) + c if x >= -b / a else c
    if fn == 3:
        return lambda x: pw(a * x + b) if x >= d else c * x
    return lambda x: pw(a * x + b) + e if x >= d else c * x + f


def inverse(curve, y):
    lo, hi = 0.0, 1.0
    for _ in range(50):
        mid = (lo + hi) / 2
        if curve(mid) < y:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / 2


def quantized_matrix(primaries, white):
    cols = [[q15(v) for v in col] for col in colorants(primaries, white)]
    return [[cols[c][r] for c in range(3)] for r in range(3)]


def exact_convert(img_rgb, src, dst):
    """src/dst: ("rgb", matrix, [curves]) or ("gray", curve); returns RGBA bytes."""
    dmat, dcurves = dst[1], dst[2]
    dinv = inv(dmat)
    cache = [dict(), dict(), dict()]
    out = bytearray()
    for r, g, b in img_rgb:
        if src[0] == "gray":
            y = src[1](r / 255)
            lin = mul(dinv, [D50[i] * y for i in range(3)])
        else:
            lin = mul(dinv, mul(src[1], [src[2][0](r / 255), src[2][1](g / 255), src[2][2](b / 255)]))
        px = []
        for c in range(3):
            v = min(1.0, max(0.0, lin[c]))
            key = round(v, 12)
            if key not in cache[c]:
                cache[c][key] = int(inverse(dcurves[c], v) * 255 + 0.5)
            px.append(cache[c][key])
        out += bytes(px + [255])
    return bytes(out)


# ---- the exact reference for the lookup-table profiles: their stored contents evaluated
# in double precision (tetrahedral interpolation in the CLUT, like LittleCMS and ours)

def parse_lut(icc):
    tags = struct.unpack(">I", icc[128:132])[0]
    for i in range(tags):
        sig, off, size = struct.unpack(">4sII", icc[132 + 12 * i:144 + 12 * i])
        if sig == b"A2B0":
            return icc[off:off + size], icc[20:24] == b"Lab "
    raise ValueError("no A2B0")


def read_curve(d, o):
    kind = d[o:o + 4]
    if kind == b"curv":
        n = struct.unpack(">I", d[o + 8:o + 12])[0]
        if n == 0:
            return (lambda x: x), 12
        if n == 1:
            g = struct.unpack(">H", d[o + 12:o + 14])[0] / 256
            return (lambda x: x ** g), 16
        t = [struct.unpack(">H", d[o + 12 + 2 * i:o + 14 + 2 * i])[0] / 65535 for i in range(n)]
        return table_eval(t), (12 + 2 * n + 3) & ~3
    fn = struct.unpack(">H", d[o + 8:o + 10])[0]
    count = [1, 3, 4, 5, 7][fn]
    params = [struct.unpack(">i", d[o + 12 + 4 * i:o + 16 + 4 * i])[0] / 65536 for i in range(count)]
    return para_curve_exact(fn, params), (12 + 4 * count + 3) & ~3


def table_eval(t):
    n = len(t)

    def ev(x):
        x = min(1.0, max(0.0, x))
        pos = x * (n - 1)
        i = min(int(pos), n - 2)
        return t[i] + (t[i + 1] - t[i]) * (pos - i)
    return ev


def para_curve_exact(fn, p):
    p = p + [0] * 7
    g, a, b, c, d, e, f = p[:7]

    def pw(v):
        return 0.0 if v <= 0 else v ** g

    def ev(x):
        x = min(1.0, max(0.0, x))
        if fn == 0:
            return pw(x)
        if fn == 1:
            return pw(a * x + b) if x >= -b / a else 0.0
        if fn == 2:
            return pw(a * x + b) + c if x >= -b / a else c
        if fn == 3:
            return pw(a * x + b) if x >= d else c * x
        return pw(a * x + b) + e if x >= d else c * x + f
    return ev


def tetra(clut, grid, v):
    """3 inputs, 3 outputs; clut: flat list, first input slowest."""
    i0, r = [], []
    for k in range(3):
        pos = min(1.0, max(0.0, v[k])) * (grid - 1)
        i = min(int(pos), grid - 2)
        i0.append(i)
        r.append(pos - i)

    def C(x, y, z, o):
        return clut[(((i0[0] + x) * grid + (i0[1] + y)) * grid + (i0[2] + z)) * 3 + o]
    rx, ry, rz = r
    out = []
    for o in range(3):
        c0 = C(0, 0, 0, o)
        if rx >= ry >= rz:
            c1, c2, c3 = C(1, 0, 0, o) - c0, C(1, 1, 0, o) - C(1, 0, 0, o), C(1, 1, 1, o) - C(1, 1, 0, o)
        elif rx >= rz >= ry:
            c1, c2, c3 = C(1, 0, 0, o) - c0, C(1, 1, 1, o) - C(1, 0, 1, o), C(1, 0, 1, o) - C(1, 0, 0, o)
        elif rz >= rx >= ry:
            c1, c2, c3 = C(1, 0, 1, o) - C(0, 0, 1, o), C(1, 1, 1, o) - C(1, 0, 1, o), C(0, 0, 1, o) - c0
        elif ry >= rx >= rz:
            c1, c2, c3 = C(1, 1, 0, o) - C(0, 1, 0, o), C(0, 1, 0, o) - c0, C(1, 1, 1, o) - C(1, 1, 0, o)
        elif ry >= rz >= rx:
            c1, c2, c3 = C(1, 1, 1, o) - C(0, 1, 1, o), C(0, 1, 0, o) - c0, C(0, 1, 1, o) - C(0, 1, 0, o)
        else:
            c1, c2, c3 = C(1, 1, 1, o) - C(0, 1, 1, o), C(0, 1, 1, o) - C(0, 0, 1, o), C(0, 0, 1, o) - c0
        out.append(c0 + c1 * rx + c2 * ry + c3 * rz)
    return out


def lut_to_xyz(icc):
    """A function device (0..1) -> XYZ D50 for one of the LUT profiles written above."""
    d, lab = parse_lut(icc)
    kind = d[0:4]
    if kind in (b"mft1", b"mft2"):
        n_in, n_out, grid = d[8], d[9], d[10]
        sixteen = kind == b"mft2"
        if sixteen:
            ie, oe = struct.unpack(">HH", d[48:52])
            pos, size = 52, 2
        else:
            ie = oe = 256
            pos, size = 48, 1

        def val(o):
            return struct.unpack(">H", d[o:o + 2])[0] / 65535 if sixteen else d[o] / 255
        ins = []
        for _ in range(n_in):
            ins.append(table_eval([val(pos + size * i) for i in range(ie)]))
            pos += size * ie
        count = grid ** n_in * n_out
        clut = [val(pos + size * i) for i in range(count)]
        pos += size * count
        outs = []
        for _ in range(n_out):
            outs.append(table_eval([val(pos + size * i) for i in range(oe)]))
            pos += size * oe

        def f(dev):
            c = tetra(clut, grid, [ins[k](dev[k]) for k in range(3)])
            o = [outs[k](c[k]) for k in range(3)]
            if sixteen:
                L, a, b = o[0] * 65535 / 65280 * 100, o[1] * 65535 / 256 - 128, o[2] * 65535 / 256 - 128
            else:
                L, a, b = o[0] * 100, o[1] * 255 - 128, o[2] * 255 - 128
            return xyz_from_lab(L, a, b)
        return f
    # mAB
    offs = struct.unpack(">5I", d[12:32])

    def curves(o, n):
        out = []
        for _ in range(n):
            c, used = read_curve(d, o)
            out.append(c)
            o += used
        return out
    B = curves(offs[0], 3)
    mat = [struct.unpack(">i", d[offs[1] + 4 * i:offs[1] + 4 * i + 4])[0] / 65536 for i in range(12)]
    M = curves(offs[2], 3)
    A = curves(offs[4], 3)
    cl = offs[3]
    grid = d[cl]
    count = grid ** 3 * 3
    clut = [struct.unpack(">H", d[cl + 20 + 2 * i:cl + 22 + 2 * i])[0] / 65535 for i in range(count)]

    def f(dev):
        c = tetra(clut, grid, [A[k](dev[k]) for k in range(3)])
        c = [M[k](c[k]) for k in range(3)]
        c = [mat[3 * i] * c[0] + mat[3 * i + 1] * c[1] + mat[3 * i + 2] * c[2] + mat[9 + i] for i in range(3)]
        c = [B[k](c[k]) for k in range(3)]
        return [v * 65535 / 32768 for v in c]
    return f


def xyz_from_lab(L, a, b):
    def finv(t):
        return t ** 3 if t > 6 / 29 else 3 * (6 / 29) ** 2 * (t - 4 / 29)
    fy = (L + 16) / 116
    return [D50[0] * finv(fy + a / 500), D50[1] * finv(fy), D50[2] * finv(fy - b / 200)]


def exact_from_lut(img_rgb, to_xyz, dst):
    dinv = inv(dst[1])
    out = bytearray()
    for r, g, b in img_rgb:
        lin = mul(dinv, to_xyz([r / 255, g / 255, b / 255]))
        out += bytes([int(inverse(dst[2][c], min(1.0, max(0.0, lin[c]))) * 255 + 0.5) for c in range(3)] + [255])
    return bytes(out)


def pattern():
    w, h = 64, 48
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            if y < 8:  # ramps of every channel (all 256 values over the rows below)
                v = (x * 4) % 256
                px[x, y] = [(v, 0, 0), (0, v, 0), (0, 0, v), (v, v, v)][y // 2]
            else:
                px[x, y] = ((x * 37 + y * 11) % 256, (x * 13 + y * 41) % 256, (x * 7 + y * 23 + x * y) % 256)
    return im


def main():
    os.makedirs(OUT, exist_ok=True)
    gamma22 = curv_gamma(2.2)
    srgb_table = curv_table(srgb_eotf)
    profiles = {
        "srgb_v4_para3": matrix_profile("lmb test sRGB", SRGB_PRIM, D65, [para(3, [2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045])] * 3, 0x04300000),
        "srgb_v2_table": matrix_profile("lmb test sRGB table", SRGB_PRIM, D65, [srgb_table] * 3),
        "adobe_v2_gamma": matrix_profile("lmb test Adobe RGB", (0.64, 0.33, 0.21, 0.71, 0.15, 0.06), D65, [curv_gamma(563 / 256)] * 3),
        "p3_v4_para": matrix_profile("lmb test P3", (0.680, 0.320, 0.265, 0.690, 0.150, 0.060), D65,
                                     [para(1, [2.0, 1.0, 0.0]), para(2, [2.2, 0.95, 0.05, 0.0]), para(4, [2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045, 0.0, 0.0])],
                                     0x04300000),
        "prophoto_v2_gamma": matrix_profile("lmb test ProPhoto", (0.7347, 0.2653, 0.1596, 0.8404, 0.0366, 0.0001), (0.3457, 0.3585), [gamma22, curv_gamma(1.8), gamma22]),
        "gray_v2_gamma18": profile(0x02100000, b"mntr", b"GRAY", b"XYZ ",
                                   [(b"desc", tag_desc_v2("lmb test gray 1.8")), (b"wtpt", tag_xyz(D50)), (b"kTRC", curv_gamma(1.8))]),
        "lut16_lab": lut_profile_mft2(),
        "lut8_lab": lut_profile_mft1(),
        "lutatob_xyz": lut_profile_mab(),
    }
    for name, data in profiles.items():
        with open(os.path.join(OUT, name + ".icc"), "wb") as f:
            f.write(data)
        ImageCms.ImageCmsProfile(io.BytesIO(data))  # LittleCMS must accept it
    src = pattern()
    with open(os.path.join(OUT, "pattern.rgba"), "wb") as f:
        f.write(src.convert("RGBA").tobytes())
    with open(os.path.join(OUT, "pattern_gray.rgba"), "wb") as f:  # the input of the gray conversions
        f.write(src.convert("L").convert("RGBA").tobytes())
    srgb_c = para_curve(3, [2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045])
    exact = {
        "srgb_v4_para3": ("rgb", quantized_matrix(SRGB_PRIM, D65), [srgb_c] * 3),
        "srgb_v2_table": ("rgb", quantized_matrix(SRGB_PRIM, D65), [table_curve(srgb_eotf)] * 3),
        "adobe_v2_gamma": ("rgb", quantized_matrix((0.64, 0.33, 0.21, 0.71, 0.15, 0.06), D65), [gamma_curve(563 / 256)] * 3),
        "p3_v4_para": ("rgb", quantized_matrix((0.680, 0.320, 0.265, 0.690, 0.150, 0.060), D65),
                       [para_curve(1, [2.0, 1.0, 0.0]), para_curve(2, [2.2, 0.95, 0.05, 0.0]),
                        para_curve(4, [2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045, 0.0, 0.0])]),
        "prophoto_v2_gamma": ("rgb", quantized_matrix((0.7347, 0.2653, 0.1596, 0.8404, 0.0366, 0.0001), (0.3457, 0.3585)),
                              [gamma_curve(2.2), gamma_curve(1.8), gamma_curve(2.2)]),
        "gray_v2_gamma18": ("gray", gamma_curve(1.8)),
    }
    lines = []
    pairs = [(s, "srgb_v4_para3") for s in profiles if s != "srgb_v4_para3"]
    pairs += [("srgb_v4_para3", d) for d in ("adobe_v2_gamma", "p3_v4_para", "prophoto_v2_gamma", "srgb_v2_table")]
    pairs += [("lut16_lab", "adobe_v2_gamma"), ("adobe_v2_gamma", "p3_v4_para")]
    for s, d in pairs:
        sp = ImageCms.ImageCmsProfile(io.BytesIO(profiles[s]))
        dp = ImageCms.ImageCmsProfile(io.BytesIO(profiles[d]))
        img = src.convert("L") if s.startswith("gray") else src
        # NOTPRECALC: the full pipeline per pixel (the optimized 8-bit path interpolates a
        # precomputed grid, several levels off in the steep part of the curves near black)
        out = ImageCms.profileToProfile(img, sp, dp, renderingIntent=ImageCms.Intent.PERCEPTUAL, outputMode="RGB",
                                        flags=ImageCms.FLAGS["NOTPRECALC"])
        name = f"{s}__{d}.rgba"
        lut = "lut" in s
        if lut:
            # the exact evaluation, and LittleCMS as a loose check that we read the profile alike
            ref = exact_from_lut(list(img.getdata()), lut_to_xyz(profiles[s]), exact[d])
            lcms_name = f"{s}__{d}.lcms.rgba"
            with open(os.path.join(OUT, lcms_name), "wb") as f:
                f.write(out.convert("RGBA").tobytes())
            lines.append(f"{s}.icc {d}.icc {lcms_name} 25 1.5")
        else:
            ref = exact_convert(list(img.convert("RGB").getdata()), exact[s], exact[d])
            lcms = out.convert("RGBA").tobytes()
            worst = max(abs(ref[i] - lcms[i]) for i in range(len(ref)))
            print(f"  {s} -> {d}: LittleCMS differs from the exact values by up to {worst}")
        with open(os.path.join(OUT, name), "wb") as f:
            f.write(ref)
        lines.append(f"{s}.icc {d}.icc {name} 1 0.5")
    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    # an image with an embedded profile in each format that carries one
    for fmt, ext in (("JPEG", "jpg"), ("PNG", "png"), ("TIFF", "tif"), ("WEBP", "webp")):
        buf = io.BytesIO()
        opts = {"quality": 95} if fmt == "JPEG" else ({"lossless": True} if fmt == "WEBP" else {})
        src.save(buf, fmt, icc_profile=profiles["adobe_v2_gamma"], **opts)
        with open(os.path.join(OUT, f"embedded_adobe.{ext}"), "wb") as f:
            f.write(buf.getvalue())
    print(len(lines), "conversions,", len(profiles), "profiles written to", OUT)


if __name__ == "__main__":
    main()
