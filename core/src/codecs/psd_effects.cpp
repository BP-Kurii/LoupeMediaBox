// PSD layer effects: the "lfx2" / "lmfx" object descriptors of a layer record become a
// LayerStyle; the pictures of pattern fills come from the file's "Patt"/"Pat2"/"Pat3" blocks.
// Formats: Adobe's "Photoshop File Formats Specification" (Descriptor structure, Object Based
// Effects Layer Info, Patterns, Virtual Memory Array List).

#include <algorithm>
#include <cmath>
#include <cstring>

#include "codecs/byte_reader.h"
#include "codecs/codecs.h"
#include "codecs/packbits.h"

namespace lmb::detail {
namespace {

// ---- descriptors: a generic tree ----

struct DValue {
    enum class Type { None, Object, List, Number, Text, Enum, Bool } type = Type::None;
    double number = 0.0;
    std::string unit; // UntF: "#Ang", "#Prc", "#Pxl", ...
    std::string text; // Text; Enum: the value; Object: the class id
    bool flag = false;
    std::vector<std::string> keys;                     // Object: the keys of `values`, in order
    std::vector<DValue> values;                         // (no pair<string, DValue>: DValue is incomplete here)
    std::vector<DValue> list;                           // List

    const DValue* get(const char* key) const {
        if (type != Type::Object)
            return nullptr;
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key)
                return &values[i];
        return nullptr;
    }
};

class DescReader {
public:
    DescReader(const std::uint8_t* p, std::size_t n) : p_(p), end_(p + n) {}

    bool descriptor(DValue& out, int depth = 0) {
        if (depth > 32)
            return false;
        out.type = DValue::Type::Object;
        std::string name;
        if (!unicode(name) || !key(out.text))
            return false;
        std::uint32_t count = 0;
        if (!u32(count) || count > left() / 5)
            return false;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::string k;
            if (!key(k))
                return false;
            out.keys.push_back(std::move(k));
            out.values.emplace_back();
            if (!value(out.values.back(), depth + 1))
                return false;
        }
        return true;
    }

private:
    std::size_t left() const { return static_cast<std::size_t>(end_ - p_); }
    bool skip(std::size_t n) {
        if (n > left())
            return false;
        p_ += n;
        return true;
    }
    bool u32(std::uint32_t& v) {
        if (left() < 4)
            return false;
        v = readBe32(p_);
        p_ += 4;
        return true;
    }
    bool f64(double& v) {
        if (left() < 8)
            return false;
        const std::uint64_t bits = (std::uint64_t{readBe32(p_)} << 32) | readBe32(p_ + 4);
        std::memcpy(&v, &bits, 8);
        p_ += 8;
        if (!std::isfinite(v))
            v = 0.0;
        return true;
    }
    bool four(std::string& s) {
        if (left() < 4)
            return false;
        s.assign(reinterpret_cast<const char*>(p_), 4);
        p_ += 4;
        return true;
    }
    // a class / key id: a length, or 0 and four characters
    bool key(std::string& s) {
        std::uint32_t n = 0;
        if (!u32(n))
            return false;
        if (n == 0)
            return four(s);
        if (n > left())
            return false;
        s.assign(reinterpret_cast<const char*>(p_), n);
        p_ += n;
        return true;
    }
    bool unicode(std::string& s) {
        std::uint32_t n = 0;
        if (!u32(n) || n > left() / 2)
            return false;
        s.clear();
        for (std::uint32_t i = 0; i < n; ++i) {
            std::uint32_t c = readBe16(p_ + 2 * i);
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
                const std::uint32_t lo = readBe16(p_ + 2 * i + 2);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    ++i;
                }
            }
            if (c == 0)
                continue; // (the strings end with a NUL)
            if (c < 0x80) {
                s += static_cast<char>(c);
            } else if (c < 0x800) {
                s += static_cast<char>(0xC0 | (c >> 6));
                s += static_cast<char>(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                s += static_cast<char>(0xE0 | (c >> 12));
                s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                s += static_cast<char>(0x80 | (c & 0x3F));
            } else {
                s += static_cast<char>(0xF0 | (c >> 18));
                s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
                s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                s += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
        p_ += 2 * std::size_t{n};
        return true;
    }
    bool value(DValue& v, int depth) {
        std::string type;
        if (!four(type))
            return false;
        if (type == "Objc" || type == "GlbO")
            return descriptor(v, depth);
        if (type == "VlLs") {
            std::uint32_t count = 0;
            if (!u32(count) || count > left() / 4)
                return false;
            v.type = DValue::Type::List;
            v.list.resize(count);
            for (DValue& e : v.list)
                if (!value(e, depth + 1))
                    return false;
            return true;
        }
        if (type == "doub") {
            v.type = DValue::Type::Number;
            return f64(v.number);
        }
        if (type == "UntF") {
            v.type = DValue::Type::Number;
            return four(v.unit) && f64(v.number);
        }
        if (type == "UnFl") { // unit + count + doubles: the first
            std::uint32_t count = 0;
            v.type = DValue::Type::Number;
            if (!four(v.unit) || !u32(count) || count > left() / 8)
                return false;
            for (std::uint32_t i = 0; i < count; ++i) {
                double d = 0;
                if (!f64(d))
                    return false;
                if (i == 0)
                    v.number = d;
            }
            return true;
        }
        if (type == "long") {
            std::uint32_t x = 0;
            v.type = DValue::Type::Number;
            if (!u32(x))
                return false;
            v.number = static_cast<double>(static_cast<std::int32_t>(x));
            return true;
        }
        if (type == "comp") {
            std::uint32_t hi = 0, lo = 0;
            v.type = DValue::Type::Number;
            if (!u32(hi) || !u32(lo))
                return false;
            v.number = static_cast<double>(static_cast<std::int64_t>((std::uint64_t{hi} << 32) | lo));
            return true;
        }
        if (type == "bool") {
            if (left() < 1)
                return false;
            v.type = DValue::Type::Bool;
            v.flag = *p_ != 0;
            return skip(1);
        }
        if (type == "TEXT") {
            v.type = DValue::Type::Text;
            return unicode(v.text);
        }
        if (type == "enum") {
            std::string enumType;
            v.type = DValue::Type::Enum;
            return key(enumType) && key(v.text);
        }
        if (type == "type" || type == "GlbC") {
            std::string name;
            return unicode(name) && key(v.text);
        }
        if (type == "alis" || type == "tdta" || type == "Pth ") {
            std::uint32_t n = 0;
            return u32(n) && skip(n);
        }
        if (type == "obj ") { // a reference: skipped
            std::uint32_t count = 0;
            if (!u32(count) || count > left() / 4)
                return false;
            for (std::uint32_t i = 0; i < count; ++i) {
                std::string form, s;
                std::uint32_t n = 0;
                if (!four(form))
                    return false;
                if (form == "prop") {
                    if (!unicode(s) || !key(s) || !key(s))
                        return false;
                } else if (form == "Clss") {
                    if (!unicode(s) || !key(s))
                        return false;
                } else if (form == "Enmr") {
                    if (!unicode(s) || !key(s) || !key(s) || !key(s))
                        return false;
                } else if (form == "rele") {
                    if (!unicode(s) || !key(s) || !u32(n))
                        return false;
                } else if (form == "Idnt" || form == "indx") {
                    if (!u32(n))
                        return false;
                } else if (form == "name") {
                    if (!unicode(s) || !key(s) || !unicode(s))
                        return false;
                } else {
                    return false;
                }
            }
            return true;
        }
        return false; // (ObAr and unknown types: not in effects)
    }

    const std::uint8_t* p_;
    const std::uint8_t* end_;
};

// ---- values ----

double num(const DValue* v, double fallback) { return v && v->type == DValue::Type::Number ? v->number : fallback; }
double pct(const DValue* v, double fallback) { return v && v->type == DValue::Type::Number ? v->number / 100.0 : fallback; }
bool flag(const DValue* v, bool fallback) { return v && v->type == DValue::Type::Bool ? v->flag : fallback; }
std::string enumOf(const DValue* v) { return v && v->type == DValue::Type::Enum ? v->text : std::string(); }

std::uint8_t byte(double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 255.0))); }

