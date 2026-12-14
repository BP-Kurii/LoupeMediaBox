// A TrueType/OpenType reader: cmap, glyf outlines, CFF Type 2 charstrings, metrics, and
// kerning from GPOS or kern.

#include "font/truetype.h"

#include "c_numbers.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace lmb::detail::font {

namespace {

// Bounds-checked big-endian reads: out of range reads give 0.
struct Span {
    const std::uint8_t* p = nullptr;
    std::size_t n = 0;

    bool empty() const { return n == 0; }
    std::uint8_t u8(std::size_t at) const { return at < n ? p[at] : 0; }
    std::uint16_t u16(std::size_t at) const { return at + 2 <= n ? static_cast<std::uint16_t>(p[at] << 8 | p[at + 1]) : 0; }
    std::int16_t i16(std::size_t at) const { return static_cast<std::int16_t>(u16(at)); }
    std::uint32_t u32(std::size_t at) const {
        return at + 4 <= n ? (std::uint32_t{p[at]} << 24 | std::uint32_t{p[at + 1]} << 16 | std::uint32_t{p[at + 2]} << 8 | p[at + 3]) : 0;
    }
    Span sub(std::size_t at, std::size_t len) const {
        if (at > n)
            return {};
        return {p + at, std::min(len, n - at)};
    }
    Span from(std::size_t at) const { return sub(at, n); }
};

constexpr std::uint32_t tag(const char t[5]) {
    return std::uint32_t(std::uint8_t(t[0])) << 24 | std::uint32_t(std::uint8_t(t[1])) << 16 | std::uint32_t(std::uint8_t(t[2])) << 8 |
           std::uint8_t(t[3]);
}

// Offset of the face's table directory, or SIZE_MAX.
std::size_t faceOffset(Span file, int faceIndex) {
    const std::uint32_t v = file.u32(0);
    if (v == tag("ttcf")) {
        const std::uint32_t count = file.u32(8);
        if (faceIndex < 0 || static_cast<std::uint32_t>(faceIndex) >= count)
            return SIZE_MAX;
        return file.u32(12 + 4 * static_cast<std::size_t>(faceIndex));
    }
    if (faceIndex != 0)
        return SIZE_MAX;
    if (v == 0x00010000u || v == tag("true") || v == tag("OTTO"))
        return 0;
    return SIZE_MAX;
}

Span findTable(Span file, std::size_t dir, std::uint32_t t) {
    const std::size_t count = file.u16(dir + 4);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t r = dir + 12 + 16 * i;
        if (file.u32(r) == t)
            return file.sub(file.u32(r + 8), file.u32(r + 12));
    }
    return {};
}

void appendUtf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string nameString(Span name, int id) {
    const std::size_t count = name.u16(2), strings = name.u16(4);
    std::string best;
    int bestScore = -1;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t r = 6 + 12 * i;
        const int platform = name.u16(r), encoding = name.u16(r + 2), language = name.u16(r + 4), nid = name.u16(r + 6);
        if (nid != id)
            continue;
        const Span s = name.sub(strings + name.u16(r + 10), name.u16(r + 8));
        int score = -1;
        if (platform == 3 && (encoding == 1 || encoding == 10)) score = language == 0x409 ? 3 : 2;
        else if (platform == 0) score = 2;
        else if (platform == 1 && encoding == 0) score = 1;
        if (score <= bestScore)
            continue;
        std::string out;
        if (platform == 1) {
            for (std::size_t k = 0; k < s.n; ++k)
                appendUtf8(out, s.p[k]); // Mac Roman: ASCII part is right, the rest is close enough for names
        } else {
            for (std::size_t k = 0; k + 1 < s.n; k += 2) {
                char32_t c = s.u16(k);
                if (c >= 0xD800 && c < 0xDC00 && k + 3 < s.n) {
                    const char32_t lo = s.u16(k + 2);
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    k += 2;
                }
                appendUtf8(out, c);
            }
        }
        best = std::move(out);
        bestScore = score;
    }
    return best;
}

// ---- CFF -------------------------------------------------------------------

struct Index {
    Span data;          // the object data
    std::vector<std::uint32_t> offsets; // count + 1, relative to data
    std::size_t end = 0; // byte after the INDEX in its parent

    std::size_t count() const { return offsets.empty() ? 0 : offsets.size() - 1; }
    Span item(std::size_t i) const {
        if (i + 1 >= offsets.size() || offsets[i + 1] < offsets[i])
            return {};
        return data.sub(offsets[i], offsets[i + 1] - offsets[i]);
    }
};

