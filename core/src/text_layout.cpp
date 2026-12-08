// Text layer layout, see text_layout.h.

#include "text_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "font/font_index.h"

namespace lmb::detail {

std::vector<char32_t> decodeUtf8(const std::string& s) {
    std::vector<char32_t> out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        char32_t cp = n == 0 ? c : n == 1 ? c & 0x1F : n == 2 ? c & 0x0F : c & 0x07;
        bool ok = n >= 0 && i + static_cast<std::size_t>(n) < s.size() + (n == 0 ? 1 : 0);
        for (int k = 1; ok && k <= n; ++k) {
            const auto t = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            ok = (t & 0xC0) == 0x80;
            cp = (cp << 6) | (t & 0x3F);
        }
        if (!ok) { // (an invalid byte: U+FFFD, go on with the next one)
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        out.push_back(cp);
        i += static_cast<std::size_t>(n) + 1;
    }
    return out;
}

std::string encodeUtf8(char32_t c) {
    std::string o;
    if (c < 0x80) {
        o += static_cast<char>(c);
    } else if (c < 0x800) {
        o += static_cast<char>(0xC0 | (c >> 6));
        o += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        o += static_cast<char>(0xE0 | (c >> 12));
        o += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        o += static_cast<char>(0xF0 | (c >> 18));
        o += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        o += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (c & 0x3F));
    }
    return o;
}

namespace {

// "Noto Serif, 'DejaVu Serif', serif" -> the names
std::vector<std::string> familyList(const std::string& s) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i <= s.size()) {
        const std::size_t j = std::min(s.find(',', i), s.size());
        std::string f = s.substr(i, j - i);
        const auto a = f.find_first_not_of(" \t\"'"), b = f.find_last_not_of(" \t\"'");
        if (a != std::string::npos)
            out.push_back(f.substr(a, b - a + 1));
        i = j + 1;
    }
    return out;
}

std::string hex(Color c) {
    char b[8];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.r, c.g, c.b);
    return b;
}

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.4f", v);
    std::string s = b; // (no trailing zeros)
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    return s.empty() || s == "-0" ? "0" : s;
}

std::string escaped(const std::string& s) {
    std::string o;
    for (char c : s)
        o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : std::string(1, c);
    return o;
}

} // namespace