double srgbEncode(double l) {
    l = std::clamp(l, 0.0, 1.0);
    return l <= 0.0031308 ? 12.92 * l : 1.055 * std::pow(l, 1.0 / 2.4) - 0.055;
}

Color colorOf(const DValue* c, Color fallback) {
    if (!c || c->type != DValue::Type::Object)
        return fallback;
    if (c->text == "RGBC") {
        if (const DValue* r = c->get("redFloat"))
            return Color::fromRgb(byte(r->number * 255.0), byte(num(c->get("greenFloat"), 0) * 255.0), byte(num(c->get("blueFloat"), 0) * 255.0));
        return Color::fromRgb(byte(num(c->get("Rd  "), 0)), byte(num(c->get("Grn "), 0)), byte(num(c->get("Bl  "), 0)));
    }
    if (c->text == "Grsc") { // percent of black
        const std::uint8_t g = byte(255.0 * (1.0 - num(c->get("Gry "), 0) / 100.0));
        return Color::fromRgb(g, g, g);
    }
    if (c->text == "HSBC") {
        double h = std::fmod(num(c->get("H   "), 0) / 60.0, 6.0);
        if (h < 0)
            h += 6.0;
        const double s = std::clamp(num(c->get("Strt"), 0) / 100.0, 0.0, 1.0), b = std::clamp(num(c->get("Brgh"), 0) / 100.0, 0.0, 1.0);
        const double f = h - std::floor(h), p = b * (1 - s), q = b * (1 - s * f), t = b * (1 - s * (1 - f));
        double rgb[6][3] = {{b, t, p}, {q, b, p}, {p, b, t}, {p, q, b}, {t, p, b}, {b, p, q}};
        const double* x = rgb[std::clamp(static_cast<int>(h), 0, 5)];
        return Color::fromRgb(byte(x[0] * 255), byte(x[1] * 255), byte(x[2] * 255));
    }
    if (c->text == "CMYC") { // (no profile: the naive formula)
        const double k = num(c->get("Blck"), 0) / 100.0;
        auto ch = [&](const char* key) { return byte(255.0 * (1.0 - num(c->get(key), 0) / 100.0) * (1.0 - k)); };
        return Color::fromRgb(ch("Cyn "), ch("Mgnt"), ch("Ylw "));
    }
    if (c->text == "LbCl") { // Lab (D50) -> XYZ -> sRGB (Bradford-adapted matrix)
        const double L = num(c->get("Lmnc"), 0), a = num(c->get("A   "), 0), bb = num(c->get("B   "), 0);
        const double fy = (L + 16) / 116, fx = fy + a / 500, fz = fy - bb / 200;
        auto inv = [](double t) { return t > 6.0 / 29 ? t * t * t : 3 * (6.0 / 29) * (6.0 / 29) * (t - 4.0 / 29); };
        const double X = 0.9642 * inv(fx), Y = inv(fy), Z = 0.8249 * inv(fz);
        const double r = 3.1339 * X - 1.6169 * Y - 0.4906 * Z, g = -0.9788 * X + 1.9161 * Y + 0.0335 * Z, b = 0.0719 * X - 0.2290 * Y + 1.4052 * Z;
        return Color::fromRgb(byte(srgbEncode(r) * 255), byte(srgbEncode(g) * 255), byte(srgbEncode(b) * 255));
    }
    return fallback; // (book colors and others)
}