Index readIndex(Span s, std::size_t at) {
    Index idx;
    const std::size_t count = s.u16(at);
    if (count == 0) {
        idx.end = at + 2;
        return idx;
    }
    const int offSize = s.u8(at + 2);
    if (offSize < 1 || offSize > 4 || count > 65535) {
        idx.end = s.n;
        return idx;
    }
    const std::size_t offStart = at + 3;
    auto off = [&](std::size_t i) {
        std::uint32_t v = 0;
        for (int k = 0; k < offSize; ++k)
            v = v << 8 | s.u8(offStart + i * static_cast<std::size_t>(offSize) + static_cast<std::size_t>(k));
        return v;
    };
    const std::size_t dataStart = offStart + (count + 1) * static_cast<std::size_t>(offSize) - 1; // offsets are 1-based
    idx.offsets.resize(count + 1);
    for (std::size_t i = 0; i <= count; ++i)
        idx.offsets[i] = off(i);
    idx.data = s.from(dataStart);
    idx.end = dataStart + idx.offsets[count];
    return idx;
}

// A DICT as operator -> operands
struct Dict {
    std::vector<std::pair<int, std::vector<double>>> entries;
    const std::vector<double>* get(int op) const {
        for (const auto& [o, v] : entries)
            if (o == op)
                return &v;
        return nullptr;
    }
    double number(int op, double def) const {
        const auto* v = get(op);
        return v && !v->empty() ? v->front() : def;
    }
};

Dict readDict(Span s) {
    Dict d;
    std::vector<double> ops;
    std::size_t i = 0;
    while (i < s.n) {
        const int b = s.p[i];
        if (b <= 21) {
            int op = b;
            ++i;
            if (b == 12)
                op = 1200 + s.u8(i++);
            d.entries.emplace_back(op, std::move(ops));
            ops.clear();
        } else if (b == 28) {
            ops.push_back(s.i16(i + 1));
            i += 3;
        } else if (b == 29) {
            ops.push_back(static_cast<std::int32_t>(s.u32(i + 1)));
            i += 5;
        } else if (b == 30) { // real number, nibbles
            std::string txt;
            ++i;
            bool done = false;
            while (i < s.n && !done) {
                const int byte = s.p[i++];
                for (int nib : {byte >> 4, byte & 15}) {
                    if (nib <= 9) txt += static_cast<char>('0' + nib);
                    else if (nib == 0xa) txt += '.';
                    else if (nib == 0xb) txt += 'E';
                    else if (nib == 0xc) txt += "E-";
                    else if (nib == 0xe) txt += '-';
                    else if (nib == 0xf) { done = true; break; }
                }
            }
            double real = 0.0; // (whatever this process's locale is)
            detail::parseNumber(txt, real);
            ops.push_back(real);
        } else if (b >= 32 && b <= 246) {
            ops.push_back(b - 139);
            ++i;
        } else if (b >= 247 && b <= 250) {
            ops.push_back((b - 247) * 256 + s.u8(i + 1) + 108);
            i += 2;
        } else if (b >= 251 && b <= 254) {
            ops.push_back(-(b - 251) * 256 - s.u8(i + 1) - 108);
            i += 2;
        } else {
            ++i; // reserved
        }
        if (ops.size() > 48)
            ops.clear();
    }
    return d;
}

int subrBias(std::size_t count) { return count < 1240 ? 107 : count < 33900 ? 1131 : 32768; }

struct Cff {
    Index charStrings, globalSubrs;
    std::vector<Index> localSubrs; // one per font dict (one for non-CID fonts)
    Span fdSelect;
    std::size_t numGlyphs = 0;
    bool cid = false;

    int fdFor(int glyph) const {
        if (!cid || fdSelect.empty())
            return 0;
        const int format = fdSelect.u8(0);
        if (format == 0)
            return fdSelect.u8(1 + static_cast<std::size_t>(glyph));
        if (format == 3) {
            const std::size_t ranges = fdSelect.u16(1);
            for (std::size_t r = 0; r < ranges; ++r) {
                const std::size_t at = 3 + 3 * r;
                const int first = fdSelect.u16(at), next = fdSelect.u16(at + 3);
                if (glyph >= first && glyph < next)
                    return fdSelect.u8(at + 2);
            }
        }
        return 0;
    }
};

bool parseCff(Span cff, Cff& out) {
    const std::size_t hdr = cff.u8(2);
    const Index names = readIndex(cff, hdr);
    const Index tops = readIndex(cff, names.end);
    const Index strings = readIndex(cff, tops.end);
    out.globalSubrs = readIndex(cff, strings.end);
    if (tops.count() < 1)
        return false;
    const Dict top = readDict(tops.item(0));
    if (top.number(1206, 2) != 2)
        return false; // only Type 2 charstrings
    const auto* cs = top.get(17);
    if (!cs || cs->empty())
        return false;
    out.charStrings = readIndex(cff, static_cast<std::size_t>(cs->front()));
    out.numGlyphs = out.charStrings.count();
    auto privateSubrs = [&](const Dict& fd) {
        const auto* priv = fd.get(18);
        if (!priv || priv->size() < 2)
            return Index{};
        const auto size = static_cast<std::size_t>((*priv)[0]), offset = static_cast<std::size_t>((*priv)[1]);
        const Dict pd = readDict(cff.sub(offset, size));
        const double subrs = pd.number(19, 0);
        return subrs > 0 ? readIndex(cff, offset + static_cast<std::size_t>(subrs)) : Index{};
    };
    if (const auto* fdArray = top.get(1236); fdArray && !fdArray->empty()) {
        out.cid = true;
        const Index fds = readIndex(cff, static_cast<std::size_t>(fdArray->front()));
        for (std::size_t i = 0; i < fds.count(); ++i)
            out.localSubrs.push_back(privateSubrs(readDict(fds.item(i))));
        if (const auto* sel = top.get(1237); sel && !sel->empty())
            out.fdSelect = cff.from(static_cast<std::size_t>(sel->front()));
    } else {
        out.localSubrs.push_back(privateSubrs(top));
    }
    return true;
}

