// ICC profiles: parsing (matrix/TRC, gray, lut8/lut16/lutAtoB), the built-in profiles
// (written as ICC v4), and the color transforms between them (per-channel tables and one
// matrix, or the source's own CLUT with tetrahedral interpolation).

#include "color/icc.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "codecs/byte_reader.h"
#include "io/file_io.h"

namespace lmb {

namespace detail {
namespace {

constexpr double kD50[3] = {0.9642, 1.0, 0.8249};

std::uint32_t sig(const char* s) {
    return (std::uint32_t{static_cast<std::uint8_t>(s[0])} << 24) | (std::uint32_t{static_cast<std::uint8_t>(s[1])} << 16) |
           (std::uint32_t{static_cast<std::uint8_t>(s[2])} << 8) | std::uint32_t{static_cast<std::uint8_t>(s[3])};
}

double s15(const std::uint8_t* p) { return static_cast<std::int32_t>(readBe32(p)) / 65536.0; }

Mat3 inverse(const Mat3& m) {
    const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                       m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    Mat3 r{};
    if (det == 0.0)
        return r;
    r[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / det;
    r[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det;
    r[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det;
    r[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / det;
    r[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det;
    r[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det;
    r[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / det;
    r[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det;
    r[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det;
    return r;
}

Mat3 multiply(const Mat3& a, const Mat3& b) {
    Mat3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                r[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] +=
                    a[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] * b[static_cast<std::size_t>(k)][static_cast<std::size_t>(j)];
    return r;
}

void apply3(const Mat3& m, const double in[3], double out[3]) {
    for (std::size_t i = 0; i < 3; ++i)
        out[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2];
}

// ---- parsing ----
struct Reader {
    const std::uint8_t* d;
    std::size_t n;
    bool ok(std::size_t off, std::size_t len) const { return off <= n && len <= n - off; }
};

bool parseCurve(const Reader& r, std::size_t off, std::size_t avail, IccCurve& c, std::size_t* used) {
    if (!r.ok(off, 12) || avail < 12)
        return false;
    const std::uint8_t* p = r.d + off;
    const std::uint32_t type = readBe32(p);
    if (type == sig("curv")) {
        const std::size_t count = readBe32(p + 8);
        if (!r.ok(off + 12, count * 2) || 12 + count * 2 > avail)
            return false;
        if (count == 0) {
            c.kind = IccCurve::Kind::Identity;
        } else if (count == 1) {
            c.kind = IccCurve::Kind::Gamma;
            c.gamma = readBe16(p + 12) / 256.0;
        } else {
            c.kind = IccCurve::Kind::Table;
            c.table.resize(count);
            for (std::size_t i = 0; i < count; ++i)
                c.table[i] = readBe16(p + 12 + 2 * i) / 65535.0;
        }
        if (used)
            *used = (12 + count * 2 + 3) & ~std::size_t{3};
        return true;
    }
    if (type == sig("para")) {
        static constexpr int kParams[5] = {1, 3, 4, 5, 7};
        const int fn = readBe16(p + 8);
        if (fn > 4)
            return false;
        const std::size_t len = 12 + 4 * static_cast<std::size_t>(kParams[fn]);
        if (!r.ok(off, len) || len > avail)
            return false;
        c.kind = IccCurve::Kind::Parametric;
        c.function = fn;
        c.p = {1, 1, 0, 0, 0, 0, 0};
        for (int i = 0; i < kParams[fn]; ++i)
            c.p[static_cast<std::size_t>(i)] = s15(p + 12 + 4 * i);
        if (used)
            *used = (len + 3) & ~std::size_t{3};
        return true;
    }
    return false;
}

std::string readText(const Reader& r, std::size_t off, std::size_t len) {
    if (!r.ok(off, len) || len < 12)
        return {};
    const std::uint8_t* p = r.d + off;
    const std::uint32_t type = readBe32(p);
    if (type == sig("desc")) { // v2 textDescriptionType: ASCII
        const std::size_t count = readBe32(p + 8);
        if (12 + count > len || count == 0)
            return {};
        std::string s(reinterpret_cast<const char*>(p + 12), count);
        return s.substr(0, s.find('\0'));
    }
    if (type == sig("mluc")) { // v4: the first record, UTF-16BE -> UTF-8 (BMP only)
        const std::size_t records = readBe32(p + 8);
        if (records == 0 || len < 28)
            return {};
        const std::size_t sl = readBe32(p + 20), so = readBe32(p + 24);
        if (so + sl > len)
            return {};
        std::string s;
        for (std::size_t i = 0; i + 1 < sl; i += 2) {
            const unsigned u = readBe16(p + so + i);
            if (u == 0)
                break;
            if (u < 0x80) {
                s += static_cast<char>(u);
            } else if (u < 0x800) {
                s += static_cast<char>(0xC0 | (u >> 6));
                s += static_cast<char>(0x80 | (u & 0x3F));
            } else {
                s += static_cast<char>(0xE0 | (u >> 12));
                s += static_cast<char>(0x80 | ((u >> 6) & 0x3F));
                s += static_cast<char>(0x80 | (u & 0x3F));
            }
        }
        return s;
    }
    if (type == sig("text"))
        return std::string(reinterpret_cast<const char*>(p + 8), len - 8).substr(0, std::string(reinterpret_cast<const char*>(p + 8), len - 8).find('\0'));
    return {};
}

bool readXyz(const Reader& r, std::size_t off, std::size_t len, double out[3]) {
    if (!r.ok(off, 20) || len < 20 || readBe32(r.d + off) != sig("XYZ "))
        return false;
    for (int i = 0; i < 3; ++i)
        out[i] = s15(r.d + off + 8 + 4 * static_cast<std::size_t>(i));
    return true;
}

ColorModel modelOf(std::uint32_t cs) {
    if (cs == sig("RGB "))
        return ColorModel::Rgb;
    if (cs == sig("GRAY"))
        return ColorModel::Gray;
    if (cs == sig("CMYK"))
        return ColorModel::Cmyk;
    if (cs == sig("Lab "))
        return ColorModel::Lab;
    if (cs == sig("XYZ "))
        return ColorModel::Xyz;
    return ColorModel::Unknown;
}

bool parseMft(const Reader& r, std::size_t off, std::size_t len, IccLut& lut) {
    if (!r.ok(off, 48) || len < 48)
        return false;
    const std::uint8_t* p = r.d + off;
    const bool sixteen = readBe32(p) == sig("mft2");
    lut.encoding = sixteen ? IccLut::Encoding::Mft16 : IccLut::Encoding::Mft8;
    lut.inputs = p[8];
    lut.outputs = p[9];
    const int g = p[10];
    if (lut.inputs < 1 || lut.inputs > 8 || lut.outputs < 1 || lut.outputs > 8 || g < 2)
        return false;
    std::size_t inEntries = 256, outEntries = 256, pos = 48;
    const std::size_t sample = sixteen ? 2 : 1;
    if (sixteen) {
        if (len < 52)
            return false;
        inEntries = readBe16(p + 48);
        outEntries = readBe16(p + 50);
        pos = 52;
        if (inEntries < 2 || outEntries < 2)
            return false;
    }
    std::size_t clutSize = 1;
    for (int i = 0; i < lut.inputs; ++i) {
        clutSize *= static_cast<std::size_t>(g);
        if (clutSize > (1u << 24))
            return false;
    }
    const std::size_t need = pos + sample * (static_cast<std::size_t>(lut.inputs) * inEntries +
                                             clutSize * static_cast<std::size_t>(lut.outputs) +
                                             static_cast<std::size_t>(lut.outputs) * outEntries);
    if (need > len || !r.ok(off, need))
        return false;
    auto value = [&](std::size_t at) { return sixteen ? readBe16(p + at) / 65535.0 : p[at] / 255.0; };
    auto table = [&](std::size_t entries, IccCurve& c) {
        c.kind = IccCurve::Kind::Table;
        c.table.resize(entries);
        for (std::size_t i = 0; i < entries; ++i, pos += sample)
            c.table[i] = value(pos);
    };
    lut.aCurves.resize(static_cast<std::size_t>(lut.inputs));
    for (IccCurve& c : lut.aCurves)
        table(inEntries, c);
    lut.grid.assign(static_cast<std::size_t>(lut.inputs), g);
    lut.clut.resize(clutSize * static_cast<std::size_t>(lut.outputs));
    for (double& v : lut.clut) {
        v = value(pos);
        pos += sample;
    }
    lut.bCurves.resize(static_cast<std::size_t>(lut.outputs));
    for (IccCurve& c : lut.bCurves)
        table(outEntries, c);
    return true;
}

bool parseCurveSet(const Reader& r, std::size_t off, std::size_t end, int count, std::vector<IccCurve>& out) {
    out.resize(static_cast<std::size_t>(count));
    for (IccCurve& c : out) {
        std::size_t used = 0;
        if (off >= end || !parseCurve(r, off, end - off, c, &used))
            return false;
        off += used;
    }
    return true;
}

bool parseMab(const Reader& r, std::size_t off, std::size_t len, IccLut& lut) {
    if (!r.ok(off, 32) || len < 32)
        return false;
    const std::uint8_t* p = r.d + off;
    lut.encoding = IccLut::Encoding::V4;
    lut.inputs = p[8];
    lut.outputs = p[9];
    if (lut.inputs < 1 || lut.inputs > 8 || lut.outputs < 1 || lut.outputs > 8)
        return false;
    const std::size_t oB = readBe32(p + 12), oMat = readBe32(p + 16), oM = readBe32(p + 20), oClut = readBe32(p + 24),
                      oA = readBe32(p + 28);
    const std::size_t end = off + len;
    if (oB == 0 || !parseCurveSet(r, off + oB, end, lut.outputs, lut.bCurves))
        return false;
    if (oMat) {
        if (lut.outputs != 3 || oMat + 48 > len)
            return false;
        lut.hasMatrix = true;
        for (std::size_t i = 0; i < 12; ++i)
            lut.matrix[i] = s15(p + oMat + 4 * i);
    }
    if (oM && !parseCurveSet(r, off + oM, end, lut.outputs, lut.mCurves))
        return false;
    if (oA && !parseCurveSet(r, off + oA, end, lut.inputs, lut.aCurves))
        return false;
    if (oClut) {
        if (oClut + 20 > len)
            return false;
        const std::uint8_t* c = p + oClut;
        std::size_t size = 1;
        lut.grid.resize(static_cast<std::size_t>(lut.inputs));
        for (int i = 0; i < lut.inputs; ++i) {
            lut.grid[static_cast<std::size_t>(i)] = c[i];
            if (c[i] < 2)
                return false;
            size *= c[i];
            if (size > (1u << 24))
                return false;
        }
        const int precision = c[16];
        if (precision != 1 && precision != 2)
            return false;
        const std::size_t count = size * static_cast<std::size_t>(lut.outputs);
        if (oClut + 20 + count * static_cast<std::size_t>(precision) > len)
            return false;
        lut.clut.resize(count);
        for (std::size_t i = 0; i < count; ++i)
            lut.clut[i] = precision == 2 ? readBe16(c + 20 + 2 * i) / 65535.0 : c[20 + i] / 255.0;
    } else if (lut.inputs != lut.outputs) {
        return false;
    }
    return true;
}

double finv(double t) { return t > 6.0 / 29.0 ? t * t * t : 3.0 * (6.0 / 29.0) * (6.0 / 29.0) * (t - 4.0 / 29.0); }

} // namespace

// ---- curves ----
double IccCurve::eval(double x) const {
    x = std::clamp(x, 0.0, 1.0);
    switch (kind) {
    case Kind::Identity:
        return x;
    case Kind::Gamma:
        return std::pow(x, gamma);
    case Kind::Table: {
        const double pos = x * static_cast<double>(table.size() - 1);
        const auto i = static_cast<std::size_t>(std::min(pos, static_cast<double>(table.size() - 2)));
        const double f = pos - static_cast<double>(i);
        return table[i] + (table[i + 1] - table[i]) * f;
    }
    case Kind::Parametric: {
        const double g = p[0], a = p[1], b = p[2], c = p[3], d = p[4], e = p[5], f = p[6];
        auto pw = [&](double v) { return v <= 0.0 ? 0.0 : std::pow(v, g); };
        switch (function) {
        case 0: return pw(x);
        case 1: return x >= -b / a ? pw(a * x + b) : 0.0;
        case 2: return x >= -b / a ? pw(a * x + b) + c : c;
        case 3: return x >= d ? pw(a * x + b) : c * x;
        default: return x >= d ? pw(a * x + b) + e : c * x + f;
        }
    }
    }
    return x;
}

bool IccCurve::isIdentity() const {
    if (kind == Kind::Identity)
        return true;
    for (int i = 0; i <= 16; ++i)
        if (std::abs(eval(i / 16.0) - i / 16.0) > 1e-4)
            return false;
    return true;
}

// ---- LUTs ----
void IccLut::eval(const double* in, double* out) const {
    double a[8], c[8];
    for (int i = 0; i < inputs; ++i)
        a[i] = aCurves.empty() ? std::clamp(in[i], 0.0, 1.0) : aCurves[static_cast<std::size_t>(i)].eval(in[i]);
    clutStage(a, c);
    if (!mCurves.empty())
        for (int o = 0; o < outputs; ++o)
            c[o] = mCurves[static_cast<std::size_t>(o)].eval(c[o]);
    matrixStage(c);
    for (int o = 0; o < outputs; ++o)
        out[o] = bCurves.empty() ? c[o] : bCurves[static_cast<std::size_t>(o)].eval(c[o]);
}

void IccLut::matrixStage(double* c) const {
    if (hasMatrix) {
        const double x = c[0], y = c[1], z = c[2];
        for (std::size_t i = 0; i < 3; ++i)
            c[i] = matrix[3 * i] * x + matrix[3 * i + 1] * y + matrix[3 * i + 2] * z + matrix[9 + i];
    }
}

void IccLut::clutStage(const double* a, double* c) const {
    if (!grid.empty() && inputs == 3) { // tetrahedral interpolation (like LittleCMS)
        int i0[3];
        double r[3];
        for (std::size_t i = 0; i < 3; ++i) {
            const double pos = a[i] * (grid[i] - 1);
            i0[i] = std::min(static_cast<int>(pos), grid[i] - 2);
            r[i] = pos - i0[i];
        }
        const std::size_t sx = static_cast<std::size_t>(grid[1] * grid[2] * outputs), sy = static_cast<std::size_t>(grid[2] * outputs),
                          sz = static_cast<std::size_t>(outputs);
        const std::size_t base = static_cast<std::size_t>(i0[0]) * sx + static_cast<std::size_t>(i0[1]) * sy + static_cast<std::size_t>(i0[2]) * sz;
        auto C = [&](int x, int y, int z, int o) {
            return clut[base + static_cast<std::size_t>(x) * sx + static_cast<std::size_t>(y) * sy + static_cast<std::size_t>(z) * sz + static_cast<std::size_t>(o)];
        };
        const double rx = r[0], ry = r[1], rz = r[2];
        for (int o = 0; o < outputs; ++o) {
            const double c0 = C(0, 0, 0, o);
            double c1, c2, c3;
            if (rx >= ry && ry >= rz) {
                c1 = C(1, 0, 0, o) - c0, c2 = C(1, 1, 0, o) - C(1, 0, 0, o), c3 = C(1, 1, 1, o) - C(1, 1, 0, o);
            } else if (rx >= rz && rz >= ry) {
                c1 = C(1, 0, 0, o) - c0, c2 = C(1, 1, 1, o) - C(1, 0, 1, o), c3 = C(1, 0, 1, o) - C(1, 0, 0, o);
            } else if (rz >= rx && rx >= ry) {
                c1 = C(1, 0, 1, o) - C(0, 0, 1, o), c2 = C(1, 1, 1, o) - C(1, 0, 1, o), c3 = C(0, 0, 1, o) - c0;
            } else if (ry >= rx && rx >= rz) {
                c1 = C(1, 1, 0, o) - C(0, 1, 0, o), c2 = C(0, 1, 0, o) - c0, c3 = C(1, 1, 1, o) - C(1, 1, 0, o);
            } else if (ry >= rz && rz >= rx) {
                c1 = C(1, 1, 1, o) - C(0, 1, 1, o), c2 = C(0, 1, 0, o) - c0, c3 = C(0, 1, 1, o) - C(0, 1, 0, o);
            } else {
                c1 = C(1, 1, 1, o) - C(0, 1, 1, o), c2 = C(0, 1, 1, o) - C(0, 0, 1, o), c3 = C(0, 0, 1, o) - c0;
            }
            c[o] = c0 + c1 * rx + c2 * ry + c3 * rz;
        }
    } else if (!grid.empty()) { // multilinear interpolation in the grid
        for (int o = 0; o < outputs; ++o)
            c[o] = 0.0;
        int base[8];
        double frac[8];
        std::size_t stride[8];
        std::size_t s = static_cast<std::size_t>(outputs);
        for (int i = inputs - 1; i >= 0; --i) {
            stride[i] = s;
            s *= static_cast<std::size_t>(grid[static_cast<std::size_t>(i)]);
            const double pos = a[i] * (grid[static_cast<std::size_t>(i)] - 1);
            base[i] = std::min(static_cast<int>(pos), grid[static_cast<std::size_t>(i)] - 2);
            frac[i] = pos - base[i];
        }
        for (int corner = 0; corner < (1 << inputs); ++corner) {
            double w = 1.0;
            std::size_t at = 0;
            for (int i = 0; i < inputs; ++i) {
                const int bit = (corner >> i) & 1;
                w *= bit ? frac[i] : 1.0 - frac[i];
                at += static_cast<std::size_t>(base[i] + bit) * stride[i];
            }
            if (w == 0.0)
                continue;
            for (int o = 0; o < outputs; ++o)
                c[o] += w * clut[at + static_cast<std::size_t>(o)];
        }
    } else {
        for (int o = 0; o < outputs; ++o)
            c[o] = a[o];
    }
}

// ---- profiles ----
std::shared_ptr<const IccProfile> IccProfile::parse(const std::uint8_t* d, std::size_t n, std::string& error) {
    if (!d || n < 132 || readBe32(d + 36) != sig("acsp")) {
        error = "icc: not an ICC profile";
        return nullptr;
    }
    const std::size_t declared = readBe32(d);
    if (declared < 132 || declared > n) {
        error = "icc: truncated profile";
        return nullptr;
    }
    n = declared;
    auto prof = std::make_shared<IccProfile>();
    prof->data.assign(d, d + n);
    const Reader r{prof->data.data(), n};
    prof->model = modelOf(readBe32(d + 16));
    const std::uint32_t pcs = readBe32(d + 20);
    if (pcs != sig("XYZ ") && pcs != sig("Lab ")) {
        error = "icc: unsupported profile connection space";
        return nullptr;
    }
    prof->pcsLab = pcs == sig("Lab ");
    const std::size_t tags = readBe32(d + 128);
    if (tags > 1000 || 132 + tags * 12 > n) {
        error = "icc: invalid tag table";
        return nullptr;
    }
    auto find = [&](const char* name, std::size_t& off, std::size_t& len) {
        for (std::size_t i = 0; i < tags; ++i) {
            const std::uint8_t* t = d + 132 + 12 * i;
            if (readBe32(t) == sig(name)) {
                off = readBe32(t + 4);
                len = readBe32(t + 8);
                return r.ok(off, len);
            }
        }
        return false;
    };
    std::size_t off = 0, len = 0;
    if (find("desc", off, len))
        prof->description = readText(r, off, len);
    // matrix/TRC
    double cols[3][3];
    bool matrix = prof->model == ColorModel::Rgb;
    static const char* const kCol[3] = {"rXYZ", "gXYZ", "bXYZ"};
    static const char* const kTrc[3] = {"rTRC", "gTRC", "bTRC"};
    for (int i = 0; i < 3 && matrix; ++i)
        matrix = find(kCol[i], off, len) && readXyz(r, off, len, cols[i]) && find(kTrc[i], off, len) &&
                 parseCurve(r, off, len, prof->trc[static_cast<std::size_t>(i)], nullptr);
    if (matrix) {
        for (std::size_t row = 0; row < 3; ++row)
            for (std::size_t col = 0; col < 3; ++col)
                prof->toXyz[row][col] = cols[col][row];
        prof->shaper = true;
    }
    if (prof->model == ColorModel::Gray && find("kTRC", off, len) && parseCurve(r, off, len, prof->trc[0], nullptr))
        prof->shaper = true;
    if (find("A2B0", off, len)) {
        auto lut = std::make_shared<IccLut>();
        const std::uint32_t type = readBe32(d + off);
        const bool ok = (type == sig("mft1") || type == sig("mft2")) ? parseMft(r, off, len, *lut)
                        : type == sig("mAB ")                       ? parseMab(r, off, len, *lut)
                                                                     : false;
        if (ok && lut->inputs == prof->channels() && lut->outputs == 3)
            prof->a2b = std::move(lut);
    }
    if (!prof->shaper && !prof->a2b) {
        error = "icc: unsupported profile (no usable matrix/TRC or A2B0 transform)";
        return nullptr;
    }
    return prof;
}

int IccProfile::channels() const {
    switch (model) {
    case ColorModel::Gray: return 1;
    case ColorModel::Cmyk: return 4;
    default: return 3;
    }
}

void IccProfile::toPcs(const double* device, double xyz[3]) const {
    if (a2b) { // perceptual: the A2B0 table
        double out[3];
        a2b->eval(device, out);
        pcsToXyz(out, xyz);
        return;
    }
    if (model == ColorModel::Gray) {
        const double y = trc[0].eval(device[0]);
        for (int i = 0; i < 3; ++i)
            xyz[i] = kD50[i] * y;
        return;
    }
    const double lin[3] = {trc[0].eval(device[0]), trc[1].eval(device[1]), trc[2].eval(device[2])};
    apply3(toXyz, lin, xyz);
}

void IccProfile::pcsToXyz(const double* out, double xyz[3]) const {
    {
        if (pcsLab) {
            double L, a, b;
            if (a2b->encoding == IccLut::Encoding::Mft16) { // legacy 16-bit Lab: 0xFF00 = 100 / 127
                L = out[0] * 65535.0 / 65280.0 * 100.0;
                a = out[1] * 65535.0 / 256.0 - 128.0;
                b = out[2] * 65535.0 / 256.0 - 128.0;
            } else if (a2b->encoding == IccLut::Encoding::Mft8) {
                L = out[0] * 100.0;
                a = out[1] * 255.0 - 128.0;
                b = out[2] * 255.0 - 128.0;
            } else {
                L = out[0] * 100.0;
                a = out[1] * 255.0 - 128.0;
                b = out[2] * 255.0 - 128.0;
            }
            const double fy = (L + 16.0) / 116.0;
            xyz[0] = kD50[0] * finv(fy + a / 500.0);
            xyz[1] = kD50[1] * finv(fy);
            xyz[2] = kD50[2] * finv(fy - b / 200.0);
        } else {
            for (int i = 0; i < 3; ++i)
                xyz[i] = out[i] * 65535.0 / 32768.0;
        }
    }
}

// ---- built-in profiles ----
namespace {

void put32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t x) {
    v[at] = static_cast<std::uint8_t>(x >> 24);
    v[at + 1] = static_cast<std::uint8_t>(x >> 16);
    v[at + 2] = static_cast<std::uint8_t>(x >> 8);
    v[at + 3] = static_cast<std::uint8_t>(x);
}

std::uint32_t fixed(double v) { return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(v * 65536.0))); }

void append32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24));
    v.push_back(static_cast<std::uint8_t>(x >> 16));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x));
}

std::vector<std::uint8_t> mluc(const std::string& text) {
    std::vector<std::uint8_t> t;
    append32(t, sig("mluc"));
    append32(t, 0);
    append32(t, 1);  // records
    append32(t, 12); // record size
    t.push_back('e'), t.push_back('n'), t.push_back('U'), t.push_back('S');
    append32(t, static_cast<std::uint32_t>(text.size() * 2));
    append32(t, 28);
    for (char ch : text)
        t.push_back(0), t.push_back(static_cast<std::uint8_t>(ch)); // (ASCII names)
    return t;
}

std::vector<std::uint8_t> xyzTag(const double v[3]) {
    std::vector<std::uint8_t> t;
    append32(t, sig("XYZ "));
    append32(t, 0);
    for (int i = 0; i < 3; ++i)
        append32(t, fixed(v[i]));
    return t;
}

// Bradford adaptation from `white` (XYZ) to D50.
Mat3 bradford(const double white[3]) {
    const Mat3 m{{{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
    double ws[3], wd[3];
    apply3(m, white, ws);
    apply3(m, kD50, wd);
    Mat3 s{};
    for (std::size_t i = 0; i < 3; ++i)
        s[i][i] = wd[i] / ws[i];
    return multiply(inverse(m), multiply(s, m));
}

} // namespace

std::vector<std::uint8_t> makeMatrixProfile(const std::string& description, const double primaries[6], const double white[2],
                                            int function, const std::array<double, 7>& params) {
    // RGB -> XYZ for the white point, then adapted to D50 (Bradford), as the colorant tags want it
    const double W[3] = {white[0] / white[1], 1.0, (1.0 - white[0] - white[1]) / white[1]};
    Mat3 P{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double x = primaries[2 * c], y = primaries[2 * c + 1];
        P[0][c] = x / y;
        P[1][c] = 1.0;
        P[2][c] = (1.0 - x - y) / y;
    }
    double S[3];
    apply3(inverse(P), W, S);
    Mat3 M{};
    for (std::size_t r = 0; r < 3; ++r)
        for (std::size_t c = 0; c < 3; ++c)
            M[r][c] = P[r][c] * S[c];
    const Mat3 chad = bradford(W);
    const Mat3 D50M = multiply(chad, M);

    static constexpr int kParams[5] = {1, 3, 4, 5, 7};
    std::vector<std::uint8_t> para;
    append32(para, sig("para"));
    append32(para, 0);
    para.push_back(0), para.push_back(static_cast<std::uint8_t>(function)), para.push_back(0), para.push_back(0);
    for (int i = 0; i < kParams[function]; ++i)
        append32(para, fixed(params[static_cast<std::size_t>(i)]));
    std::vector<std::uint8_t> chadTag;
    append32(chadTag, sig("sf32"));
    append32(chadTag, 0);
    for (const auto& row : chad)
        for (double v : row)
            append32(chadTag, fixed(v));
    const double d50[3] = {kD50[0], kD50[1], kD50[2]};
    double cols[3][3];
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t r = 0; r < 3; ++r)
            cols[c][r] = D50M[r][c];
    struct Tag {
        const char* sig;
        std::vector<std::uint8_t> data;
        int shareWith = -1;
    };
    std::vector<Tag> tags = {{"desc", mluc(description)}, {"cprt", mluc("No copyright, use freely")},
                             {"wtpt", xyzTag(d50)},       {"rXYZ", xyzTag(cols[0])},
                             {"gXYZ", xyzTag(cols[1])},   {"bXYZ", xyzTag(cols[2])},
                             {"rTRC", para},              {"gTRC", {}, 6},
                             {"bTRC", {}, 6},             {"chad", chadTag}};
    std::vector<std::uint8_t> out(128 + 4 + 12 * tags.size(), 0);
    std::vector<std::uint32_t> offsets(tags.size()), sizes(tags.size());
    for (std::size_t i = 0; i < tags.size(); ++i) {
        if (tags[i].shareWith >= 0) {
            offsets[i] = offsets[static_cast<std::size_t>(tags[i].shareWith)];
            sizes[i] = sizes[static_cast<std::size_t>(tags[i].shareWith)];
            continue;
        }
        while (out.size() % 4)
            out.push_back(0);
        offsets[i] = static_cast<std::uint32_t>(out.size());
        sizes[i] = static_cast<std::uint32_t>(tags[i].data.size());
        out.insert(out.end(), tags[i].data.begin(), tags[i].data.end());
    }
    while (out.size() % 4)
        out.push_back(0);
    put32(out, 0, static_cast<std::uint32_t>(out.size()));
    put32(out, 8, 0x04300000);       // version 4.3
    put32(out, 12, sig("mntr"));
    put32(out, 16, sig("RGB "));
    put32(out, 20, sig("XYZ "));
    out[24] = 0x07, out[25] = 0xEA, out[27] = 1, out[29] = 1; // 2026-01-01
    put32(out, 36, sig("acsp"));
    put32(out, 68, fixed(kD50[0]));
    put32(out, 72, fixed(kD50[1]));
    put32(out, 76, fixed(kD50[2]));
    put32(out, 80, sig("lmb "));
    put32(out, 128, static_cast<std::uint32_t>(tags.size()));
    for (std::size_t i = 0; i < tags.size(); ++i) {
        put32(out, 132 + 12 * i, sig(tags[i].sig));
        put32(out, 136 + 12 * i, offsets[i]);
        put32(out, 140 + 12 * i, sizes[i]);
    }
    return out;
}

// ---- transforms ----
namespace {

bool sameShaper(const IccProfile& a, const IccProfile& b) {
    if (!a.shaper || !b.shaper || a.a2b || b.a2b || a.model != b.model)
        return false;
    const int n = a.model == ColorModel::Gray ? 1 : 3;
    for (std::size_t i = 0; i < 3 && a.model == ColorModel::Rgb; ++i)
        for (std::size_t j = 0; j < 3; ++j)
            if (std::abs(a.toXyz[i][j] - b.toXyz[i][j]) > 2e-3)
                return false;
    for (int c = 0; c < n; ++c)
        for (int s = 0; s <= 32; ++s) {
            const double x = s / 32.0;
            if (std::abs(a.trc[static_cast<std::size_t>(c)].eval(x) - b.trc[static_cast<std::size_t>(c)].eval(x)) > 2e-3)
                return false;
        }
    return true;
}

// The curve's inverse, indexed by sqrt(linear value): fine near black, where gamma curves
// are steepest (a linear index would be several levels coarse there).
std::vector<std::uint8_t> inverseCurve(const IccCurve& c, std::size_t entries) {
    std::vector<std::uint8_t> out(entries);
    for (std::size_t i = 0; i < entries; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(entries - 1);
        const double y = t * t;
        double lo = 0.0, hi = 1.0;
        for (int k = 0; k < 40; ++k) {
            const double mid = 0.5 * (lo + hi);
            (c.eval(mid) < y ? lo : hi) = mid;
        }
        out[i] = static_cast<std::uint8_t>(std::lround(std::clamp(0.5 * (lo + hi), 0.0, 1.0) * 255.0));
    }
    return out;
}

constexpr std::size_t kOutEntries = 16384;

} // namespace

std::shared_ptr<const ColorTransform> ColorTransform::create(const ColorProfile& srcProfile, const ColorProfile& dstProfile) {
    const ColorProfile src = srcProfile.isNull() ? ColorProfile::srgb() : srcProfile;
    const ColorProfile dst = dstProfile.isNull() ? ColorProfile::srgb() : dstProfile;
    const IccProfile* s = IccProfile::of(src);
    const IccProfile* d = IccProfile::of(dst);
    if (!s || !d || !d->canBeOutput() || (s->model != ColorModel::Rgb && s->model != ColorModel::Gray))
        return nullptr;
    if (src.isEquivalent(dst))
        return nullptr;
    auto t = std::make_shared<ColorTransform>();
    const Mat3 fromXyz = inverse(d->toXyz);
    for (std::size_t c = 0; c < 3; ++c)
        t->out_[c] = inverseCurve(d->trc[c], kOutEntries);
    if (s->shaper && !s->a2b) { // matrix/TRC (or gray) to matrix/TRC: per channel tables and one matrix
        t->matrix_ = true;
        Mat3 m{};
        if (s->model == ColorModel::Gray) {
            double rgb[3];
            apply3(fromXyz, kD50, rgb); // gray -> the destination's white
            for (std::size_t i = 0; i < 3; ++i)
                m[i][0] = rgb[i];
        } else {
            m = multiply(fromXyz, s->toXyz);
        }
        for (std::size_t c = 0; c < 3; ++c)
            for (std::size_t i = 0; i < 256; ++i)
                t->lin_[c][i] = static_cast<float>(s->trc[s->model == ColorModel::Gray ? 0 : c].eval(static_cast<double>(i) / 255.0));
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t j = 0; j < 3; ++j)
                t->m_[i][j] = static_cast<float>(m[i][j]);
        return t;
    }
    if (s->a2b && s->a2b->inputs == 3) { // through the profile's own CLUT
        const IccLut& lut = *s->a2b;
        t->lutProfile_ = IccProfile::shared(src); // (keeps the tables alive)
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < 256; ++i) {
                const double v = static_cast<double>(i) / 255.0;
                t->aTab_[c][i] = lut.aCurves.empty() ? v : lut.aCurves[c].eval(v);
            }
            auto tab = [](const std::vector<IccCurve>& curves, std::size_t c2, std::vector<double>& out) {
                if (curves.empty())
                    return;
                out.resize(4097);
                for (std::size_t i = 0; i <= 4096; ++i)
                    out[i] = curves[c2].eval(static_cast<double>(i) / 4096.0);
            };
            tab(lut.mCurves, c, t->mTab_[c]);
            tab(lut.bCurves, c, t->bTab_[c]);
        }
        for (std::size_t i = 0; i < 3; ++i)
            for (std::size_t j = 0; j < 3; ++j)
                t->fromXyz_[i][j] = fromXyz[i][j];
        return t;
    }
    // anything else: sample the whole chain into a grid
    t->grid_.resize(static_cast<std::size_t>(kGrid * kGrid * kGrid * 3));
    std::size_t at = 0;
    for (int r = 0; r < kGrid; ++r)
        for (int g = 0; g < kGrid; ++g)
            for (int b = 0; b < kGrid; ++b) {
                const double dev[3] = {r / (kGrid - 1.0), g / (kGrid - 1.0), b / (kGrid - 1.0)};
                double xyz[3], lin[3];
                s->toPcs(dev, xyz);
                apply3(fromXyz, xyz, lin);
                for (std::size_t c = 0; c < 3; ++c) // linear: the output curve comes after the interpolation
                    t->grid_[at++] = static_cast<float>(std::clamp(lin[c], 0.0, 1.0));
            }
    return t;
}

void ColorTransform::mapRgb(int r, int g, int b, std::uint8_t out[3]) const {
    if (matrix_) {
        const float lr = lin_[0][static_cast<std::size_t>(r)], lg = lin_[1][static_cast<std::size_t>(g)],
                    lb = lin_[2][static_cast<std::size_t>(b)];
        for (std::size_t c = 0; c < 3; ++c) {
            const float v = std::clamp(m_[c][0] * lr + m_[c][1] * lg + m_[c][2] * lb, 0.0f, 1.0f);
            out[c] = out_[c][static_cast<std::size_t>(std::sqrt(v) * static_cast<float>(kOutEntries - 1) + 0.5f)];
        }
        return;
    }
    if (lutProfile_) {
        const IccLut& lut = *lutProfile_->a2b;
        const double a[3] = {aTab_[0][static_cast<std::size_t>(r)], aTab_[1][static_cast<std::size_t>(g)], aTab_[2][static_cast<std::size_t>(b)]};
        double c[8];
        lut.clutStage(a, c);
        auto tab = [](const std::vector<double>& t, double x) {
            if (t.empty())
                return x;
            const double pos = std::clamp(x, 0.0, 1.0) * 4096.0;
            const auto i = std::min(static_cast<std::size_t>(pos), std::size_t{4095});
            return t[i] + (t[i + 1] - t[i]) * (pos - static_cast<double>(i));
        };
        for (std::size_t k = 0; k < 3; ++k)
            c[k] = tab(mTab_[k], c[k]);
        lut.matrixStage(c);
        for (std::size_t k = 0; k < 3; ++k)
            c[k] = tab(bTab_[k], c[k]);
        double xyz[3];
        lutProfile_->pcsToXyz(c, xyz);
        for (std::size_t k = 0; k < 3; ++k) {
            const double v = std::clamp(fromXyz_[k][0] * xyz[0] + fromXyz_[k][1] * xyz[1] + fromXyz_[k][2] * xyz[2], 0.0, 1.0);
            out[k] = out_[k][static_cast<std::size_t>(std::sqrt(v) * static_cast<double>(kOutEntries - 1) + 0.5)];
        }
        return;
    }
    // trilinear interpolation in the grid
    const float fr = static_cast<float>(r) * (kGrid - 1) / 255.0f, fg = static_cast<float>(g) * (kGrid - 1) / 255.0f,
                fb = static_cast<float>(b) * (kGrid - 1) / 255.0f;
    const int r0 = std::min(static_cast<int>(fr), kGrid - 2), g0 = std::min(static_cast<int>(fg), kGrid - 2),
              b0 = std::min(static_cast<int>(fb), kGrid - 2);
    const float dr = fr - static_cast<float>(r0), dg = fg - static_cast<float>(g0), db = fb - static_cast<float>(b0);
    auto at = [&](int i, int j, int k) { return &grid_[static_cast<std::size_t>(((i * kGrid + j) * kGrid + k) * 3)]; };
    for (int c = 0; c < 3; ++c) {
        const float c00 = at(r0, g0, b0)[c] * (1 - db) + at(r0, g0, b0 + 1)[c] * db;
        const float c01 = at(r0, g0 + 1, b0)[c] * (1 - db) + at(r0, g0 + 1, b0 + 1)[c] * db;
        const float c10 = at(r0 + 1, g0, b0)[c] * (1 - db) + at(r0 + 1, g0, b0 + 1)[c] * db;
        const float c11 = at(r0 + 1, g0 + 1, b0)[c] * (1 - db) + at(r0 + 1, g0 + 1, b0 + 1)[c] * db;
        const float v = std::clamp((c00 * (1 - dg) + c01 * dg) * (1 - dr) + (c10 * (1 - dg) + c11 * dg) * dr, 0.0f, 1.0f);
        out[c] = out_[static_cast<std::size_t>(c)][static_cast<std::size_t>(std::sqrt(v) * static_cast<float>(kOutEntries - 1) + 0.5f)];
    }
}

void ColorTransform::applyRow(std::uint8_t* p, int count) const {
    for (int x = 0; x < count; ++x, p += 4) {
        const int a = p[3];
        if (a == 0)
            continue;
        std::uint8_t rgb[3];
        if (a == 255) {
            mapRgb(p[2], p[1], p[0], rgb);
            p[0] = rgb[2], p[1] = rgb[1], p[2] = rgb[0];
            continue;
        }
        auto un = [a](int v) { return std::min(255, (v * 255 + a / 2) / a); };
        mapRgb(un(p[2]), un(p[1]), un(p[0]), rgb);
        auto pre = [a](int v) { return static_cast<std::uint8_t>((v * a + 127) / 255); };
        p[0] = pre(rgb[2]), p[1] = pre(rgb[1]), p[2] = pre(rgb[0]);
    }
}

void ColorTransform::apply(Image& image) const {
    for (int y = 0; y < image.height(); ++y)
        applyRow(image.scanLine(y), image.width());
}

void ColorTransform::apply(const Image& src, Image& dst) const {
    dst = src;
    apply(dst);
}

} // namespace detail

// ---- ColorProfile ----
ColorProfile ColorProfile::fromIcc(const void* data, std::size_t size, std::string* error) {
    std::string err;
    auto p = detail::IccProfile::parse(static_cast<const std::uint8_t*>(data), size, err);
    if (!p && error)
        *error = err;
    return p ? ColorProfile(std::move(p)) : ColorProfile();
}

ColorProfile ColorProfile::fromIcc(const std::vector<std::uint8_t>& data, std::string* error) {
    return fromIcc(data.data(), data.size(), error);
}

ColorProfile ColorProfile::load(const std::string& path, std::string* error) {
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!detail::readFile(path, bytes, err)) {
        if (error)
            *error = err;
        return {};
    }
    return fromIcc(bytes, error);
}