BlendMode blendOf(const DValue* v, BlendMode fallback) {
    static const std::pair<const char*, BlendMode> map[] = {
        {"Nrml", BlendMode::Normal},         {"Dslv", BlendMode::Normal},          {"Drkn", BlendMode::Darken},
        {"Mltp", BlendMode::Multiply},       {"CBrn", BlendMode::ColorBurn},       {"linearBurn", BlendMode::LinearBurn},
        {"darkerColor", BlendMode::Darken},  {"Lghn", BlendMode::Lighten},         {"Scrn", BlendMode::Screen},
        {"CDdg", BlendMode::ColorDodge},     {"linearDodge", BlendMode::LinearDodge}, {"lighterColor", BlendMode::Lighten},
        {"Ovrl", BlendMode::Overlay},        {"SftL", BlendMode::SoftLight},       {"HrdL", BlendMode::HardLight},
        {"vividLight", BlendMode::HardLight}, {"linearLight", BlendMode::HardLight}, {"pinLight", BlendMode::HardLight},
        {"hardMix", BlendMode::HardLight},   {"Dfrn", BlendMode::Difference},      {"Xclu", BlendMode::Exclusion},
        {"blendSubtraction", BlendMode::Subtract}, {"blendDivide", BlendMode::Divide}, {"H   ", BlendMode::Hue},
        {"Strt", BlendMode::Saturation},     {"Clr ", BlendMode::Color},           {"Lmns", BlendMode::Luminosity},
    };
    const std::string e = enumOf(v);
    for (const auto& [k, m] : map)
        if (e == k)
            return m;
    return fallback;
}

// natural cubic spline through the points (Photoshop's smooth curves), sampled
Contour smoothContour(const std::vector<PointF>& pts) {
    const std::size_t n = pts.size();
    std::vector<double> m(n, 0.0); // second derivatives
    {
        std::vector<double> a(n, 0.0), b(n, 1.0), c(n, 0.0), d(n, 0.0);
        for (std::size_t i = 1; i + 1 < n; ++i) {
            const double h0 = pts[i].x - pts[i - 1].x, h1 = pts[i + 1].x - pts[i].x;
            if (h0 <= 0 || h1 <= 0)
                continue;
            a[i] = h0 / 6;
            b[i] = (h0 + h1) / 3;
            c[i] = h1 / 6;
            d[i] = (pts[i + 1].y - pts[i].y) / h1 - (pts[i].y - pts[i - 1].y) / h0;
        }
        for (std::size_t i = 1; i < n; ++i) { // tridiagonal elimination
            const double w = a[i] / b[i - 1];
            b[i] -= w * c[i - 1];
            d[i] -= w * d[i - 1];
        }
        m[n - 1] = d[n - 1] / b[n - 1];
        for (std::size_t i = n - 1; i-- > 0;)
            m[i] = (d[i] - c[i] * m[i + 1]) / b[i];
    }
    Contour out;
    out.points.clear();
    const int samples = 64;
    std::size_t seg = 0;
    for (int s = 0; s <= samples; ++s) {
        const double x = pts.front().x + (pts.back().x - pts.front().x) * s / samples;
        while (seg + 2 < n && x > pts[seg + 1].x)
            ++seg;
        const double h = pts[seg + 1].x - pts[seg].x;
        double y = pts[seg].y;
        if (h > 0) {
            const double t0 = pts[seg + 1].x - x, t1 = x - pts[seg].x;
            y = m[seg] * t0 * t0 * t0 / (6 * h) + m[seg + 1] * t1 * t1 * t1 / (6 * h) + (pts[seg].y / h - m[seg] * h / 6) * t0 +
                (pts[seg + 1].y / h - m[seg + 1] * h / 6) * t1;
        }
        out.points.push_back({x, std::clamp(y, 0.0, 1.0)});
    }
    return out;
}

Contour contourOf(const DValue* v, const Contour& fallback) {
    const DValue* crv = v ? v->get("Crv ") : nullptr;
    if (!crv || crv->type != DValue::Type::List || crv->list.size() < 2)
        return fallback;
    std::vector<PointF> pts;
    bool smooth = false;
    for (const DValue& p : crv->list) {
        pts.push_back({std::clamp(num(p.get("Hrzn"), 0) / 255.0, 0.0, 1.0), std::clamp(num(p.get("Vrtc"), 0) / 255.0, 0.0, 1.0)});
        smooth = smooth || flag(p.get("Cnty"), true);
    }
    std::stable_sort(pts.begin(), pts.end(), [](const PointF& a, const PointF& b) { return a.x < b.x; });
    if (pts.size() == 2 || !smooth) {
        Contour c;
        c.points = pts;
        return c;
    }
    return smoothContour(pts);
}