// Type 2 charstring interpreter (outlines only; hints are skipped).
class CharString {
public:
    CharString(const Cff& cff, int fd, VectorPath& path) : cff_(cff), path_(path) {
        if (fd >= 0 && static_cast<std::size_t>(fd) < cff.localSubrs.size())
            local_ = &cff.localSubrs[static_cast<std::size_t>(fd)];
    }
    void run(Span code) {
        exec(code, 0);
        if (open_)
            path_.close();
    }

private:
    void move(double dx, double dy) {
        if (open_)
            path_.close();
        x_ += dx;
        y_ += dy;
        path_.moveTo(x_, y_);
        open_ = true;
    }
    void line(double dx, double dy) {
        x_ += dx;
        y_ += dy;
        path_.lineTo(x_, y_);
    }
    void curve(double dx1, double dy1, double dx2, double dy2, double dx3, double dy3) {
        const double x1 = x_ + dx1, y1 = y_ + dy1, x2 = x1 + dx2, y2 = y1 + dy2;
        x_ = x2 + dx3;
        y_ = y2 + dy3;
        path_.cubicTo(x1, y1, x2, y2, x_, y_);
    }
    // the first stack-clearing operator may carry the advance width as an extra argument
    void width(bool odd) {
        if (!haveWidth_ && odd && !stack_.empty())
            stack_.erase(stack_.begin());
        haveWidth_ = true;
    }
    void stems() {
        width(stack_.size() % 2 == 1);
        stemCount_ += static_cast<int>(stack_.size() / 2);
        stack_.clear();
    }

