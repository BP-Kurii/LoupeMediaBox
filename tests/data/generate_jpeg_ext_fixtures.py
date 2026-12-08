#!/usr/bin/env python3
"""Generates the extended JPEG fixtures in tests/data/jpeg_ext (dev only, needs Pillow).

No common tool writes these kinds of JPEG, so this script encodes them itself:
- arithmetic coding (SOF9 sequential, SOF10 progressive with successive
  approximation, DAC conditioning, restart intervals): the quantized DCT
  coefficients of a Pillow-written baseline JPEG are re-encoded with a QM
  coder (like `jpegtran -arithmetic`). Reference: Pillow (libjpeg-turbo's own
  arithmetic decoder), so the encoder here is checked independently too.
- lossless JPEG (SOF3: all 7 predictors, point transform, 2..16 bit,
  restart intervals): reference = the source samples (exact).
- 12-bit DCT JPEG (SOF1, 16-bit quantization tables): reference = a float
  decode of the written coefficients in Python, scaled to 8 bits.

manifest.txt: file width height maxdiff [mean] (largest allowed difference per channel,
largest mean difference, default 0.5)
Run: python3 tests/data/generate_jpeg_ext_fixtures.py   (the output is committed)
"""
import io
import math
import os
import shutil
import struct
import subprocess
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "jpeg_ext")
IJG = os.path.join(HERE, "jpeg_ext_ijg")  # test images of libjpeg-turbo (IJG license, see README there)
SOURCE = os.path.join(IJG, "testorig.ppm")

ZIGZAG = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48,
          41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
          30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63]


def seg(marker, payload):
    return struct.pack(">BBH", 0xFF, marker, len(payload) + 2) + payload


# ---------------------------------------------------------------- baseline reader

class BitIn:
    def __init__(self, data):
        self.d, self.p, self.acc, self.n = data, 0, 0, 0

    def bit(self):
        if self.n == 0:
            b = self.d[self.p]
            self.p += 1
            if b == 0xFF:
                assert self.d[self.p] == 0
                self.p += 1
            self.acc, self.n = b, 8
        self.n -= 1
        return (self.acc >> self.n) & 1

    def bits(self, k):
        v = 0
        for _ in range(k):
            v = (v << 1) | self.bit()
        return v

    def extend(self, s):
        if s == 0:
            return 0
        v = self.bits(s)
        return v if v >= 1 << (s - 1) else v - (1 << s) + 1


def huff_table(counts, symbols):
    table, code, k = {}, 0, 0
    for length in range(1, 17):
        for _ in range(counts[length - 1]):
            table[(length, code)] = symbols[k]
            code += 1
            k += 1
        code <<= 1
    return table


def huff_decode(br, table):
    code = 0
    for length in range(1, 17):
        code = (code << 1) | br.bit()
        if (length, code) in table:
            return table[(length, code)]
    raise ValueError("bad Huffman code")