Gradient gradientOf(const DValue* g, const Gradient& fallback) {
    const DValue* clrs = g ? g->get("Clrs") : nullptr;
    if (!clrs || clrs->type != DValue::Type::List || clrs->list.empty())
        return fallback; // (noise gradients too)
    struct Stop {
        double at;
        double v[3];
    };
    std::vector<Stop> colors, alphas;
    for (const DValue& s : clrs->list) {
        const Color c = colorOf(s.get("Clr "), Color::fromRgb(0, 0, 0));
        colors.push_back({num(s.get("Lctn"), 0) / 4096.0, {double(c.r), double(c.g), double(c.b)}});
    }
    if (const DValue* tr = g->get("Trns"); tr && tr->type == DValue::Type::List)
        for (const DValue& s : tr->list)
            alphas.push_back({num(s.get("Lctn"), 0) / 4096.0, {pct(s.get("Opct"), 1.0) * 255.0, 0, 0}});
    if (alphas.empty())
        alphas.push_back({0.0, {255.0, 0, 0}});
    auto byPos = [](const Stop& a, const Stop& b) { return a.at < b.at; };
    std::stable_sort(colors.begin(), colors.end(), byPos);
    std::stable_sort(alphas.begin(), alphas.end(), byPos);
    auto sample = [](const std::vector<Stop>& stops, double t, int k) {
        if (t <= stops.front().at)
            return stops.front().v[k];
        for (std::size_t i = 1; i < stops.size(); ++i)
            if (t <= stops[i].at) {
                const double span = stops[i].at - stops[i - 1].at;
                const double f = span > 0 ? (t - stops[i - 1].at) / span : 1.0;
                return stops[i - 1].v[k] + (stops[i].v[k] - stops[i - 1].v[k]) * f;
            }
        return stops.back().v[k];
    };
    std::vector<double> at;
    for (const Stop& s : colors)
        at.push_back(std::clamp(s.at, 0.0, 1.0));
    for (const Stop& s : alphas)
        at.push_back(std::clamp(s.at, 0.0, 1.0));
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end(), [](double a, double b) { return std::abs(a - b) < 1e-9; }), at.end());
    Gradient out;
    out.stops.clear();
    for (double t : at)
        out.stops.push_back({t, Color::fromRgba(byte(sample(colors, t, 0)), byte(sample(colors, t, 1)), byte(sample(colors, t, 2)), byte(sample(alphas, t, 0)))});
    if (out.stops.size() == 1)
        out.stops.push_back({1.0, out.stops.front().color});
    return out;
}

GradientStyle gradientStyleOf(const DValue* v, GradientStyle fallback) {
    const std::string e = enumOf(v);
    if (e == "Lnr ") return GradientStyle::Linear;
    if (e == "Rdl ") return GradientStyle::Radial;
    if (e == "Angl") return GradientStyle::Angle;
    if (e == "Rflc") return GradientStyle::Reflected;
    if (e == "Dmnd") return GradientStyle::Diamond;
    if (e == "shapeburst") return GradientStyle::ShapeBurst;
    return fallback;
}

struct Context {
    const PsdPatterns& patterns;
    std::vector<std::string>& notes;
    const std::string& layer;
    bool missingPattern = false;
};

// One return of each kind: MSVC 19.52 crashed (internal compiler error) on the
// earlier form with returns from inside both loops.
Pattern patternOf(const DValue* p, Context& cx) {
    const PsdPattern* found = nullptr;
    if (p && p->type == DValue::Type::Object) {
        const DValue* id = p->get("Idnt");
        const DValue* name = p->get("Nm  ");
        if (id && id->type == DValue::Type::Text)
            for (const PsdPattern& x : cx.patterns)
                if (x.id == id->text) {
                    found = &x;
                    break;
                }
        if (!found && name && name->type == DValue::Type::Text)
            for (const PsdPattern& x : cx.patterns)
                if (x.name == name->text) {
                    found = &x;
                    break;
                }
        if (!found)
            cx.missingPattern = true;
    }
    return found ? found->image : defaultPattern();
}

void gradientFill(const DValue& e, GradientFill& f, const char* gradKey = "Grad") {
    f.gradient = gradientOf(e.get(gradKey), f.gradient);
    f.style = gradientStyleOf(e.get("Type"), f.style);
    f.angle = num(e.get("Angl"), f.angle);
    f.scale = std::clamp(pct(e.get("Scl "), f.scale), 0.1, 1.5);
    f.reverse = flag(e.get("Rvrs"), f.reverse);
    f.alignWithLayer = flag(e.get("Algn"), f.alignWithLayer);
    f.dither = flag(e.get("Dthr"), f.dither);
    if (const DValue* o = e.get("Ofst")) {
        f.offsetX = pct(o->get("Hrzn"), f.offsetX);
        f.offsetY = pct(o->get("Vrtc"), f.offsetY);
    }
}

void patternFill(const DValue& e, PatternFill& f, Context& cx, const char* patternKey = "Ptrn") {
    f.pattern = patternOf(e.get(patternKey), cx);
    f.scale = std::max(0.01, pct(e.get("Scl "), f.scale));
    f.linkWithLayer = flag(e.get("Algn"), f.linkWithLayer);
    if (const DValue* ph = e.get("phase")) {
        f.offsetX = num(ph->get("Hrzn"), f.offsetX);
        f.offsetY = num(ph->get("Vrtc"), f.offsetY);
    }
}

void shadow(const DValue& e, ShadowEffect& s, bool drop) {
    s.enabled = flag(e.get("enab"), true);
    s.blendMode = blendOf(e.get("Md  "), s.blendMode);
    s.color = colorOf(e.get("Clr "), s.color);
    s.opacity = pct(e.get("Opct"), s.opacity);
    s.useGlobalLight = flag(e.get("uglg"), s.useGlobalLight);
    s.angle = num(e.get("lagl"), s.angle);
    s.distance = num(e.get("Dstn"), s.distance);
    s.spread = std::clamp(pct(e.get("Ckmt"), s.spread), 0.0, 1.0);
    s.size = num(e.get("blur"), s.size);
    s.noise = pct(e.get("Nose"), s.noise);
    s.antiAliased = flag(e.get("AntA"), s.antiAliased);
    s.contour = contourOf(e.get("TrnS"), s.contour);
    if (drop)
        s.layerKnocksOut = flag(e.get("layerConceals"), s.layerKnocksOut);
}