TextLayout TextLayout::make(const TextSettings& in) {
    TextLayout t;
    t.settings = in;
    TextSettings& s = t.settings;
    s.size = std::clamp(std::isfinite(s.size) ? s.size : 32.0, 1.0, 2000.0);
    s.weight = std::clamp(s.weight, 1, 1000);
    s.lineHeight = std::clamp(std::isfinite(s.lineHeight) ? s.lineHeight : 1.25, 0.1, 20.0);
    s.letterSpacing = std::isfinite(s.letterSpacing) ? std::clamp(s.letterSpacing, -s.size, 10 * s.size) : 0.0;
    s.boxWidth = std::isfinite(s.boxWidth) ? std::clamp(s.boxWidth, 0.0, 30000.0) : 0.0;
    s.strokeWidth = std::isfinite(s.strokeWidth) ? std::clamp(s.strokeWidth, 0.0, s.size) : 0.0;
    t.chars = decodeUtf8(s.text);
    if (t.chars.size() > 100000) // (a text layer, not a book)
        t.chars.resize(100000);
    for (char32_t& c : t.chars)
        if (c == U'\r')
            c = U' ';

    // the advances, from the faces the drawing will use
    const auto primary = font::match(familyList(s.fontFamily), s.weight, s.italic);
    double asc = 0.8 * s.size, desc = -0.2 * s.size;
    if (primary) {
        const double scale = s.size / primary->unitsPerEm();
        asc = primary->ascender() * scale;
        desc = primary->descender() * scale;
    }
    const std::size_t n = t.chars.size();
    t.advance.assign(n, 0.0);
    std::vector<int> glyph(n, -1);
    std::vector<const font::Font*> face(n, nullptr);
    std::vector<std::shared_ptr<const font::Font>> keep;
    for (std::size_t i = 0; i < n; ++i) {
        char32_t c = t.chars[i];
        if (c == U'\n')
            continue;
        const bool tab = c == U'\t';
        if (tab)
            c = U' ';
        auto f = primary;
        if (!f)
            continue;
        int g = f->glyphIndex(c);
        if (g == 0 && c > 32)
            if (auto fb = font::fallbackFor(c, s.weight, s.italic)) {
                f = fb;
                g = f->glyphIndex(c);
                keep.push_back(fb);
            }
        const double scale = s.size / f->unitsPerEm();
        t.advance[i] = (f->advance(g) * scale + s.letterSpacing) * (tab ? 4 : 1);
        glyph[i] = tab ? -1 : g;
        face[i] = f.get();
    }
    for (std::size_t i = 0; i + 1 < n; ++i) // kerning with the next character (same face)
        if (glyph[i] >= 0 && glyph[i + 1] >= 0 && face[i] == face[i + 1])
            t.advance[i] += face[i]->kerning(glyph[i], glyph[i + 1]) * s.size / face[i]->unitsPerEm();

    // lines: hard breaks at '\n', wrapping at spaces (inside a word when it is too long)
    auto isSpace = [&](std::size_t i) { return t.chars[i] == U' ' || t.chars[i] == U'\t'; };
    std::size_t ps = 0;
    for (;;) {
        std::size_t pe = ps;
        while (pe < n && t.chars[pe] != U'\n')
            ++pe;
        std::size_t ls = ps;
        while (true) {
            std::size_t i = ls, breakAt = ls;
            double w = 0;
            bool wrapped = false;
            if (s.boxWidth > 0)
                for (; i < pe; ++i) {
                    if (isSpace(i)) { // (spaces may hang over the edge)
                        w += t.advance[i];
                        breakAt = i + 1;
                        continue;
                    }
                    if (w + t.advance[i] > s.boxWidth && i > ls) {
                        if (breakAt <= ls)
                            breakAt = i; // a word longer than the box
                        wrapped = true;
                        break;
                    }
                    w += t.advance[i];
                }
            const std::size_t le = wrapped ? breakAt : pe;
            Line l;
            l.start = static_cast<int>(ls);
            l.end = static_cast<int>(le);
            l.wrapped = wrapped;
            std::size_t last = le;
            while (last > ls && isSpace(last - 1))
                --last;
            for (std::size_t k = ls; k < last; ++k)
                l.width += t.advance[k];
            t.lines.push_back(l);
            if (!wrapped)
                break;
            ls = le;
        }
        if (pe >= n)
            break;
        ps = pe + 1;
    }

    double widest = 0;
    for (const Line& l : t.lines)
        widest = std::max(widest, l.width);
    const double box = s.boxWidth > 0 ? s.boxWidth : widest;
    for (Line& l : t.lines)
        l.offset = s.align == TextAlign::Left ? 0.0 : s.align == TextAlign::Center ? (box - l.width) / 2 : box - l.width;
    t.lineHeight = s.lineHeight * s.size;
    t.baseline = (t.lineHeight - (asc - desc)) / 2 + asc;
    t.pad = std::ceil(s.size * 0.25 + s.strokeWidth);
    t.width = std::max(1, static_cast<int>(std::ceil(box + 2 * t.pad)));
    t.height = std::max(1, static_cast<int>(std::ceil(static_cast<double>(t.lines.size()) * t.lineHeight + 2 * t.pad)));
    return t;
}

int TextLayout::lineOf(int index) const {
    index = std::clamp(index, 0, length());
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const Line& l = lines[k];
        // the end of a wrapped line is the start of the next one
        if (index >= l.start && (index < l.end || (index == l.end && !l.wrapped)))
            return static_cast<int>(k);
    }
    return static_cast<int>(lines.size()) - 1;
}