def read_baseline(data):
    """Coefficients (natural order) of a baseline JPEG without restarts, and its headers."""
    pos, quant, dht, frame = 2, {}, {}, None
    keep = []  # DQT segments to copy
    while True:
        assert data[pos] == 0xFF
        m = data[pos + 1]
        length = struct.unpack(">H", data[pos + 2:pos + 4])[0]
        body = data[pos + 4:pos + 2 + length]
        pos += 2 + length
        if m == 0xDB:
            keep.append(seg(0xDB, body))
        elif m == 0xC0:
            h, w, n = struct.unpack(">HHB", body[1:6])
            comps = [dict(id=body[6 + 3 * i], h=body[7 + 3 * i] >> 4, v=body[7 + 3 * i] & 15, tq=body[8 + 3 * i]) for i in range(n)]
            frame = (w, h, comps)
        elif m == 0xC4:
            p = 0
            while p < len(body):
                tc, th = body[p] >> 4, body[p] & 15
                counts = list(body[p + 1:p + 17])
                total = sum(counts)
                dht[(tc, th)] = huff_table(counts, list(body[p + 17:p + 17 + total]))
                p += 17 + total
        elif m == 0xDA:
            ns = body[0]
            sel = {body[1 + 2 * i]: (body[2 + 2 * i] >> 4, body[2 + 2 * i] & 15) for i in range(ns)}
            break
    w, h, comps = frame
    hmax, vmax = max(c["h"] for c in comps), max(c["v"] for c in comps)
    mx, my = -(-w // (8 * hmax)), -(-h // (8 * vmax))
    for c in comps:
        c["bw"], c["bh"] = mx * c["h"], my * c["v"]
        c["width"], c["height"] = -(-w * c["h"] // hmax), -(-h * c["v"] // vmax)
        c["blocks"] = [[0] * 64 for _ in range(c["bw"] * c["bh"])]
        c["dct"], c["act"] = sel[c["id"]]
    br = BitIn(data[pos:])
    pred = {c["id"]: 0 for c in comps}
    for y in range(my):
        for x in range(mx):
            for c in comps:
                for v in range(c["v"]):
                    for u in range(c["h"]):
                        blk = c["blocks"][(y * c["v"] + v) * c["bw"] + x * c["h"] + u]
                        s = huff_decode(br, dht[(0, c["dct"])])
                        pred[c["id"]] += br.extend(s)
                        blk[0] = pred[c["id"]]
                        k = 1
                        while k < 64:
                            rs = huff_decode(br, dht[(1, c["act"])])
                            r, s = rs >> 4, rs & 15
                            if s == 0:
                                if r != 15:
                                    break
                                k += 16
                                continue
                            k += r
                            blk[ZIGZAG[k]] = br.extend(s)
                            k += 1
    return dict(width=w, height=h, comps=comps, hmax=hmax, vmax=vmax, mx=mx, my=my, dqt=b"".join(keep))


# ---------------------------------------------------------------- QM arithmetic encoder (T.81 D.1)

def read_states():
    """T.81 Table D.2 from the decoder's include file (one source of truth)."""
    states = []
    path = os.path.join(HERE, "..", "..", "core", "src", "codecs", "jpeg_arith_table.inc")
    for line in open(path):
        line = line.strip()
        if line.startswith("(0x"):
            parts = line.replace("u", "").replace("(", "").replace(")", "").split("|")
            qe = int(parts[0].split("<<")[0], 16)
            nm = int(parts[1].split("<<")[0])
            sw = int(parts[2].split("<<")[0])
            nl = int(parts[3].split(",")[0])
            states.append((qe << 16) | (nm << 8) | (sw << 7) | nl)
    assert len(states) == 114
    return states


STATES = read_states()


class ArithEncoder:
    def __init__(self):
        self.out = bytearray()
        self.c, self.a, self.ct = 0, 0x10000, 11
        self.sc = self.zc = 0
        self.buffer = -1

    def emit(self, b):
        self.out.append(b)

    def encode(self, stats, i, val):
        sv = stats[i]
        qe = STATES[sv & 0x7F]
        nl = qe & 0xFF
        qe >>= 8
        nm = qe & 0xFF
        qe >>= 8
        self.a -= qe
        if val != (sv >> 7):  # the LPS
            if self.a >= qe:
                self.c += self.a
                self.a = qe
            stats[i] = (sv & 0x80) ^ nl
        else:  # the MPS
            if self.a >= 0x8000:
                return
            if self.a < qe:
                self.c += self.a
                self.a = qe
            stats[i] = (sv & 0x80) ^ nm
        while True:  # renormalization and output (D.1.6)
            self.a <<= 1
            self.c <<= 1
            self.ct -= 1
            if self.ct == 0:
                temp = self.c >> 19
                if temp > 0xFF:
                    if self.buffer >= 0:
                        self.flush_zeros()
                        self.emit(self.buffer + 1)
                        if self.buffer + 1 == 0xFF:
                            self.emit(0)
                    self.zc += self.sc
                    self.sc = 0
                    self.buffer = temp & 0xFF
                elif temp == 0xFF:
                    self.sc += 1
                else:
                    self.output_stacked()
                    self.buffer = temp & 0xFF
                self.c &= 0x7FFFF
                self.ct += 8
            if self.a >= 0x8000:
                break

    def flush_zeros(self):
        while self.zc:
            self.emit(0)
            self.zc -= 1

    def output_stacked(self):
        if self.buffer == 0:
            self.zc += 1
        elif self.buffer >= 0:
            self.flush_zeros()
            self.emit(self.buffer)
        if self.sc:
            self.flush_zeros()
            while self.sc:
                self.emit(0xFF)
                self.emit(0)
                self.sc -= 1

    def finish(self):  # D.1.8
        temp = (self.a - 1 + self.c) & 0xFFFF0000
        self.c = temp + 0x8000 if temp < self.c else temp
        self.c <<= self.ct
        if self.c & 0xF8000000:
            if self.buffer >= 0:
                self.flush_zeros()
                self.emit(self.buffer + 1)
                if self.buffer + 1 == 0xFF:
                    self.emit(0)
            self.zc += self.sc
            self.sc = 0
        else:
            self.output_stacked()
        if self.c & 0x7FFF800:
            self.flush_zeros()
            b = (self.c >> 19) & 0xFF
            self.emit(b)
            if b == 0xFF:
                self.emit(0)
            if self.c & 0x7F800:
                b = (self.c >> 11) & 0xFF
                self.emit(b)
                if b == 0xFF:
                    self.emit(0)
        return bytes(self.out)


class ArithScan:
    """Statistics and per-component state of one arithmetic-coded scan."""

    def __init__(self, cond):
        self.cond = cond  # (L, U, K) per table
        self.reset()

    def reset(self):
        self.enc = ArithEncoder()
        self.dc = [bytearray(64) for _ in range(4)]
        self.ac = [bytearray(256) for _ in range(4)]
        self.fixed = bytearray([113])
        self.last = {}
        self.ctx = {}

    def dc_value(self, comp, tbl, m):
        e, stats = self.enc, self.dc[tbl]
        L, U, _ = self.cond[tbl]
        v = m - self.last.get(comp, 0)
        st = self.ctx.get(comp, 0)
        if v == 0:
            e.encode(stats, st, 0)
            self.ctx[comp] = 0
            return
        self.last[comp] = m
        e.encode(stats, st, 1)
        if v > 0:
            e.encode(stats, st + 1, 0)
            st += 2
            self.ctx[comp] = 4
        else:
            v = -v
            e.encode(stats, st + 1, 1)
            st += 3
            self.ctx[comp] = 8
        mag = 0
        v -= 1
        if v:
            e.encode(stats, st, 1)
            mag = 1
            v2 = v >> 1
            st = 20
            while v2:
                e.encode(stats, st, 1)
                mag <<= 1
                st += 1
                v2 >>= 1
        e.encode(stats, st, 0)
        if mag < (1 << L) >> 1:
            self.ctx[comp] = 0
        elif mag > (1 << U) >> 1:
            self.ctx[comp] += 8
        st += 14
        mag >>= 1
        while mag:
            e.encode(stats, st, 1 if mag & v else 0)
            mag >>= 1

    def ac_first(self, tbl, blk, ss, se, al):
        e, stats = self.enc, self.ac[tbl]
        K = self.cond[tbl][2]
        mags = [abs(blk[ZIGZAG[k]]) >> al for k in range(64)]
        ke = se
        while ke > 0 and mags[ke] == 0:
            ke -= 1
        k = ss
        while k <= ke:
            st = 3 * (k - 1)
            e.encode(stats, st, 0)
            while mags[k] == 0:
                e.encode(stats, st + 1, 0)
                st += 3
                k += 1
            e.encode(stats, st + 1, 1)
            e.encode(self.fixed, 0, 1 if blk[ZIGZAG[k]] < 0 else 0)
            st += 2
            v = mags[k] - 1
            mag = 0
            if v:
                e.encode(stats, st, 1)
                mag = 1
                v2 = v >> 1
                if v2:
                    e.encode(stats, st, 1)
                    mag <<= 1
                    st = 189 if k <= K else 217
                    v2 >>= 1
                    while v2:
                        e.encode(stats, st, 1)
                        mag <<= 1
                        st += 1
                        v2 >>= 1
            e.encode(stats, st, 0)
            st += 14
            mag >>= 1
            while mag:
                e.encode(stats, st, 1 if mag & v else 0)
                mag >>= 1
            k += 1
        if k <= se:
            e.encode(stats, 3 * (k - 1), 1)

    def ac_refine(self, tbl, blk, ss, se, ah, al):
        e, stats = self.enc, self.ac[tbl]
        absv = [abs(blk[ZIGZAG[k]]) for k in range(64)]
        ke = se
        while ke > 0 and (absv[ke] >> al) == 0:
            ke -= 1
        kex = ke
        while kex > 0 and (absv[kex] >> ah) == 0:
            kex -= 1
        k = ss
        while k <= ke:
            st = 3 * (k - 1)
            if k > kex:
                e.encode(stats, st, 0)
            while True:
                v = absv[k] >> al
                if v:
                    if v >> 1:
                        e.encode(stats, st + 2, v & 1)
                    else:
                        e.encode(stats, st + 1, 1)
                        e.encode(self.fixed, 0, 1 if blk[ZIGZAG[k]] < 0 else 0)
                    break
                e.encode(stats, st + 1, 0)
                st += 3
                k += 1
            k += 1
        if k <= se:
            e.encode(stats, 3 * (k - 1), 1)


def write_arithmetic(src, progressive, scans=None, restart=0, cond=None, rgb_ids=False):
    """Re-encodes read_baseline() coefficients with arithmetic coding."""
    comps = src["comps"]
    cond = cond or [(0, 1, 5)] * 4
    tbl = {c["id"]: (0 if i == 0 else 1) for i, c in enumerate(comps)}
    out = bytearray(b"\xFF\xD8")
    out += seg(0xE0, b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00")
    out += src["dqt"]
    sof = struct.pack(">BHHB", 8, src["height"], src["width"], len(comps))
    for c in comps:
        sof += bytes([c["id"], (c["h"] << 4) | c["v"], c["tq"]])
    out += seg(0xCA if progressive else 0xC9, sof)
    if cond != [(0, 1, 5)] * 4:
        dac = b""
        for t in range(2):
            L, U, K = cond[t]
            dac += bytes([t, (U << 4) | L, 0x10 | t, K])
        out += seg(0xCC, dac)
    if restart:
        out += seg(0xDD, struct.pack(">H", restart))
    if not progressive:
        scans = [([c["id"] for c in comps], 0, 63, 0, 0)]
    for ids, ss, se, ah, al in scans:
        sc = [c for c in comps if c["id"] in ids]
        hdr = bytes([len(sc)]) + b"".join(bytes([c["id"], (tbl[c["id"]] << 4) | tbl[c["id"]]]) for c in sc)
        out += seg(0xDA, hdr + bytes([ss, se, (ah << 4) | al]))
        state = ArithScan(cond)
        data = bytearray()
        mcus = []
        if len(sc) == 1:
            c = sc[0]
            for by in range(-(-c["height"] // 8)):
                for bx in range(-(-c["width"] // 8)):
                    mcus.append([(c, c["blocks"][by * c["bw"] + bx])])
        else:
            for my in range(src["my"]):
                for mx in range(src["mx"]):
                    mcu = []
                    for c in sc:
                        for v in range(c["v"]):
                            for u in range(c["h"]):
                                mcu.append((c, c["blocks"][(my * c["v"] + v) * c["bw"] + mx * c["h"] + u]))
                    mcus.append(mcu)
        rst = 0
        for n, mcu in enumerate(mcus):
            if restart and n and n % restart == 0:
                data += state.enc.finish() + bytes([0xFF, 0xD0 + rst])
                rst = (rst + 1) % 8
                state.reset()
            for c, blk in mcu:
                t = tbl[c["id"]]
                if not progressive:
                    state.dc_value(c["id"], t, blk[0])
                    state.ac_first(t, blk, 1, 63, 0)
                elif ss == 0 and ah == 0:
                    state.dc_value(c["id"], t, blk[0] >> al)
                elif ss == 0:
                    state.enc.encode(state.fixed, 0, (blk[0] >> al) & 1)
                elif ah == 0:
                    state.ac_first(t, blk, ss, se, al)
                else:
                    state.ac_refine(t, blk, ss, se, ah, al)
        data += state.enc.finish()
        out += data
    out += b"\xFF\xD9"
    return bytes(out)


# ---------------------------------------------------------------- Huffman tables for our own encoders

def optimal_table(freq):
    """Code lengths for the symbols (JPEG Annex K.2, at most 16 bits, no all-ones code)."""
    f = [0] * 257
    for s, n in freq.items():
        f[s] = n
    f[256] = 1  # reserved: no code of all ones
    size = [0] * 257
    others = [-1] * 257
    while True:
        c1 = c2 = -1
        v1 = v2 = 1 << 62
        for i in range(257):
            if f[i] and f[i] <= v1:
                v1, c1 = f[i], i
        for i in range(257):
            if f[i] and f[i] <= v2 and i != c1:
                v2, c2 = f[i], i
        if c2 < 0:
            break
        f[c1] += f[c2]
        f[c2] = 0
        size[c1] += 1
        while others[c1] >= 0:
            c1 = others[c1]
            size[c1] += 1
        others[c1] = c2
        size[c2] += 1
        while others[c2] >= 0:
            c2 = others[c2]
            size[c2] += 1
    bits = [0] * 40
    for i in range(257):
        if size[i]:
            bits[size[i]] += 1
    for i in range(39, 16, -1):
        while bits[i] > 0:
            j = i - 2
            while bits[j] == 0:
                j -= 1
            bits[i] -= 2
            bits[i - 1] += 1
            bits[j + 1] += 2
            bits[j] -= 1
    i = 16
    while bits[i] == 0:
        i -= 1
    bits[i] -= 1  # the reserved code
    order = sorted((size[s], s) for s in range(256) if size[s])
    symbols = [s for _, s in order]
    counts = bits[1:17]
    codes, code, k = {}, 0, 0
    for length in range(1, 17):
        for _ in range(counts[length - 1]):
            codes[symbols[k]] = (length, code)
            code += 1
            k += 1
        code <<= 1
    return counts, symbols, codes


class BitOut:
    def __init__(self):
        self.out, self.acc, self.n = bytearray(), 0, 0

    def put(self, length, code):
        for i in range(length - 1, -1, -1):
            self.acc = (self.acc << 1) | ((code >> i) & 1)
            self.n += 1
            if self.n == 8:
                self.out.append(self.acc)
                if self.acc == 0xFF:
                    self.out.append(0)
                self.acc, self.n = 0, 0

    def flush(self):
        if self.n:
            self.put(8 - self.n, (1 << (8 - self.n)) - 1)
        return bytes(self.out)


def category(v):
    return 0 if v == 0 else abs(v).bit_length()


def extra(v, s):
    return v if v >= 0 else v + (1 << s) - 1


def dht(tc, th, counts, symbols):
    return seg(0xC4, bytes([(tc << 4) | th]) + bytes(counts) + bytes(symbols))


# ---------------------------------------------------------------- lossless (T.81 Annex H)

def predict(plane, x, y, psv, first_row, precision, pt):
    if y == first_row:
        return 1 << (precision - pt - 1) if x == 0 else plane[y][x - 1]
    if x == 0:
        return plane[y - 1][0]
    ra, rb, rc = plane[y][x - 1], plane[y - 1][x], plane[y - 1][x - 1]
    return [None, ra, rb, rc, ra + rb - rc, ra + ((rb - rc) >> 1), rb + ((ra - rc) >> 1), (ra + rb) >> 1][psv]


def write_lossless(planes, precision, psv, pt=0, restart_rows=0, jfif=False):
    """planes: list of 2D lists (same size, h = v = 1), samples with `precision` bits."""
    h, w = len(planes[0]), len(planes[0][0])
    shifted = [[[s >> pt for s in row] for row in p] for p in planes]
    diffs = []  # per MCU (row-major): per component
    first_row = 0
    for y in range(h):
        if restart_rows and y and y % restart_rows == 0:
            first_row = y
        for x in range(w):
            mcu = []
            for p in shifted:
                d = (p[y][x] - predict(p, x, y, psv, first_row, precision, pt)) & 0xFFFF
                mcu.append(d - 65536 if d >= 32768 else d)
            diffs.append(mcu)
    freq = {}
    for mcu in diffs:
        for d in mcu:
            s = 16 if d == -32768 else category(d)
            freq[s] = freq.get(s, 0) + 1
    counts, symbols, codes = optimal_table(freq)
    out = bytearray(b"\xFF\xD8")
    if jfif:
        out += seg(0xE0, b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00")
    ids = [1, 2, 3][:len(planes)] if len(planes) == 3 else [1]
    sof = struct.pack(">BHHB", precision, h, w, len(planes)) + b"".join(bytes([i, 0x11, 0]) for i in ids)
    out += seg(0xC3, sof)
    out += dht(0, 0, counts, symbols)
    restart = restart_rows * w
    if restart:
        out += seg(0xDD, struct.pack(">H", restart))
    out += seg(0xDA, bytes([len(ids)]) + b"".join(bytes([i, 0]) for i in ids) + bytes([psv, 0, pt]))
    bo = BitOut()
    data = bytearray()
    rst = 0
    for n, mcu in enumerate(diffs):
        if restart and n and n % restart == 0:
            data += bo.flush() + bytes([0xFF, 0xD0 + rst])
            rst = (rst + 1) % 8
            bo = BitOut()
        for d in mcu:
            if d == -32768:
                bo.put(*codes[16])
                continue
            s = category(d)
            bo.put(*codes[s])
            if s:
                bo.put(s, extra(d, s))
    data += bo.flush()
    out += data + b"\xFF\xD9"
    return bytes(out)


# ---------------------------------------------------------------- 12-bit DCT (SOF1)

def fdct(block):
    out = [0.0] * 64
    for v in range(8):
        for u in range(8):
            s = 0.0
            for y in range(8):
                for x in range(8):
                    s += block[y * 8 + x] * math.cos((2 * x + 1) * u * math.pi / 16) * math.cos((2 * y + 1) * v * math.pi / 16)
            cu = 1 / math.sqrt(2) if u == 0 else 1
            cv = 1 / math.sqrt(2) if v == 0 else 1
            out[v * 8 + u] = 0.25 * cu * cv * s
    return out


def idct(coef):
    out = [0.0] * 64
    for y in range(8):
        for x in range(8):
            s = 0.0
            for v in range(8):
                for u in range(8):
                    cu = 1 / math.sqrt(2) if u == 0 else 1
                    cv = 1 / math.sqrt(2) if v == 0 else 1
                    s += cu * cv * coef[v * 8 + u] * math.cos((2 * x + 1) * u * math.pi / 16) * math.cos((2 * y + 1) * v * math.pi / 16)
            out[y * 8 + x] = 0.25 * s
    return out


def write_12bit(planes, quality_table, rgb):
    """planes: 12-bit samples, h = v = 1; returns (file, decoded 12-bit planes)."""
    h, w = len(planes[0]), len(planes[0][0])
    bw, bh = -(-w // 8), -(-h // 8)
    blocks, decoded = [], []
    for p in planes:
        pb, dec = [], [[0] * (bw * 8) for _ in range(bh * 8)]
        for by in range(bh):
            for bx in range(bw):
                samples = [p[min(by * 8 + y, h - 1)][min(bx * 8 + x, w - 1)] - 2048 for y in range(8) for x in range(8)]
                q = [int(round(c / quality_table[i])) for i, c in enumerate(fdct(samples))]
                pb.append(q)
                rec = idct([q[i] * quality_table[i] for i in range(64)])
                for y in range(8):
                    for x in range(8):
                        dec[by * 8 + y][bx * 8 + x] = min(4095, max(0, int(round(rec[y * 8 + x])) + 2048))
        blocks.append(pb)
        decoded.append([row[:w] for row in dec[:h]])
    # symbols per table: one DC and one AC table for all components
    dcf, acf, symbols_per_block = {}, {}, []
    for ci, pb in enumerate(blocks):
        pred = 0
        for q in pb:
            seq = []
            d = q[0] - pred
            pred = q[0]
            s = category(d)
            dcf[s] = dcf.get(s, 0) + 1
            seq.append(("dc", s, d))
            run = 0
            last = max([k for k in range(1, 64) if q[ZIGZAG[k]]], default=0)
            for k in range(1, last + 1):
                v = q[ZIGZAG[k]]
                if v == 0:
                    run += 1
                    continue
                while run > 15:
                    acf[0xF0] = acf.get(0xF0, 0) + 1
                    seq.append(("ac", 0xF0, 0))
                    run -= 16
                s = category(v)
                assert s <= 14, "12-bit AC magnitude"
                sym = (run << 4) | s
                acf[sym] = acf.get(sym, 0) + 1
                seq.append(("ac", sym, v))
                run = 0
            if last < 63:
                acf[0] = acf.get(0, 0) + 1
                seq.append(("ac", 0, 0))
            symbols_per_block.append((ci, seq))
    dcc, dcs, dccodes = optimal_table(dcf)
    acc, acs, accodes = optimal_table(acf)
    out = bytearray(b"\xFF\xD8")
    # 16-bit quantization table (Pq = 1)
    out += seg(0xDB, bytes([0x10]) + b"".join(struct.pack(">H", quality_table[ZIGZAG[k]]) for k in range(64)))
    ids = [ord("R"), ord("G"), ord("B")] if rgb else [1]
    out += seg(0xC1, struct.pack(">BHHB", 12, h, w, len(planes)) + b"".join(bytes([i, 0x11, 0]) for i in ids))
    out += dht(0, 0, dcc, dcs) + dht(1, 0, acc, acs)
    out += seg(0xDA, bytes([len(ids)]) + b"".join(bytes([i, 0]) for i in ids) + bytes([0, 63, 0]))
    bo = BitOut()
    per = {ci: [seq for c, seq in symbols_per_block if c == ci] for ci in range(len(planes))}
    for b in range(bw * bh):  # interleaved, one block per component per MCU
        for ci in range(len(planes)):
            for kind, sym, v in per[ci][b]:
                codes = dccodes if kind == "dc" else accodes
                bo.put(*codes[sym])
                s = sym if kind == "dc" else sym & 15
                if s:
                    bo.put(s, extra(v, s))
    out += bo.flush() + b"\xFF\xD9"
    return bytes(out), decoded


# ---------------------------------------------------------------- fixtures

# ---------------------------------------------------------------- lossless arithmetic and hierarchical (T.81 Annex H, J)

def classify(d, L, U):
    a = abs(d)
    if a <= (0 if L == 0 else 1 << (L - 1)):
        return 0
    if a <= (1 << U):
        return 1 if d > 0 else 2
    return 3 if d > 0 else 4


def encode_ll_diff(enc, stats, s0, x1, v):
    """The DC-style coding of one difference with the Table H.3 contexts."""
    if v == 0:
        enc.encode(stats, s0, 0)
        return
    enc.encode(stats, s0, 1)
    if v > 0:
        enc.encode(stats, s0 + 1, 0)
        st = s0 + 2
    else:
        v = -v
        enc.encode(stats, s0 + 1, 1)
        st = s0 + 3
    mag = 0
    v -= 1
    if v:
        enc.encode(stats, st, 1)
        mag = 1
        v2 = v >> 1
        st = x1
        while v2:
            enc.encode(stats, st, 1)
            mag <<= 1
            st += 1
            v2 >>= 1
    enc.encode(stats, st, 0)
    st += 14
    mag >>= 1
    while mag:
        enc.encode(stats, st, 1 if mag & v else 0)
        mag >>= 1


def lossless_diffs(planes, precision, psv, pt, restart_rows):
    """Per sample (row-major) the coded differences of every component, h = v = 1;
    psv 0: no prediction (differential frames: the planes are the differences)."""
    h, w = len(planes[0]), len(planes[0][0])
    shifted = [[[s >> pt for s in row] for row in p] for p in planes]
    out = []
    first_row = 0
    for y in range(h):
        if restart_rows and y and y % restart_rows == 0:
            first_row = y
        row = []
        for x in range(w):
            mcu = []
            for p in shifted:
                pred = 0 if psv == 0 else predict(p, x, y, psv, first_row, precision, pt)
                d = (p[y][x] - pred) & 0xFFFF
                mcu.append(d - 65536 if d >= 32768 else d)
            row.append(mcu)
        out.append(row)
    return out


def lossless_frame(planes, precision, psv, pt=0, restart_rows=0, arithmetic=False, differential=False, ids=None,
                   cond=(0, 1)):
    """SOFn + tables + SOS + data of one lossless frame (no SOI/EOI)."""
    h, w = len(planes[0]), len(planes[0][0])
    ids = ids or ([1, 2, 3] if len(planes) == 3 else [1])
    diffs = lossless_diffs(planes, precision, psv, pt, restart_rows)
    marker = {(False, False): 0xC3, (True, False): 0xCB, (False, True): 0xC7, (True, True): 0xCF}[(arithmetic, differential)]
    out = bytearray(seg(marker, struct.pack(">BHHB", precision, h, w, len(planes)) + b"".join(bytes([i, 0x11, 0]) for i in ids)))
    restart = restart_rows * w
    if arithmetic:
        if cond != (0, 1):
            out += seg(0xCC, bytes([0, (cond[1] << 4) | cond[0]]))
    else:
        freq = {}
        for row in diffs:
            for mcu in row:
                for d in mcu:
                    s = 16 if d == -32768 else category(d)
                    freq[s] = freq.get(s, 0) + 1
        counts, symbols, codes = optimal_table(freq)
        out += dht(0, 0, counts, symbols)
    if restart:
        out += seg(0xDD, struct.pack(">H", restart))
    out += seg(0xDA, bytes([len(ids)]) + b"".join(bytes([i, 0]) for i in ids) + bytes([psv, 0, pt]))
    data = bytearray()
    rst = 0
    L, U = cond
    if arithmetic:
        enc, stats = ArithEncoder(), bytearray(160)
        prev = None  # the differences of the line above (None: the first line of the scan / interval)
        for y in range(h):
            if restart_rows and y and y % restart_rows == 0:
                data += enc.finish() + bytes([0xFF, 0xD0 + rst])
                rst = (rst + 1) % 8
                enc, stats, prev = ArithEncoder(), bytearray(160), None
            for x in range(w):
                for c in range(len(planes)):
                    d = diffs[y][x][c]
                    da = diffs[y][x - 1][c] if x > 0 else 0
                    db = prev[x][c] if prev is not None else 0
                    cb = classify(db, L, U)
                    encode_ll_diff(enc, stats, (classify(da, L, U) * 5 + cb) * 4, 129 if cb >= 3 else 100, d)
            prev = diffs[y]
        data += enc.finish()
    else:
        bo = BitOut()
        for y in range(h):
            if restart_rows and y and y % restart_rows == 0:
                data += bo.flush() + bytes([0xFF, 0xD0 + rst])
                rst = (rst + 1) % 8
                bo = BitOut()
            for mcu in diffs[y]:
                for d in mcu:
                    if d == -32768:
                        bo.put(*codes[16])
                        continue
                    s = category(d)
                    bo.put(*codes[s])
                    if s:
                        bo.put(s, extra(d, s))
        data += bo.flush()
    return bytes(out + data)


def dhp(precision, w, h, ids):
    return seg(0xDE, struct.pack(">BHHB", precision, h, w, len(ids)) + b"".join(bytes([i, 0x11, 0]) for i in ids))


def exp_both():
    return seg(0xDF, bytes([0x11]))


def downsample(plane):
    h, w = len(plane), len(plane[0])
    return [[sum(plane[min(2 * y + j, h - 1)][min(2 * x + i, w - 1)] for i in (0, 1) for j in (0, 1)) // 4
             for x in range(-(-w // 2))] for y in range(-(-h // 2))]


def upsample(plane, w, h):
    """J.1.1.2: horizontally, then vertically; (Ra + Rb) / 2 truncated, the last column/line
    replicated; cut to w x h."""
    rows = []
    for row in plane:
        n = len(row)
        out = []
        for x in range(n):
            out += [row[x], (row[x] + row[min(x + 1, n - 1)]) // 2]
        rows.append(out)
    full = []
    for y in range(len(rows)):
        a, b = rows[y], rows[min(y + 1, len(rows) - 1)]
        full += [a, [(a[i] + b[i]) // 2 for i in range(len(a))]]
    return [row[:w] for row in full[:h]]


def dct_frame(planes, qtable, differential, arithmetic, ids, precision=8):
    """One sequential DCT frame (h = v = 1, interleaved): segment bytes and the reconstruction
    (non-differential: the samples; differential: the decoded differences, no level shift)."""
    h, w = len(planes[0]), len(planes[0][0])
    bw, bh = -(-w // 8), -(-h // 8)
    shift = 0 if differential else 1 << (precision - 1)
    blocks, recon = [], []
    for p in planes:
        pb, rec = [], [[0] * (bw * 8) for _ in range(bh * 8)]
        for by in range(bh):
            for bx in range(bw):
                samples = [p[min(by * 8 + y, h - 1)][min(bx * 8 + x, w - 1)] - shift for y in range(8) for x in range(8)]
                q = [int(round(c / qtable[i])) for i, c in enumerate(fdct(samples))]
                pb.append(q)
                r = idct([q[i] * qtable[i] for i in range(64)])
                for y in range(8):
                    for x in range(8):
                        v = int(round(r[y * 8 + x])) + shift
                        rec[by * 8 + y][bx * 8 + x] = v if differential else min((1 << precision) - 1, max(0, v))
        blocks.append(pb)
        recon.append([row[:w] for row in rec[:h]])
    marker = {(False, False): 0xC1, (True, False): 0xC9, (False, True): 0xC5, (True, True): 0xCD}[(arithmetic, differential)]
    out = bytearray(seg(0xDB, bytes([0x10]) + b"".join(struct.pack(">H", qtable[ZIGZAG[k]]) for k in range(64))))
    out += seg(marker, struct.pack(">BHHB", precision, h, w, len(planes)) + b"".join(bytes([i, 0x11, 0]) for i in ids))
    if arithmetic:
        out += seg(0xDA, bytes([len(ids)]) + b"".join(bytes([i, 0]) for i in ids) + bytes([0, 63, 0]))
        st = ArithScan([(0, 1, 5)] * 4)
        for b in range(bw * bh):
            for ci in range(len(planes)):
                blk = blocks[ci][b]
                if differential:
                    st.last[ci] = 0  # (no DC prediction)
                st.dc_value(ci, 0, blk[0])
                st.ac_first(0, blk, 1, 63, 0)
        return bytes(out) + st.enc.finish(), recon
    dcf, acf, seqs = {}, {}, []
    for ci, pb in enumerate(blocks):
        pred = 0
        for q in pb:
            seq = []
            d = q[0] if differential else q[0] - pred
            pred = q[0]
            s = category(d)
            dcf[s] = dcf.get(s, 0) + 1
            seq.append(("dc", s, d))
            run = 0
            last = max([k for k in range(1, 64) if q[ZIGZAG[k]]], default=0)
            for k in range(1, last + 1):
                v = q[ZIGZAG[k]]
                if v == 0:
                    run += 1
                    continue
                while run > 15:
                    acf[0xF0] = acf.get(0xF0, 0) + 1
                    seq.append(("ac", 0xF0, 0))
                    run -= 16
                s = category(v)
                assert s <= 15
                sym = (run << 4) | s
                acf[sym] = acf.get(sym, 0) + 1
                seq.append(("ac", sym, v))
                run = 0
            if last < 63:
                acf[0] = acf.get(0, 0) + 1
                seq.append(("ac", 0, 0))
            seqs.append((ci, seq))
    dcc, dcs, dccodes = optimal_table(dcf)
    acc, acs, accodes = optimal_table(acf)
    out += dht(0, 0, dcc, dcs) + dht(1, 0, acc, acs)
    out += seg(0xDA, bytes([len(ids)]) + b"".join(bytes([i, 0]) for i in ids) + bytes([0, 63, 0]))
    per = {ci: [seq for c, seq in seqs if c == ci] for ci in range(len(planes))}
    bo = BitOut()
    for b in range(bw * bh):
        for ci in range(len(planes)):
            for kind, sym, v in per[ci][b]:
                bo.put(*(dccodes if kind == "dc" else accodes)[sym])
                s = sym if kind == "dc" else sym & 15
                if s:
                    bo.put(s, extra(v, s))
    return bytes(out) + bo.flush(), recon


def hierarchical_lossless(planes, precision, arithmetic, ids):
    h, w = len(planes[0]), len(planes[0][0])
    small = [downsample(p) for p in planes]
    ref = [upsample(s, w, h) for s in small]
    diff = [[[(planes[c][y][x] - ref[c][y][x]) & 0xFFFF for x in range(w)] for y in range(h)] for c in range(len(planes))]
    return (b"\xFF\xD8" + dhp(precision, w, h, ids) + lossless_frame(small, precision, 1, arithmetic=arithmetic, ids=ids) +
            exp_both() + lossless_frame(diff, precision, 0, arithmetic=arithmetic, differential=True, ids=ids) + b"\xFF\xD9")


def hierarchical_dct(planes, qtable, arithmetic, ids, final_lossless):
    """DCT at half size, a differential DCT frame at full size, optionally a final
    differential lossless frame. Returns the file and the expected 8-bit planes."""
    h, w = len(planes[0]), len(planes[0][0])
    small = [downsample(p) for p in planes]
    f1, rec1 = dct_frame(small, qtable, False, arithmetic, ids)
    ref = [upsample(r, w, h) for r in rec1]
    diff = [[[planes[c][y][x] - ref[c][y][x] for x in range(w)] for y in range(h)] for c in range(len(planes))]
    f2, d2 = dct_frame(diff, qtable, True, arithmetic, ids)
    rec2 = [[[min(255, max(0, ref[c][y][x] + d2[c][y][x])) for x in range(w)] for y in range(h)] for c in range(len(planes))]
    body = dhp(8, w, h, ids) + f1 + exp_both() + f2
    if not final_lossless:
        return b"\xFF\xD8" + body + b"\xFF\xD9", rec2
    last = [[[(planes[c][y][x] - rec2[c][y][x]) & 0xFFFF for x in range(w)] for y in range(h)] for c in range(len(planes))]
    body += lossless_frame(last, 8, 0, arithmetic=arithmetic, differential=True, ids=ids)
    return b"\xFF\xD8" + body + b"\xFF\xD9", planes


def to8(v, maxval):
    return (v * 255 + maxval // 2) // maxval


def main():
    os.makedirs(OUT, exist_ok=True)
    lines = []

    def save(name, data, rgba, w, h, maxdiff):
        with open(os.path.join(OUT, name + ".jpg"), "wb") as f:
            f.write(data)
        with open(os.path.join(OUT, name + ".rgba"), "wb") as f:
            f.write(rgba)
        lines.append(f"{name}.jpg {w} {h} {maxdiff}")

    def pillow_ref(data):
        im = Image.open(io.BytesIO(data))
        im.load()
        return im.convert("RGBA").tobytes()

    photo = Image.open(SOURCE).convert("RGB")
    part = photo.crop((20, 20, 137, 99))  # 117 x 79: partial MCUs at the right and bottom
    # ---- arithmetic coding: the coefficients of Pillow baseline files
    for sub, name in ((2, "420"), (0, "444")):
        buf = io.BytesIO()
        part.save(buf, "JPEG", quality=85, subsampling=sub)
        src = read_baseline(buf.getvalue())
        w, h = src["width"], src["height"]
        data = write_arithmetic(src, False)
        save(f"arith_seq_{name}", data, pillow_ref(data), w, h, 6)
        data = write_arithmetic(src, False, restart=5, cond=[(1, 3, 8), (0, 2, 3), (0, 1, 5), (0, 1, 5)])
        save(f"arith_seq_{name}_restart_dac", data, pillow_ref(data), w, h, 6)
        ids = [c["id"] for c in src["comps"]]
        scans = [(ids, 0, 0, 0, 1)]
        for i in ids:
            scans += [([i], 1, 5, 0, 2), ([i], 6, 63, 0, 2)]
        for i in ids:
            scans += [([i], 1, 63, 2, 1)]
        scans += [(ids, 0, 0, 1, 0)]
        for i in ids:
            scans += [([i], 1, 63, 1, 0)]
        data = write_arithmetic(src, True, scans)
        save(f"arith_prog_{name}", data, pillow_ref(data), w, h, 6)
        data = write_arithmetic(src, True, scans, restart=3)
        save(f"arith_prog_{name}_restart", data, pillow_ref(data), w, h, 6)
    gray = part.convert("L")
    buf = io.BytesIO()
    gray.save(buf, "JPEG", quality=90)
    src = read_baseline(buf.getvalue())
    data = write_arithmetic(src, False)
    save("arith_seq_gray", data, pillow_ref(data), src["width"], src["height"], 6)

    # ---- lossless
    small = photo.crop((40, 30, 104, 78))  # 64 x 48
    w, h = small.size
    rgb = [[[small.getpixel((x, y))[c] for x in range(w)] for y in range(h)] for c in range(3)]

    def ramp16(x, y):
        return (x * 997 + y * 4093 + ((x * y) % 61) * 1031) % 65536

    for psv in range(1, 8):
        data = write_lossless(rgb, 8, psv)
        ref = bytes(b for y in range(h) for x in range(w) for b in (rgb[0][y][x], rgb[1][y][x], rgb[2][y][x], 255))
        save(f"lossless_rgb8_p{psv}", data, ref, w, h, 0)
    # point transform and restarts: the low bits are dropped
    data = write_lossless(rgb, 8, 4, pt=2, restart_rows=5)
    ref = bytes(b for y in range(h) for x in range(w) for b in tuple((rgb[c][y][x] >> 2) << 2 for c in range(3)) + (255,))
    save("lossless_rgb8_pt2_restart", data, ref, w, h, 0)
    for bits, psv in ((16, 1), (16, 6), (12, 7), (2, 1)):
        maxval = (1 << bits) - 1
        g = [[ramp16(x, y) >> (16 - bits) for x in range(w)] for y in range(h)]
        data = write_lossless([g], bits, psv, restart_rows=7 if bits == 16 else 0)
        ref = bytes(b for y in range(h) for x in range(w) for b in (to8(g[y][x], maxval),) * 3 + (255,))
        save(f"lossless_gray{bits}_p{psv}", data, ref, w, h, 0)

    # an independent lossless encoder: FFmpeg's ljpeg (YCbCr 4:4:4 with 1x2 sampling factors; its RGB
    # mode is non-standard). It writes no JFIF marker, so libjpeg (and we) read the components as
    # RGB: the reference is FFmpeg's own decode of the Y, Cb, Cr planes, exactly.
    if shutil.which("ffmpeg"):
        with tempfile.TemporaryDirectory() as tmp:
            png, jpg, raw = (os.path.join(tmp, n) for n in ("in.png", "out.jpg", "out.rgba"))
            small.save(png)
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", png, "-c:v", "ljpeg", "-pred", "2", "-pix_fmt", "yuvj444p",
                            "-frames:v", "1", jpg], check=True)
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", jpg, "-f", "rawvideo", "-pix_fmt", "yuvj444p", raw],
                           check=True)
            data, planes = open(jpg, "rb").read(), open(raw, "rb").read()
        n = w * h
        ref = bytes(b for i in range(n) for b in (planes[i], planes[n + i], planes[2 * n + i], 255))
        save("lossless_ffmpeg_yuv444", data, ref, w, h, 0)

    # lossless with arithmetic coding (SOF11): predictors, conditioning bounds, restarts, 16 bit
    g16 = [[ramp16(x, y) for x in range(w)] for y in range(h)]
    for psv, pt, rows, cond in ((1, 0, 0, (0, 1)), (4, 0, 5, (1, 3)), (7, 1, 0, (0, 2))):
        data = b"\xFF\xD8" + lossless_frame(rgb, 8, psv, pt, rows, arithmetic=True, cond=cond) + b"\xFF\xD9"
        ref = bytes(b for y in range(h) for x in range(w) for b in tuple((rgb[c][y][x] >> pt) << pt for c in range(3)) + (255,))
        save(f"lossless_arith_rgb8_p{psv}", data, ref, w, h, 0)
    data = b"\xFF\xD8" + lossless_frame([g16], 16, 6, 0, 7, arithmetic=True) + b"\xFF\xD9"
    ref = bytes(b for y in range(h) for x in range(w) for b in (to8(g16[y][x], 65535),) * 3 + (255,))
    save("lossless_arith_gray16_p6", data, ref, w, h, 0)

    # hierarchical: lossless (half size, then a differential lossless frame: exact) ...
    for arith in (False, True):
        tag = "arith" if arith else "huff"
        data = hierarchical_lossless(rgb, 8, arith, [1, 2, 3])
        ref = bytes(b for y in range(h) for x in range(w) for b in (rgb[0][y][x], rgb[1][y][x], rgb[2][y][x], 255))
        save(f"hier_lossless_rgb8_{tag}", data, ref, w, h, 0)
        data = hierarchical_lossless([g16], 16, arith, [1])
        ref = bytes(b for y in range(h) for x in range(w) for b in (to8(g16[y][x], 65535),) * 3 + (255,))
        save(f"hier_lossless_gray16_{tag}", data, ref, w, h, 0)
    # ... and DCT (half size, a differential DCT frame; with a last lossless frame: exact)
    qh = [max(1, int(3 + i * 0.5)) for i in range(64)]
    rgb_ids = [ord("R"), ord("G"), ord("B")]
    for arith in (False, True):
        tag = "arith" if arith else "huff"
        for final in (False, True):
            data, exp_planes = hierarchical_dct(rgb, qh, arith, rgb_ids, final)
            ref = bytes(b for y in range(h) for x in range(w) for b in tuple(exp_planes[c][y][x] for c in range(3)) + (255,))
            save(f"hier_dct_rgb_{tag}{'_lossless' if final else ''}", data, ref, w, h, 1)

    # ---- 12-bit DCT
    q = [max(1, int(4 + i * 0.75)) for i in range(64)]  # (natural order, finer than 8-bit q85)
    tw, th = 40, 24
    crop = photo.crop((100, 60, 100 + tw, 60 + th))
    planes = [[[(crop.getpixel((x, y))[c] * 4095 + 127) // 255 + ((x * 7 + y * 3) % 5) for x in range(tw)] for y in range(th)]
              for c in range(3)]
    planes = [[[min(4095, v) for v in row] for row in p] for p in planes]
    data, dec = write_12bit(planes, q, True)
    ref = bytes(b for y in range(th) for x in range(tw) for b in tuple(to8(dec[c][y][x], 4095) for c in range(3)) + (255,))
    save("dct12_rgb", data, ref, tw, th, 1)
    data, dec = write_12bit(planes[1:2], q, False)
    ref = bytes(b for y in range(th) for x in range(tw) for b in (to8(dec[0][y][x], 4095),) * 3 + (255,))
    save("dct12_gray", data, ref, tw, th, 1)

    # libjpeg-turbo's own test images (independent encoders): arithmetic (reference: Pillow) and
    # 12 bit (nothing here decodes it: compared with the 8-bit decode of the same picture, loosely)
    for name in ("testimgari", "testorig"):
        data = open(os.path.join(IJG, name + ".jpg"), "rb").read()
        im = Image.open(io.BytesIO(data))
        save(name, data, pillow_ref(data), im.width, im.height, 6)
    data = open(os.path.join(IJG, "testorig12.jpg"), "rb").read()
    ppm = Image.open(SOURCE)
    save("testorig12", data, ppm.convert("RGBA").tobytes(), ppm.width, ppm.height, "16 1.0")

    with open(os.path.join(OUT, "manifest.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print(len(lines), "fixtures written to", OUT)


if __name__ == "__main__":
    main()