void glow(const DValue& e, GlowEffect& g, bool inner) {
    g.enabled = flag(e.get("enab"), true);
    g.blendMode = blendOf(e.get("Md  "), g.blendMode);
    g.opacity = pct(e.get("Opct"), g.opacity);
    g.noise = pct(e.get("Nose"), g.noise);
    g.useGradient = e.get("Grad") != nullptr && e.get("Clr ") == nullptr;
    g.color = colorOf(e.get("Clr "), g.color);
    g.gradient = gradientOf(e.get("Grad"), g.gradient);
    g.technique = enumOf(e.get("GlwT")) == "PrBL" ? GlowTechnique::Precise : GlowTechnique::Softer;
    if (inner)
        g.source = enumOf(e.get("glwS")) == "SrcC" ? GlowSource::Center : GlowSource::Edge;
    g.spread = std::clamp(pct(e.get("Ckmt"), g.spread), 0.0, 1.0);
    g.size = num(e.get("blur"), g.size);
    g.contour = contourOf(e.get("TrnS"), g.contour);
    g.antiAliased = flag(e.get("AntA"), g.antiAliased);
    g.range = std::clamp(pct(e.get("Inpr"), g.range), 0.01, 1.0);
    g.jitter = std::clamp(pct(e.get("ShdN"), g.jitter), 0.0, 1.0);
}

void bevel(const DValue& e, BevelEffect& b, Context& cx) {
    b.enabled = flag(e.get("enab"), true);
    const std::string style = enumOf(e.get("bvlS"));
    b.style = style == "OtrB" ? BevelStyle::OuterBevel
            : style == "Embs" ? BevelStyle::Emboss
            : style == "PlEb" ? BevelStyle::PillowEmboss
            : style == "strokeEmboss" ? BevelStyle::StrokeEmboss
            : BevelStyle::InnerBevel;
    const std::string tech = enumOf(e.get("bvlT"));
    b.technique = tech == "PrBL" ? BevelTechnique::ChiselHard : tech == "Slmt" ? BevelTechnique::ChiselSoft : BevelTechnique::Smooth;
    b.depth = std::clamp(pct(e.get("srgR"), b.depth), 0.01, 10.0);
    b.direction = enumOf(e.get("bvlD")) == "Out " ? BevelDirection::Down : BevelDirection::Up;
    b.size = num(e.get("blur"), b.size);
    b.soften = num(e.get("Sftn"), b.soften);
    b.useGlobalLight = flag(e.get("uglg"), b.useGlobalLight);
    b.angle = num(e.get("lagl"), b.angle);
    b.altitude = num(e.get("Lald"), b.altitude);
    b.glossContour = contourOf(e.get("TrnS"), b.glossContour);
    b.glossAntiAliased = flag(e.get("antialiasGloss"), b.glossAntiAliased);
    b.highlightMode = blendOf(e.get("hglM"), b.highlightMode);
    b.highlightColor = colorOf(e.get("hglC"), b.highlightColor);
    b.highlightOpacity = pct(e.get("hglO"), b.highlightOpacity);
    b.shadowMode = blendOf(e.get("sdwM"), b.shadowMode);
    b.shadowColor = colorOf(e.get("sdwC"), b.shadowColor);
    b.shadowOpacity = pct(e.get("sdwO"), b.shadowOpacity);
    b.contourEnabled = flag(e.get("useShape"), b.contourEnabled);
    b.contour = contourOf(e.get("MpgS"), b.contour);
    b.contourAntiAliased = flag(e.get("AntA"), b.contourAntiAliased);
    b.contourRange = std::clamp(pct(e.get("Inpr"), b.contourRange), 0.01, 1.0);
    b.textureEnabled = flag(e.get("useTexture"), b.textureEnabled);
    if (b.textureEnabled || e.get("Ptrn"))
        patternFill(e, b.texture, cx);
    b.textureDepth = std::clamp(pct(e.get("textureDepth"), b.textureDepth), -10.0, 10.0);
    b.textureInvert = flag(e.get("InvT"), b.textureInvert);
}

// the effects of a kind: a CC "...Multi" list (the panel's order: the top one first), else
// the single effect -> ours: the bottom one in `main`, the others above it in `more`
template <typename E, typename Read>
void effects(const DValue& root, const char* single, const char* multi, E& main, std::vector<E>& more, Read read) {
    const DValue* m = root.get(multi);
    if (m && m->type == DValue::Type::List && !m->list.empty()) {
        read(m->list.back(), main);
        more.clear();
        for (std::size_t i = m->list.size() - 1; i-- > 0;) {
            more.emplace_back();
            read(m->list[i], more.back());
        }
        return;
    }
    if (const DValue* e = root.get(single))
        read(*e, main);
}

void colorOverlay(const DValue& e, ColorOverlayEffect& c) {
    c.enabled = flag(e.get("enab"), true);
    c.blendMode = blendOf(e.get("Md  "), c.blendMode);
    c.color = colorOf(e.get("Clr "), c.color);
    c.opacity = pct(e.get("Opct"), c.opacity);
}

void gradientOverlay(const DValue& e, GradientOverlayEffect& g) {
    g.enabled = flag(e.get("enab"), true);
    g.blendMode = blendOf(e.get("Md  "), g.blendMode);
    g.opacity = pct(e.get("Opct"), g.opacity);
    gradientFill(e, g.fill);
}