    bool exec(Span code, int depth) {
        if (depth > 10)
            return false;
        std::size_t i = 0;
        while (i < code.n) {
            if (++ops_ > 200000)
                return false; // budget against hostile fonts
            const int b = code.p[i++];
            if (b >= 32 || b == 28) {
                double v;
                if (b == 28) { v = code.i16(i); i += 2; }
                else if (b <= 246) v = b - 139;
                else if (b <= 250) { v = (b - 247) * 256 + code.u8(i) + 108; ++i; }
                else if (b <= 254) { v = -(b - 251) * 256 - code.u8(i) - 108; ++i; }
                else { v = static_cast<std::int32_t>(code.u32(i)) / 65536.0; i += 4; }
                if (stack_.size() < 48)
                    stack_.push_back(v);
                continue;
            }
            auto& s = stack_;
            switch (b) {
            case 1: case 3: case 18: case 23: stems(); break;
            case 19: case 20: // hintmask, cntrmask: implicit vstems first
                stems();
                i += static_cast<std::size_t>((stemCount_ + 7) / 8);
                break;
            case 21: width(s.size() > 2); if (s.size() >= 2) move(s[s.size() - 2], s[s.size() - 1]); s.clear(); break;
            case 22: width(s.size() > 1); if (!s.empty()) move(s.back(), 0); s.clear(); break;
            case 4: width(s.size() > 1); if (!s.empty()) move(0, s.back()); s.clear(); break;
            case 5:
                for (std::size_t k = 0; k + 1 < s.size(); k += 2)
                    line(s[k], s[k + 1]);
                s.clear();
                break;
            case 6: case 7: { // hlineto / vlineto, alternating
                bool horizontal = b == 6;
                for (double v : s) {
                    if (horizontal) line(v, 0);
                    else line(0, v);
                    horizontal = !horizontal;
                }
                s.clear();
                break;
            }
            case 8:
                for (std::size_t k = 0; k + 5 < s.size(); k += 6)
                    curve(s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
                s.clear();
                break;
            case 24: { // rcurveline
                std::size_t k = 0;
                for (; k + 7 < s.size(); k += 6)
                    curve(s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
                if (k + 1 < s.size())
                    line(s[k], s[k + 1]);
                s.clear();
                break;
            }
            case 25: { // rlinecurve
                std::size_t k = 0;
                for (; k + 7 < s.size(); k += 2)
                    line(s[k], s[k + 1]);
                if (k + 5 < s.size())
                    curve(s[k], s[k + 1], s[k + 2], s[k + 3], s[k + 4], s[k + 5]);
                s.clear();
                break;
            }
            case 26: { // vvcurveto
                std::size_t k = 0;
                double dx1 = 0;
                if (s.size() % 4 == 1)
                    dx1 = s[k++];
                for (; k + 3 < s.size(); k += 4) {
                    curve(dx1, s[k], s[k + 1], s[k + 2], 0, s[k + 3]);
                    dx1 = 0;
                }
                s.clear();
                break;
            }
            case 27: { // hhcurveto
                std::size_t k = 0;
                double dy1 = 0;
                if (s.size() % 4 == 1)
                    dy1 = s[k++];
                for (; k + 3 < s.size(); k += 4) {
                    curve(s[k], dy1, s[k + 1], s[k + 2], s[k + 3], 0);
                    dy1 = 0;
                }
                s.clear();
                break;
            }
            case 30: case 31: { // vhcurveto / hvcurveto, alternating start direction
                bool horizontal = b == 31;
                std::size_t k = 0;
                while (k + 3 < s.size()) {
                    const bool last = s.size() - k == 5; // the final curve may take one extra argument
                    const double extra = last ? s[k + 4] : 0;
                    if (horizontal)
                        curve(s[k], 0, s[k + 1], s[k + 2], extra, s[k + 3]);
                    else
                        curve(0, s[k], s[k + 1], s[k + 2], s[k + 3], extra);
                    k += last ? 5 : 4;
                    horizontal = !horizontal;
                }
                s.clear();
                break;
            }
            case 10: case 29: { // callsubr, callgsubr
                if (s.empty())
                    return false;
                const Index* subrs = b == 10 ? local_ : &cff_.globalSubrs;
                if (!subrs)
                    return false;
                const long n = static_cast<long>(s.back()) + subrBias(subrs->count());
                s.pop_back();
                if (n < 0 || static_cast<std::size_t>(n) >= subrs->count())
                    return false;
                if (!exec(subrs->item(static_cast<std::size_t>(n)), depth + 1))
                    return false;
                if (ended_)
                    return true;
                break;
            }
            case 11: return true; // return
            case 14: // endchar
                width(s.size() == 1 || s.size() == 5);
                ended_ = true;
                return true;
            case 12: { // escape: flex operators
                const int op = code.u8(i++);
                if (op == 35 && s.size() >= 12) { // flex
                    curve(s[0], s[1], s[2], s[3], s[4], s[5]);
                    curve(s[6], s[7], s[8], s[9], s[10], s[11]);
                } else if (op == 34 && s.size() >= 7) { // hflex: dx1 dx2 dy2 dx3 dx4 dx5 dx6
                    curve(s[0], 0, s[1], s[2], s[3], 0);
                    curve(s[4], 0, s[5], -s[2], s[6], 0);
                } else if (op == 36 && s.size() >= 9) { // hflex1
                    const double y0 = y_;
                    curve(s[0], s[1], s[2], s[3], s[4], 0);
                    curve(s[5], 0, s[6], s[7], s[8], y0 - (y_ + s[7]));
                } else if (op == 37 && s.size() >= 11) { // flex1
                    const double x0 = x_, y0 = y_;
                    double dx = 0, dy = 0;
                    for (int k = 0; k < 10; k += 2) {
                        dx += s[static_cast<std::size_t>(k)];
                        dy += s[static_cast<std::size_t>(k + 1)];
                    }
                    curve(s[0], s[1], s[2], s[3], s[4], s[5]);
                    const double d6x = s[6], d6y = s[7], d7x = s[8], d7y = s[9];
                    if (std::abs(dx) > std::abs(dy))
                        curve(d6x, d6y, d7x, d7y, s[10], y0 - (y_ + d6y + d7y));
                    else
                        curve(d6x, d6y, d7x, d7y, x0 - (x_ + d6x + d7x), s[10]);
                }
                s.clear();
                break;
            }
            default:
                s.clear(); // unknown/obsolete operators
                break;
            }
        }
        return true;
    }

    const Cff& cff_;
    const Index* local_ = nullptr;
    VectorPath& path_;
    std::vector<double> stack_;
    double x_ = 0, y_ = 0;
    bool open_ = false, haveWidth_ = false, ended_ = false;
    int stemCount_ = 0;
    long ops_ = 0;
};

} // namespace

// ---- font ----------------------------------------------------------------------

struct Font::Impl {
    std::vector<std::uint8_t> data;
    Span head, hhea, hmtx, maxp, loca, glyf, kern, gpos;
    Span cmapSub;
    int cmapFormat = 0;
    int numGlyphs = 0, numHMetrics = 0, locFormat = 0;
    bool isCff = false;
    Cff cff;
    std::vector<std::size_t> kernLookups; // GPOS lookup offsets (into gpos) of 'kern' features
    mutable std::mutex kernMutex;
    mutable std::unordered_map<std::uint32_t, int> kernCache;