double TextLayout::caretX(int line, int index) const {
    const Line& l = lines[static_cast<std::size_t>(line)];
    double x = pad + l.offset;
    for (int i = l.start; i < std::min(index, l.end); ++i)
        x += advance[static_cast<std::size_t>(i)];
    return x;
}

RectF TextLayout::caret(int index) const {
    const int line = lineOf(index);
    return {caretX(line, std::clamp(index, 0, length())), pad + line * lineHeight, 0.0, lineHeight};
}

int TextLayout::indexAt(PointF p) const {
    const int line = std::clamp(static_cast<int>(std::floor((p.y - pad) / lineHeight)), 0, static_cast<int>(lines.size()) - 1);
    const Line& l = lines[static_cast<std::size_t>(line)];
    // the last position on a wrapped line is before its hanging space (its end is the next line)
    int last = l.end;
    if (l.wrapped && last > l.start)
        --last;
    double x = pad + l.offset;
    for (int i = l.start; i < last; ++i) {
        const double a = advance[static_cast<std::size_t>(i)];
        if (p.x < x + a / 2)
            return i;
        x += a;
    }
    return last;
}

std::vector<RectF> TextLayout::rangeRects(int from, int to) const {
    std::vector<RectF> out;
    from = std::clamp(from, 0, length());
    to = std::clamp(to, 0, length());
    if (from > to)
        std::swap(from, to);
    if (from == to)
        return out;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const Line& l = lines[k];
        const int a = std::max(from, l.start), b = std::min(to, l.end);
        const bool newline = !l.wrapped && to > l.end && from <= l.end && k + 1 < lines.size(); // the '\n' shows as a little space
        if (a > b || (a == b && !newline))
            continue;
        const double x0 = caretX(static_cast<int>(k), a);
        double x1 = caretX(static_cast<int>(k), b);
        if (newline)
            x1 += settings.size * 0.3;
        out.push_back({x0, pad + static_cast<double>(k) * lineHeight, x1 - x0, lineHeight});
    }
    return out;
}

std::string TextLayout::svg() const {
    const TextSettings& s = settings;
    std::string o = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + std::to_string(width) + "\" height=\"" + std::to_string(height) +
                    "\" viewBox=\"0 0 " + std::to_string(width) + ' ' + std::to_string(height) + "\"><text xml:space=\"preserve\" font-family=\"" +
                    escaped(s.fontFamily) + "\" font-size=\"" + num(s.size) + "\" font-weight=\"" + std::to_string(s.weight) +
                    "\" font-style=\"" + (s.italic ? "italic" : "normal") + "\" fill=\"" + hex(s.color) + "\" fill-opacity=\"" +
                    num(s.color.a / 255.0) + '"';
    if (s.strokeWidth > 0)
        o += " stroke=\"" + hex(s.strokeColor) + "\" stroke-opacity=\"" + num(s.strokeColor.a / 255.0) + "\" stroke-width=\"" +
             num(s.strokeWidth) + "\" stroke-linejoin=\"round\"";
    if (s.underline)
        o += " text-decoration=\"underline\"";
    o += '>';
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const Line& l = lines[k];
        std::string xs, text;
        double x = pad + l.offset;
        for (int i = l.start; i < l.end; ++i) {
            const char32_t c = chars[static_cast<std::size_t>(i)];
            xs += (xs.empty() ? "" : " ") + num(x);
            text += c == U'\t' ? std::string(" ") : encodeUtf8(c);
            x += advance[static_cast<std::size_t>(i)];
        }
        if (text.empty())
            continue;
        o += "<tspan x=\"" + xs + "\" y=\"" + num(pad + static_cast<double>(k) * lineHeight + baseline) + "\">" + escaped(text) + "</tspan>";
    }
    return o + "</text></svg>";
}

} // namespace lmb::detail