void stroke(const DValue& e, StrokeEffect& k, Context& cx) {
    k.enabled = flag(e.get("enab"), true);
    const std::string pos = enumOf(e.get("Styl"));
    k.position = pos == "InsF" ? StrokePosition::Inside : pos == "CtrF" ? StrokePosition::Center : StrokePosition::Outside;
    const std::string fill = enumOf(e.get("PntT"));
    k.fillType = fill == "GrFl" ? FillType::Gradient : fill == "Ptrn" ? FillType::Pattern : FillType::Color;
    k.blendMode = blendOf(e.get("Md  "), k.blendMode);
    k.opacity = pct(e.get("Opct"), k.opacity);
    k.size = num(e.get("Sz  "), k.size);
    k.color = colorOf(e.get("Clr "), k.color);
    if (k.fillType == FillType::Gradient)
        gradientFill(e, k.gradient);
    if (k.fillType == FillType::Pattern)
        patternFill(e, k.pattern, cx);
}

} // namespace

bool readPsdEffects(const std::uint8_t* data, std::size_t size, const PsdPatterns& patterns, LayerStyle& s, std::vector<std::string>& notes,
                    const std::string& layer) {
    // object effects version (0), descriptor version (16), the descriptor
    if (size < 8 || readBe32(data + 4) != 16)
        return false;
    DValue root;
    if (!DescReader(data + 8, size - 8).descriptor(root))
        return false;
    Context cx{patterns, notes, layer};
    s.enabled = flag(root.get("masterFXSwitch"), true);
    effects(root, "DrSh", "dropShadowMulti", s.dropShadow, s.moreDropShadows, [](const DValue& e, ShadowEffect& x) { shadow(e, x, true); });
    effects(root, "IrSh", "innerShadowMulti", s.innerShadow, s.moreInnerShadows, [](const DValue& e, ShadowEffect& x) { shadow(e, x, false); });
    if (const DValue* e = root.get("OrGl"))
        glow(*e, s.outerGlow, false);
    if (const DValue* e = root.get("IrGl"))
        glow(*e, s.innerGlow, true);
    if (const DValue* e = root.get("ebbl"))
        bevel(*e, s.bevel, cx);
    if (const DValue* e = root.get("ChFX")) {
        SatinEffect& t = s.satin;
        t.enabled = flag(e->get("enab"), true);
        t.blendMode = blendOf(e->get("Md  "), t.blendMode);
        t.color = colorOf(e->get("Clr "), t.color);
        t.opacity = pct(e->get("Opct"), t.opacity);
        t.angle = num(e->get("lagl"), t.angle);
        t.distance = num(e->get("Dstn"), t.distance);
        t.size = num(e->get("blur"), t.size);
        t.contour = contourOf(e->get("MpgS"), t.contour);
        t.antiAliased = flag(e->get("AntA"), t.antiAliased);
        t.invert = flag(e->get("Invr"), t.invert);
    }
    effects(root, "SoFi", "solidFillMulti", s.colorOverlay, s.moreColorOverlays, colorOverlay);
    effects(root, "GrFl", "gradientFillMulti", s.gradientOverlay, s.moreGradientOverlays, gradientOverlay);
    if (const DValue* e = root.get("patternFill")) {
        PatternOverlayEffect& p = s.patternOverlay;
        p.enabled = flag(e->get("enab"), true);
        p.blendMode = blendOf(e->get("Md  "), p.blendMode);
        p.opacity = pct(e->get("Opct"), p.opacity);
        patternFill(*e, p.fill, cx);
    }
    effects(root, "FrFX", "frameFXMulti", s.stroke, s.moreStrokes, [&cx](const DValue& e, StrokeEffect& x) { stroke(e, x, cx); });
    if (cx.missingPattern)
        notes.push_back("psd: layer \"" + layer + "\": a pattern of its effects is not in the file (a built-in one is shown)");
    return true;
}