    int glyphFor(char32_t c) const {
        const Span s = cmapSub;
        if (cmapFormat == 4) {
            if (c > 0xFFFF)
                return 0;
            const std::size_t segX2 = s.u16(6);
            std::size_t lo = 0, hi = segX2 / 2;
            while (lo < hi) { // first segment whose endCode >= c
                const std::size_t mid = (lo + hi) / 2;
                if (s.u16(14 + 2 * mid) < c) lo = mid + 1;
                else hi = mid;
            }
            if (lo >= segX2 / 2)
                return 0;
            const std::size_t startPos = 16 + segX2 + 2 * lo, deltaPos = 16 + 2 * segX2 + 2 * lo, rangePos = 16 + 3 * segX2 + 2 * lo;
            const std::uint16_t start = s.u16(startPos);
            if (c < start)
                return 0;
            const std::uint16_t delta = s.u16(deltaPos), range = s.u16(rangePos);
            if (range == 0)
                return (static_cast<int>(c) + delta) & 0xFFFF;
            const std::uint16_t g = s.u16(rangePos + range + 2 * (c - start));
            return g ? (g + delta) & 0xFFFF : 0;
        }
        if (cmapFormat == 12) {
            const std::size_t groups = s.u32(12);
            std::size_t lo = 0, hi = groups;
            while (lo < hi) {
                const std::size_t mid = (lo + hi) / 2;
                const std::size_t at = 16 + 12 * mid;
                if (s.u32(at + 4) < c) lo = mid + 1;
                else if (s.u32(at) > c) hi = mid;
                else return static_cast<int>(s.u32(at + 8) + (c - s.u32(at)));
            }
        }
        return 0;
    }

    Span glyphData(int g) const {
        if (g < 0 || g >= numGlyphs)
            return {};
        std::size_t a, b;
        if (locFormat == 0) {
            a = std::size_t{loca.u16(2 * static_cast<std::size_t>(g))} * 2;
            b = std::size_t{loca.u16(2 * static_cast<std::size_t>(g) + 2)} * 2;
        } else {
            a = loca.u32(4 * static_cast<std::size_t>(g));
            b = loca.u32(4 * static_cast<std::size_t>(g) + 4);
        }
        return b > a ? glyf.sub(a, b - a) : Span{};
    }

    void glyfOutline(int g, VectorPath& out, int depth) const {
        if (depth > 8)
            return;
        const Span d = glyphData(g);
        if (d.n < 10)
            return;
        const int contours = d.i16(0);
        if (contours >= 0) {
            std::vector<int> ends(static_cast<std::size_t>(contours));
            for (int k = 0; k < contours; ++k)
                ends[static_cast<std::size_t>(k)] = d.u16(10 + 2 * static_cast<std::size_t>(k));
            const std::size_t points = contours ? static_cast<std::size_t>(ends.back()) + 1 : 0;
            if (points > 65536)
                return;
            std::size_t pos = 10 + 2 * static_cast<std::size_t>(contours);
            pos += 2u + std::size_t{d.u16(pos)}; // instructions
            std::vector<std::uint8_t> flags(points);
            for (std::size_t k = 0; k < points && pos < d.n;) {
                const std::uint8_t f = d.u8(pos++);
                flags[k++] = f;
                if (f & 8) {
                    int repeat = d.u8(pos++);
                    while (repeat-- > 0 && k < points)
                        flags[k++] = f;
                }
            }
            std::vector<PointF> pts(points);
            int v = 0;
            for (std::size_t k = 0; k < points; ++k) { // x
                const std::uint8_t f = flags[k];
                if (f & 2) { v += (f & 16) ? d.u8(pos) : -d.u8(pos); pos += 1; }
                else if (!(f & 16)) { v += d.i16(pos); pos += 2; }
                pts[k].x = v;
            }
            v = 0;
            for (std::size_t k = 0; k < points; ++k) { // y
                const std::uint8_t f = flags[k];
                if (f & 4) { v += (f & 32) ? d.u8(pos) : -d.u8(pos); pos += 1; }
                else if (!(f & 32)) { v += d.i16(pos); pos += 2; }
                pts[k].y = v;
            }
            std::size_t first = 0;
            for (int c = 0; c < contours; ++c) {
                const std::size_t last = static_cast<std::size_t>(ends[static_cast<std::size_t>(c)]);
                if (last < first || last >= points)
                    break;
                const std::size_t m = last - first + 1;
                auto P = [&](std::size_t i) { return pts[first + i % m]; };
                auto on = [&](std::size_t i) { return (flags[first + i % m] & 1) != 0; };
                // start on an on-curve point (or the midpoint of two off-curve points)
                PointF start;
                std::size_t begin; // index of the first point after the start
                std::size_t count; // points to walk
                if (on(0)) { start = P(0); begin = 1; count = m - 1; }
                else if (on(m - 1)) { start = P(m - 1); begin = 0; count = m - 1; }
                else { start = {(P(0).x + P(m - 1).x) / 2, (P(0).y + P(m - 1).y) / 2}; begin = 0; count = m; }
                out.moveTo(start.x, start.y);
                bool havePending = false;
                PointF pending{};
                for (std::size_t k = 0; k < count; ++k) {
                    const std::size_t i = begin + k;
                    const PointF q = P(i);
                    if (on(i)) {
                        if (havePending) out.quadTo(pending.x, pending.y, q.x, q.y);
                        else out.lineTo(q.x, q.y);
                        havePending = false;
                    } else {
                        if (havePending) {
                            const PointF mid{(pending.x + q.x) / 2, (pending.y + q.y) / 2};
                            out.quadTo(pending.x, pending.y, mid.x, mid.y);
                        }
                        pending = q;
                        havePending = true;
                    }
                }
                if (havePending)
                    out.quadTo(pending.x, pending.y, start.x, start.y);
                out.close();
                first = last + 1;
            }
            return;
        }
        // composite glyph
        std::size_t pos = 10;
        for (int guard = 0; guard < 64; ++guard) {
            const std::uint16_t f = d.u16(pos), child = d.u16(pos + 2);
            pos += 4;
            double dx, dy;
            if (f & 1) { dx = d.i16(pos); dy = d.i16(pos + 2); pos += 4; }
            else { dx = static_cast<std::int8_t>(d.u8(pos)); dy = static_cast<std::int8_t>(d.u8(pos + 1)); pos += 2; }
            if (!(f & 2))
                dx = dy = 0; // point matching: not supported
            double a = 1, b = 0, c = 0, e = 1;
            auto f2 = [&](std::size_t at) { return d.i16(at) / 16384.0; };
            if (f & 8) { a = e = f2(pos); pos += 2; }
            else if (f & 0x40) { a = f2(pos); e = f2(pos + 2); pos += 4; }
            else if (f & 0x80) { a = f2(pos); b = f2(pos + 2); c = f2(pos + 4); e = f2(pos + 6); pos += 8; }
            VectorPath part;
            glyfOutline(child, part, depth + 1);
            for (const VectorPath::Element& el : part.elements()) {
                auto m = [&](PointF p) { return PointF{a * p.x + c * p.y + dx, b * p.x + e * p.y + dy}; };
                const PointF p0 = m(el.p[0]), p1 = m(el.p[1]), p2 = m(el.p[2]);
                switch (el.command) {
                case VectorPath::Command::MoveTo: out.moveTo(p0.x, p0.y); break;
                case VectorPath::Command::LineTo: out.lineTo(p0.x, p0.y); break;
                case VectorPath::Command::QuadTo: out.quadTo(p0.x, p0.y, p1.x, p1.y); break;
                case VectorPath::Command::CubicTo: out.cubicTo(p0.x, p0.y, p1.x, p1.y, p2.x, p2.y); break;
                case VectorPath::Command::Close: out.close(); break;
                }
            }
            if (!(f & 0x20))
                break;
        }
    }