namespace {

ColorProfile makeBuiltin(const char* name, const double primaries[6], const double white[2], int function,
                         std::array<double, 7> params) {
    std::string err;
    return ColorProfile::fromIcc(detail::makeMatrixProfile(name, primaries, white, function, params), &err);
}

constexpr double kD65[2] = {0.3127, 0.3290};
constexpr std::array<double, 7> kSrgbCurve = {2.4, 1.0 / 1.055, 0.055 / 1.055, 1.0 / 12.92, 0.04045, 0, 0};

} // namespace

ColorProfile ColorProfile::srgb() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.64, 0.33, 0.30, 0.60, 0.15, 0.06};
        return makeBuiltin("sRGB", prim, kD65, 3, kSrgbCurve);
    }();
    return p;
}

ColorProfile ColorProfile::displayP3() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.680, 0.320, 0.265, 0.690, 0.150, 0.060};
        return makeBuiltin("Display P3", prim, kD65, 3, kSrgbCurve);
    }();
    return p;
}

ColorProfile ColorProfile::adobeRgb() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.64, 0.33, 0.21, 0.71, 0.15, 0.06};
        return makeBuiltin("Adobe RGB (1998) compatible", prim, kD65, 0, {563.0 / 256.0, 0, 0, 0, 0, 0, 0});
    }();
    return p;
}