void readPsdPatterns(const std::uint8_t* data, std::size_t size, PsdPatterns& out) {
    std::size_t pos = 0;
    while (size - pos >= 4) {
        const std::uint32_t len = readBe32(data + pos);
        pos += 4;
        if (len > size - pos)
            return;
        const std::uint8_t* p = data + pos;
        const std::size_t n = len;
        pos += (len + 3) & ~std::size_t{3};
        if (pos > size)
            pos = size;
        // version, image mode, height, width, name, id, (palette), virtual memory array list
        std::size_t q = 0;
        auto need = [&](std::size_t k) { return k <= n - q; };
        if (!need(16))
            continue;
        const std::uint32_t mode = readBe32(p + 4);
        q = 12;
        const std::uint32_t units = readBe32(p + q);
        q += 4;
        if (!need(std::size_t{units} * 2))
            continue;
        PsdPattern pat;
        for (std::uint32_t i = 0; i < units; ++i) { // (ASCII is enough for matching)
            const std::uint32_t c = readBe16(p + q + 2 * i);
            if (c != 0)
                pat.name += c < 0x80 ? static_cast<char>(c) : '?';
        }
        q += std::size_t{units} * 2;
        if (!need(1))
            continue;
        const std::size_t idLen = p[q];
        if (!need(1 + idLen))
            continue;
        pat.id.assign(reinterpret_cast<const char*>(p + q + 1), idLen);
        q += 1 + idLen;
        const std::uint8_t* palette = nullptr;
        if (mode == 2) { // indexed: 256 colors + 4 bytes
            if (!need(772))
                continue;
            palette = p + q;
            q += 772;
        }
        if (!need(8 + 20) || readBe32(p + q) != 3)
            continue;
        const std::uint32_t vlen = readBe32(p + q + 4);
        q += 8;
        if (!need(vlen))
            continue;
        const std::uint8_t* v = p + q;
        const std::uint32_t top = readBe32(v), left = readBe32(v + 4), bottom = readBe32(v + 8), right = readBe32(v + 12);
        const std::uint32_t channels = readBe32(v + 16);
        if (bottom <= top || right <= left || bottom - top > 4096 || right - left > 4096 || channels > 64)
            continue;
        const int w = static_cast<int>(right - left), h = static_cast<int>(bottom - top);
        std::vector<std::vector<std::uint8_t>> planes;
        std::size_t c = 20;
        bool bad = false;
        for (std::uint32_t i = 0; i < channels + 2 && !bad; ++i) {
            if (vlen - c < 4) {
                bad = true;
                break;
            }
            const std::uint32_t written = readBe32(v + c);
            c += 4;
            if (!written) {
                planes.emplace_back();
                continue;
            }
            if (vlen - c < 4) {
                bad = true;
                break;
            }
            const std::uint32_t clen = readBe32(v + c);
            c += 4;
            if (clen == 0) {
                planes.emplace_back();
                continue;
            }
            if (clen < 23 || clen > vlen - c) {
                bad = true;
                break;
            }
            const std::uint8_t* ch = v + c;
            const std::uint32_t depth = readBe32(ch);
            const std::uint8_t compression = ch[22];
            std::vector<std::uint8_t> plane;
            const std::size_t px = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
            if (depth != 8) {
                planes.emplace_back();
            } else if (compression == 0 && clen - 23 >= px) {
                plane.assign(ch + 23, ch + 23 + px);
                planes.push_back(std::move(plane));
            } else if (compression == 1 && clen - 23 >= static_cast<std::size_t>(h) * 2) {
                std::size_t at = 23 + static_cast<std::size_t>(h) * 2;
                for (int y = 0; y < h; ++y) {
                    const std::size_t rl = readBe16(ch + 23 + 2 * static_cast<std::size_t>(y));
                    std::vector<std::uint8_t> row;
                    if (rl > clen - at || !packBitsDecode(ch + at, rl, row, static_cast<std::size_t>(w)) || row.size() < static_cast<std::size_t>(w)) {
                        bad = true;
                        break;
                    }
                    plane.insert(plane.end(), row.begin(), row.begin() + w);
                    at += rl;
                }
                planes.push_back(bad ? std::vector<std::uint8_t>() : std::move(plane));
            } else {
                planes.emplace_back();
            }
            c += clen;
        }
        const std::size_t colors = mode == 3 ? 3 : mode == 1 || mode == 2 ? 1 : 0;
        if (bad || colors == 0 || planes.size() < colors)
            continue;
        bool complete = true;
        for (std::size_t i = 0; i < colors; ++i)
            complete = complete && !planes[i].empty();
        if (!complete)
            continue;
        // transparency: the first written extra channel (the user mask)
        const std::vector<std::uint8_t>* alpha = nullptr;
        for (std::size_t i = colors; i < planes.size(); ++i)
            if (!planes[i].empty()) {
                alpha = &planes[i];
                break;
            }
        auto img = std::make_shared<Image>(w, h);
        for (int y = 0; y < h; ++y) {
            std::uint8_t* row = img->scanLine(y);
            for (int x = 0; x < w; ++x) {
                const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
                std::uint8_t r, g, b;
                if (mode == 3) {
                    r = planes[0][i], g = planes[1][i], b = planes[2][i];
                } else if (mode == 2 && palette) {
                    r = palette[3 * planes[0][i]], g = palette[3 * planes[0][i] + 1], b = palette[3 * planes[0][i] + 2];
                } else {
                    r = g = b = planes[0][i];
                }
                const std::uint32_t a = alpha ? (*alpha)[i] : 255u;
                row[4 * x] = static_cast<std::uint8_t>((b * a + 127) / 255);
                row[4 * x + 1] = static_cast<std::uint8_t>((g * a + 127) / 255);
                row[4 * x + 2] = static_cast<std::uint8_t>((r * a + 127) / 255);
                row[4 * x + 3] = static_cast<std::uint8_t>(a);
            }
        }
        pat.image = std::move(img);
        out.push_back(std::move(pat));
    }
}

// Photoshop's blend keys -> ours (false: no equivalent)
bool psdBlendMode(const std::string& key, BlendMode& mode) {
    static const std::pair<const char*, BlendMode> map[] = {
        {"norm", BlendMode::Normal},      {"pass", BlendMode::Normal},     {"mul ", BlendMode::Multiply},   {"scrn", BlendMode::Screen},
        {"over", BlendMode::Overlay},     {"dark", BlendMode::Darken},     {"lite", BlendMode::Lighten},    {"div ", BlendMode::ColorDodge},
        {"idiv", BlendMode::ColorBurn},   {"hLit", BlendMode::HardLight},  {"sLit", BlendMode::SoftLight},  {"diff", BlendMode::Difference},
        {"smud", BlendMode::Exclusion},   {"hue ", BlendMode::Hue},        {"sat ", BlendMode::Saturation}, {"colr", BlendMode::Color},
        {"lum ", BlendMode::Luminosity},  {"lddg", BlendMode::LinearDodge}, {"lbrn", BlendMode::LinearBurn}, {"fsub", BlendMode::Subtract},
        {"fdiv", BlendMode::Divide}};
    for (const auto& [k, m] : map)
        if (key == k) {
            mode = m;
            return true;
        }
    mode = BlendMode::Normal;
    return false;
}