    // ---- GPOS pair adjustment ----
    static int coverageIndex(Span cov, int glyph) {
        const int format = cov.u16(0);
        const std::size_t count = cov.u16(2);
        if (format == 1) {
            std::size_t lo = 0, hi = count;
            while (lo < hi) {
                const std::size_t mid = (lo + hi) / 2;
                const int g = cov.u16(4 + 2 * mid);
                if (g < glyph) lo = mid + 1;
                else if (g > glyph) hi = mid;
                else return static_cast<int>(mid);
            }
        } else if (format == 2) {
            for (std::size_t r = 0; r < count; ++r) {
                const std::size_t at = 4 + 6 * r;
                const int start = cov.u16(at), end = cov.u16(at + 2);
                if (glyph >= start && glyph <= end)
                    return cov.u16(at + 4) + glyph - start;
            }
        }
        return -1;
    }
    static int classOf(Span cd, int glyph) {
        const int format = cd.u16(0);
        if (format == 1) {
            const int start = cd.u16(2), count = cd.u16(4);
            return glyph >= start && glyph < start + count ? cd.u16(6 + 2 * static_cast<std::size_t>(glyph - start)) : 0;
        }
        if (format == 2) {
            const std::size_t count = cd.u16(2);
            for (std::size_t r = 0; r < count; ++r) {
                const std::size_t at = 4 + 6 * r;
                if (glyph >= cd.u16(at) && glyph <= cd.u16(at + 2))
                    return cd.u16(at + 4);
            }
        }
        return 0;
    }
    static int xAdvance(Span rec, int valueFormat) { // XAdvance field of a ValueRecord, 0 if absent
        if (!(valueFormat & 4))
            return 0;
        return rec.i16(2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(valueFormat & 3))));
    }
    bool pairPos(Span st, int left, int right, int& value) const {
        const int format = st.u16(0);
        const Span cov = st.from(st.u16(2));
        const int vf1 = st.u16(4), vf2 = st.u16(6);
        const std::size_t size1 = 2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(vf1))),
                          size2 = 2 * static_cast<std::size_t>(std::popcount(static_cast<unsigned>(vf2)));
        const int ci = coverageIndex(cov, left);
        if (ci < 0)
            return false;
        if (format == 1) {
            const Span set = st.from(st.u16(10 + 2 * static_cast<std::size_t>(ci)));
            const std::size_t count = set.u16(0), recSize = 2 + size1 + size2;
            std::size_t lo = 0, hi = count;
            while (lo < hi) {
                const std::size_t mid = (lo + hi) / 2;
                const int g = set.u16(2 + mid * recSize);
                if (g < right) lo = mid + 1;
                else if (g > right) hi = mid;
                else {
                    value = xAdvance(set.from(2 + mid * recSize + 2), vf1);
                    return true;
                }
            }
            return false;
        }
        if (format == 2) {
            const Span cd1 = st.from(st.u16(8)), cd2 = st.from(st.u16(10));
            const std::size_t c1count = st.u16(12), c2count = st.u16(14);
            const std::size_t c1 = static_cast<std::size_t>(classOf(cd1, left)), c2 = static_cast<std::size_t>(classOf(cd2, right));
            if (c1 >= c1count || c2 >= c2count)
                return false;
            value = xAdvance(st.from(16 + (c1 * c2count + c2) * (size1 + size2)), vf1);
            return true;
        }
        return false;
    }
    int gposKerning(int left, int right) const {
        const Span lookups = gpos.from(gpos.u16(8));
        for (std::size_t off : kernLookups) {
            const Span lk = lookups.from(off);
            const int type = lk.u16(0);
            const std::size_t subCount = lk.u16(4);
            for (std::size_t k = 0; k < subCount; ++k) {
                Span st = lk.from(lk.u16(6 + 2 * k));
                int t = type;
                if (t == 9) { // extension
                    t = st.u16(2);
                    st = st.from(st.u32(4));
                }
                int value = 0;
                if (t == 2 && pairPos(st, left, right, value))
                    return value;
            }
        }
        return 0;
    }
    void collectKernLookups() {
        if (gpos.empty())
            return;
        const Span features = gpos.from(gpos.u16(6));
        const Span lookups = gpos.from(gpos.u16(8));
        const std::size_t count = features.u16(0);
        std::vector<std::size_t> idx;
        for (std::size_t f = 0; f < count; ++f) {
            if (features.u32(2 + 6 * f) != tag("kern"))
                continue;
            const Span feat = features.from(features.u16(2 + 6 * f + 4));
            const std::size_t n = feat.u16(2);
            for (std::size_t k = 0; k < n; ++k)
                idx.push_back(feat.u16(4 + 2 * k));
        }
        std::sort(idx.begin(), idx.end());
        idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
        for (std::size_t i : idx)
            if (i < lookups.u16(0))
                kernLookups.push_back(lookups.u16(2 + 2 * i));
    }
};