ColorProfile ColorProfile::proPhotoRgb() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.7347, 0.2653, 0.1596, 0.8404, 0.0366, 0.0001};
        const double d50[2] = {0.3457, 0.3585};
        return makeBuiltin("ProPhoto RGB", prim, d50, 3, {1.8, 1.0, 0.0, 1.0 / 16.0, 1.0 / 32.0, 0, 0});
    }();
    return p;
}

ColorProfile ColorProfile::rec2020() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.708, 0.292, 0.170, 0.797, 0.131, 0.046};
        return makeBuiltin("Rec. 2020", prim, kD65, 3, {1.0 / 0.45, 1.0 / 1.099, 0.099 / 1.099, 1.0 / 4.5, 0.081, 0, 0});
    }();
    return p;
}

ColorProfile ColorProfile::linearSrgb() {
    static const ColorProfile p = [] {
        const double prim[6] = {0.64, 0.33, 0.30, 0.60, 0.15, 0.06};
        return makeBuiltin("Linear sRGB", prim, kD65, 0, {1.0, 0, 0, 0, 0, 0, 0});
    }();
    return p;
}

ColorProfile ColorProfile::builtin(const std::string& name) {
    std::string n;
    for (char c : name)
        if (c != ' ' && c != '.' && c != '-' && c != '_')
            n += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (n == "srgb")
        return srgb();
    if (n == "displayp3" || n == "p3")
        return displayP3();
    if (n == "adobergb" || n == "adobergb1998")
        return adobeRgb();
    if (n == "prophotorgb" || n == "prophoto" || n == "rommrgb")
        return proPhotoRgb();
    if (n == "rec2020" || n == "bt2020")
        return rec2020();
    if (n == "linearsrgb")
        return linearSrgb();
    return {};
}

std::string ColorProfile::description() const { return d_ ? d_->description : std::string(); }
ColorModel ColorProfile::colorModel() const { return d_ ? d_->model : ColorModel::Unknown; }
bool ColorProfile::canBeOutput() const { return d_ && d_->canBeOutput(); }

const std::vector<std::uint8_t>& ColorProfile::iccData() const {
    static const std::vector<std::uint8_t> none;
    return d_ ? d_->data : none;
}

bool ColorProfile::isEquivalent(const ColorProfile& other) const {
    const ColorProfile a = isNull() ? srgb() : *this;
    const ColorProfile b = other.isNull() ? srgb() : other;
    if (a.d_ == b.d_ || a.d_->data == b.d_->data)
        return true;
    return detail::sameShaper(*a.d_, *b.d_);
}

bool operator==(const ColorProfile& a, const ColorProfile& b) {
    if (a.d_ == b.d_)
        return true;
    return a.d_ && b.d_ && a.d_->data == b.d_->data;
}

} // namespace lmb