// ---- the old effects block (lrFX): fixed records per effect (Adobe's PSD specification,
// "Effects Layer") ----
namespace {
struct Legacy {
    const std::uint8_t* p;
    std::size_t n, at = 0;
    bool ok = true;
    bool need(std::size_t k) { return ok = ok && at + k <= n; }
    std::uint32_t u32() { return need(4) ? (at += 4, readBe32(p + at - 4)) : 0; }
    std::uint16_t u16() { return need(2) ? (at += 2, static_cast<std::uint16_t>(readBe16(p + at - 2))) : std::uint16_t{0}; }
    std::uint8_t u8() { return need(1) ? p[at++] : 0; }
    // a number: plain, or 16.16 fixed point (as some writers store it)
    double number() {
        const std::int64_t v = static_cast<std::int32_t>(u32()); // (64 bits: abs of INT32_MIN)
        return std::abs(v) >= 65536 ? static_cast<double>(v) / 65536.0 : static_cast<double>(v);
    }
    // a color: space (0 = RGB, 8 = gray) + four 16-bit components
    Color color(Color fallback) {
        const std::uint16_t space = u16();
        std::uint16_t c[4];
        for (std::uint16_t& x : c)
            x = u16();
        auto b8 = [](std::uint16_t v) { return static_cast<std::uint8_t>(v >> 8); };
        if (space == 0)
            return Color::fromRgb(b8(c[0]), b8(c[1]), b8(c[2]));
        if (space == 8) {
            const std::uint8_t g = static_cast<std::uint8_t>(255 - std::min(255, c[0] * 255 / 10000));
            return Color::fromRgb(g, g, g);
        }
        return fallback;
    }
    BlendMode blend(BlendMode fallback) {
        if (!need(8))
            return fallback;
        const std::string key(reinterpret_cast<const char*>(p + at + 4), 4);
        at += 8;
        BlendMode m;
        return psdBlendMode(key, m) ? m : fallback;
    }
};
} // namespace

bool readPsdLegacyEffects(const std::uint8_t* data, std::size_t size, LayerStyle& s) {
    Legacy r{data, size};
    r.u16(); // version
    const int count = r.u16();
    bool any = false;
    for (int i = 0; i < count && r.ok; ++i) {
        if (!r.need(8) || std::memcmp(data + r.at, "8BIM", 4) != 0)
            return false;
        const std::string key(reinterpret_cast<const char*>(data + r.at + 4), 4);
        r.at += 8;
        const std::uint32_t len = r.u32();
        if (!r.need(len))
            return false;
        Legacy e{data + r.at, len};
        r.at += len;
        const std::uint32_t version = e.u32();
        if (key == "cmnS") {
            s.enabled = e.u8() != 0;
        } else if (key == "dsdw" || key == "isdw") {
            ShadowEffect& sh = key == "dsdw" ? s.dropShadow : s.innerShadow;
            sh.size = e.number();
            sh.spread = std::clamp(e.number() / 100.0, 0.0, 1.0); // (intensity)
            sh.angle = e.number();
            sh.distance = e.number();
            sh.color = e.color(sh.color);
            sh.blendMode = e.blend(sh.blendMode);
            sh.enabled = e.u8() != 0;
            sh.useGlobalLight = e.u8() != 0;
            sh.opacity = e.u8() / 255.0;
            if (version >= 2)
                sh.color = e.color(sh.color); // (the native color, as shown)
            any = any || sh.enabled;
        } else if (key == "oglw" || key == "iglw") {
            GlowEffect& g = key == "oglw" ? s.outerGlow : s.innerGlow;
            g.size = e.number();
            g.spread = std::clamp(e.number() / 100.0, 0.0, 1.0);
            g.color = e.color(g.color);
            g.blendMode = e.blend(g.blendMode);
            g.enabled = e.u8() != 0;
            g.opacity = e.u8() / 255.0;
            if (key == "iglw" && version >= 2)
                g.source = e.u8() != 0 ? GlowSource::Center : GlowSource::Edge; // (invert)
            if (version >= 2)
                g.color = e.color(g.color);
            g.useGradient = false;
            any = any || g.enabled;
        } else if (key == "bevl") {
            BevelEffect& b = s.bevel;
            b.angle = e.number();
            b.depth = std::clamp(e.number() / 5.0, 0.01, 10.0); // (depth in pixels then; about 5 px = 100 %)
            b.size = e.number();
            b.highlightMode = e.blend(b.highlightMode);
            b.shadowMode = e.blend(b.shadowMode);
            b.highlightColor = e.color(b.highlightColor);
            b.shadowColor = e.color(b.shadowColor);
            static const BevelStyle styles[] = {BevelStyle::OuterBevel, BevelStyle::InnerBevel, BevelStyle::Emboss, BevelStyle::PillowEmboss,
                                                BevelStyle::StrokeEmboss};
            const int st = e.u8();
            b.style = st >= 1 && st <= 5 ? styles[st - 1] : b.style;
            b.highlightOpacity = e.u8() / 255.0;
            b.shadowOpacity = e.u8() / 255.0;
            b.enabled = e.u8() != 0;
            b.useGlobalLight = e.u8() != 0;
            b.direction = e.u8() != 0 ? BevelDirection::Down : BevelDirection::Up;
            if (version >= 2) {
                b.highlightColor = e.color(b.highlightColor);
                b.shadowColor = e.color(b.shadowColor);
            }
            any = any || b.enabled;
        } else if (key == "sofi") {
            ColorOverlayEffect& c = s.colorOverlay;
            c.blendMode = e.blend(c.blendMode);
            c.color = e.color(c.color);
            c.opacity = e.u8() / 255.0;
            c.enabled = e.u8() != 0;
            c.color = e.color(c.color);
            any = any || c.enabled;
        }
        // (a record cut short keeps what it had; unknown keys are skipped)
    }
    return r.ok && any;
}

} // namespace lmb::detail