Font::~Font() = default;

int Font::faceCount(const std::uint8_t* data, std::size_t size) {
    const Span file{data, size};
    const std::uint32_t v = file.u32(0);
    if (v == tag("ttcf"))
        return static_cast<int>(std::min<std::uint32_t>(file.u32(8), 256));
    return (v == 0x00010000u || v == tag("true") || v == tag("OTTO")) ? 1 : 0;
}

bool Font::readInfo(const std::uint8_t* data, std::size_t size, int faceIndex, FaceInfo& info) {
    const Span file{data, size};
    const std::size_t dir = faceOffset(file, faceIndex);
    if (dir == SIZE_MAX)
        return false;
    const Span name = findTable(file, dir, tag("name")), os2 = findTable(file, dir, tag("OS/2")), post = findTable(file, dir, tag("post"));
    return readInfoFromTables(name.p, name.n, os2.p, os2.n, post.p, post.n, info);
}

bool Font::readInfoFromTables(const std::uint8_t* nameData, std::size_t nameSize, const std::uint8_t* os2Data, std::size_t os2Size,
                              const std::uint8_t* postData, std::size_t postSize, FaceInfo& info) {
    const Span name{nameData, nameSize};
    info.family = nameString(name, 16);
    if (info.family.empty())
        info.family = nameString(name, 1);
    info.style = nameString(name, 17);
    if (info.style.empty())
        info.style = nameString(name, 2);
    const Span os2{os2Data, os2Size};
    if (os2.n >= 64) {
        info.weight = os2.u16(4);
        info.italic = (os2.u16(62) & 0x201) != 0; // italic or oblique
    } else {
        std::string st = info.style;
        for (char& ch : st)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        info.italic = st.find("italic") != std::string::npos || st.find("oblique") != std::string::npos;
        info.weight = st.find("bold") != std::string::npos ? 700 : 400;
    }
    const Span post{postData, postSize};
    info.monospace = post.u32(12) != 0;
    return !info.family.empty();
}

std::shared_ptr<const Font> Font::load(std::vector<std::uint8_t> data, int faceIndex, std::string& error) {
    std::shared_ptr<Font> f(new Font());
    f->d_ = std::make_unique<Impl>();
    Impl& d = *f->d_;
    d.data = std::move(data);
    const Span file{d.data.data(), d.data.size()};
    const std::size_t dir = faceOffset(file, faceIndex);
    if (dir == SIZE_MAX) {
        error = "font: not an OpenType/TrueType font";
        return nullptr;
    }
    d.head = findTable(file, dir, tag("head"));
    d.hhea = findTable(file, dir, tag("hhea"));
    d.hmtx = findTable(file, dir, tag("hmtx"));
    d.maxp = findTable(file, dir, tag("maxp"));
    const Span cmap = findTable(file, dir, tag("cmap"));
    if (d.head.n < 54 || d.hhea.n < 36 || d.maxp.n < 6 || cmap.empty()) {
        error = "font: required tables missing";
        return nullptr;
    }
    f->unitsPerEm_ = std::max<int>(16, d.head.u16(18));
    d.locFormat = d.head.i16(50);
    d.numGlyphs = d.maxp.u16(4);
    d.numHMetrics = d.hhea.u16(34);
    f->ascender_ = d.hhea.i16(4);
    f->descender_ = d.hhea.i16(6);
    // cmap: prefer full Unicode (format 12), then BMP (format 4)
    int bestScore = -1;
    const std::size_t tables = cmap.u16(2);
    for (std::size_t i = 0; i < tables; ++i) {
        const int platform = cmap.u16(4 + 8 * i), encoding = cmap.u16(6 + 8 * i);
        const Span sub = cmap.from(cmap.u32(8 + 8 * i));
        const int format = sub.u16(0);
        int score = -1;
        if (format == 12 && (platform == 0 || (platform == 3 && encoding == 10))) score = 3;
        else if (format == 4 && (platform == 0 || (platform == 3 && encoding == 1))) score = 2;
        else if (format == 4 && platform == 3 && encoding == 0) score = 1; // symbol fonts
        if (score > bestScore) {
            bestScore = score;
            d.cmapSub = sub;
            d.cmapFormat = format;
        }
    }
    if (bestScore < 0) {
        error = "font: no Unicode cmap";
        return nullptr;
    }
    d.loca = findTable(file, dir, tag("loca"));
    d.glyf = findTable(file, dir, tag("glyf"));
    if (d.glyf.empty()) {
        const Span cff = findTable(file, dir, tag("CFF "));
        if (cff.empty() || !parseCff(cff, d.cff)) {
            error = "font: no supported outlines (glyf or CFF)";
            return nullptr;
        }
        d.isCff = true;
    }
    d.kern = findTable(file, dir, tag("kern"));
    d.gpos = findTable(file, dir, tag("GPOS"));
    d.collectKernLookups();
    const Span post = findTable(file, dir, tag("post"));
    if (post.n >= 12) {
        f->underlinePosition_ = post.i16(8);
        f->underlineThickness_ = std::max<int>(1, post.i16(10));
    }
    readInfo(file.p, file.n, faceIndex, f->info_);
    return f;
}

int Font::glyphIndex(char32_t codepoint) const {
    const int g = d_->glyphFor(codepoint);
    return g < d_->numGlyphs ? g : 0;
}

int Font::advance(int glyph) const {
    if (d_->numHMetrics <= 0 || glyph < 0)
        return 0;
    const int i = std::min(glyph, d_->numHMetrics - 1);
    return d_->hmtx.u16(4 * static_cast<std::size_t>(i));
}

int Font::kerning(int left, int right) const {
    const std::uint32_t key = static_cast<std::uint32_t>(left) << 16 | static_cast<std::uint32_t>(right & 0xFFFF);
    std::lock_guard<std::mutex> lock(d_->kernMutex);
    if (const auto it = d_->kernCache.find(key); it != d_->kernCache.end())
        return it->second;
    int value = 0;
    if (!d_->kernLookups.empty()) {
        value = d_->gposKerning(left, right);
    } else if (d_->kern.n >= 4 && d_->kern.u16(0) == 0) { // kern table version 0, format 0 subtables
        const std::size_t count = d_->kern.u16(2);
        std::size_t at = 4;
        for (std::size_t t = 0; t < count && value == 0; ++t) {
            const Span st = d_->kern.from(at);
            const std::size_t len = st.u16(2);
            if ((st.u16(4) >> 8) == 0 && (st.u16(4) & 1)) { // format 0, horizontal
                const std::size_t pairs = st.u16(6);
                std::size_t lo = 0, hi = pairs;
                while (lo < hi) {
                    const std::size_t mid = (lo + hi) / 2;
                    const std::uint32_t k = st.u32(14 + 6 * mid);
                    if (k < key) lo = mid + 1;
                    else if (k > key) hi = mid;
                    else { value = st.i16(14 + 6 * mid + 4); break; }
                }
            }
            if (len == 0)
                break;
            at += len;
        }
    }
    if (d_->kernCache.size() < 65536)
        d_->kernCache.emplace(key, value);
    return value;
}

VectorPath Font::outline(int glyph) const {
    VectorPath p;
    if (glyph < 0 || glyph >= d_->numGlyphs)
        return p;
    if (d_->isCff) {
        if (static_cast<std::size_t>(glyph) < d_->cff.numGlyphs)
            CharString(d_->cff, d_->cff.fdFor(glyph), p).run(d_->cff.charStrings.item(static_cast<std::size_t>(glyph)));
    } else {
        d_->glyfOutline(glyph, p, 0);
    }
    return p;
}

} // namespace lmb::detail::font
