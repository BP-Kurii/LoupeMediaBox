// Layer styles as JSON: the .lmb manifest's "style" object and the C API's format
// (Python and .NET map their classes onto it). Names follow the C++ fields; enums by name;
// colors "#rrggbbaa"; patterns as {"pattern": index} into a separate list.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <functional>

#include "io/json.h"
#include "lmb/layer_style.h"

namespace lmb {
namespace {

using detail::Json;

std::string colorText(Color c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}

Color colorOf(const Json& j, Color fallback) {
    const std::string& s = j.toString();
    unsigned v[4];
    if (s.size() == 9 && s[0] == '#' && std::sscanf(s.c_str() + 1, "%2x%2x%2x%2x", &v[0], &v[1], &v[2], &v[3]) == 4)
        return Color::fromRgba(static_cast<std::uint8_t>(v[0]), static_cast<std::uint8_t>(v[1]), static_cast<std::uint8_t>(v[2]),
                               static_cast<std::uint8_t>(v[3]));
    if (s.size() == 7 && s[0] == '#' && std::sscanf(s.c_str() + 1, "%2x%2x%2x", &v[0], &v[1], &v[2]) == 3)
        return Color::fromRgb(static_cast<std::uint8_t>(v[0]), static_cast<std::uint8_t>(v[1]), static_cast<std::uint8_t>(v[2]));
    return fallback;
}

template <std::size_t N, typename E>
Json name(const std::array<const char*, N>& names, E v) {
    const auto i = static_cast<std::size_t>(v);
    return Json(i < N ? names[i] : names[0]);
}

template <std::size_t N, typename E>
E named(const std::array<const char*, N>& names, const Json& j, E fallback) {
    for (std::size_t i = 0; i < N; ++i)
        if (j.toString() == names[i])
            return static_cast<E>(i);
    return fallback;
}

// the name of a built-in pattern (the same object), else null
const char* presetName(const Pattern& p) {
    if (p)
        for (const auto& [n, pat] : patternPresets())
            if (pat == p)
                return n.c_str();
    return nullptr;
}

const std::array<const char*, 6> kGradientStyles{"Linear", "Radial", "Angle", "Reflected", "Diamond", "ShapeBurst"};
const std::array<const char*, 2> kTechniques{"Softer", "Precise"};
const std::array<const char*, 2> kSources{"Edge", "Center"};
const std::array<const char*, 3> kPositions{"Outside", "Inside", "Center"};
const std::array<const char*, 3> kFillTypes{"Color", "Gradient", "Pattern"};
const std::array<const char*, 5> kBevelStyles{"InnerBevel", "OuterBevel", "Emboss", "PillowEmboss", "StrokeEmboss"};
const std::array<const char*, 3> kBevelTechniques{"Smooth", "ChiselHard", "ChiselSoft"};
const std::array<const char*, 2> kDirections{"Up", "Down"};

Json blendJson(BlendMode m) { return Json(blendModeName(m)); }
BlendMode blendOf(const Json& j, BlendMode fallback) {
    for (int i = 0; i < kBlendModeCount; ++i)
        if (j.toString() == blendModeName(static_cast<BlendMode>(i)))
            return static_cast<BlendMode>(i);
    return fallback;
}

// ---- writing ----
struct Writer {
    std::vector<Pattern>* patterns;

    static Json contour(const Contour& c) {
        Json a = Json::array();
        for (const PointF& p : c.points) {
            Json q = Json::array();
            q.push(p.x);
            q.push(p.y);
            a.push(std::move(q));
        }
        return a;
    }
    static Json gradient(const Gradient& g) {
        Json a = Json::array();
        for (const GradientStop& s : g.stops) {
            Json o = Json::object();
            o.set("position", s.position);
            o.set("color", colorText(s.color));
            a.push(std::move(o));
        }
        return a;
    }
    static Json gradientFill(const GradientFill& g) {
        Json o = Json::object();
        o.set("gradient", gradient(g.gradient));
        o.set("style", name(kGradientStyles, g.style));
        o.set("angle", g.angle);
        o.set("scale", g.scale);
        o.set("reverse", g.reverse);
        o.set("alignWithLayer", g.alignWithLayer);
        o.set("dither", g.dither);
        o.set("offsetX", g.offsetX);
        o.set("offsetY", g.offsetY);
        return o;
    }
    Json patternFill(const PatternFill& p) const {
        Json o = Json::object();
        if (const char* preset = presetName(p.pattern)) {
            o.set("pattern", preset);
        } else if (p.pattern && patterns) {
            o.set("pattern", static_cast<int>(patterns->size()));
            patterns->push_back(p.pattern);
        } else {
            o.set("pattern", nullptr); // (always there: bindings set it by name)
        }
        o.set("scale", p.scale);
        o.set("linkWithLayer", p.linkWithLayer);
        o.set("offsetX", p.offsetX);
        o.set("offsetY", p.offsetY);
        return o;
    }
    static Json shadow(const ShadowEffect& e, bool drop) {
        Json o = Json::object();
        o.set("enabled", e.enabled);
        o.set("blendMode", blendJson(e.blendMode));
        o.set("color", colorText(e.color));
        o.set("opacity", e.opacity);
        o.set("angle", e.angle);
        o.set("useGlobalLight", e.useGlobalLight);
        o.set("distance", e.distance);
        o.set(drop ? "spread" : "choke", e.spread);
        o.set("size", e.size);
        o.set("contour", contour(e.contour));
        o.set("antiAliased", e.antiAliased);
        o.set("noise", e.noise);
        if (drop)
            o.set("layerKnocksOut", e.layerKnocksOut);
        return o;
    }
    static Json colorOverlay(const ColorOverlayEffect& e) {
        Json b = Json::object();
        b.set("enabled", e.enabled);
        b.set("blendMode", blendJson(e.blendMode));
        b.set("color", colorText(e.color));
        b.set("opacity", e.opacity);
        return b;
    }
    static Json gradientOverlay(const GradientOverlayEffect& e) {
        Json b = Json::object();
        b.set("enabled", e.enabled);
        b.set("blendMode", blendJson(e.blendMode));
        b.set("opacity", e.opacity);
        b.set("fill", gradientFill(e.fill));
        return b;
    }
    Json stroke(const StrokeEffect& e) const {
        Json b = Json::object();
        b.set("enabled", e.enabled);
        b.set("size", e.size);
        b.set("position", name(kPositions, e.position));
        b.set("blendMode", blendJson(e.blendMode));
        b.set("opacity", e.opacity);
        b.set("fillType", name(kFillTypes, e.fillType));
        b.set("color", colorText(e.color));
        b.set("gradient", gradientFill(e.gradient));
        b.set("pattern", patternFill(e.pattern));
        return b;
    }
    static Json glow(const GlowEffect& e, bool inner) {
        Json o = Json::object();
        o.set("enabled", e.enabled);
        o.set("blendMode", blendJson(e.blendMode));
        o.set("opacity", e.opacity);
        o.set("noise", e.noise);
        o.set("useGradient", e.useGradient);
        o.set("color", colorText(e.color));
        o.set("gradient", gradient(e.gradient));
        o.set("technique", name(kTechniques, e.technique));
        if (inner)
            o.set("source", name(kSources, e.source));
        o.set(inner ? "choke" : "spread", e.spread);
        o.set("size", e.size);
        o.set("contour", contour(e.contour));
        o.set("antiAliased", e.antiAliased);
        o.set("range", e.range);
        o.set("jitter", e.jitter);
        return o;
    }
};

// ---- reading ----
struct Reader {
    const std::vector<Pattern>& patterns;

    static double num(const Json& o, const char* k, double v) { return o[k].toNumber(v); }
    static bool flag(const Json& o, const char* k, bool v) { return o[k].toBool(v); }
    static Color col(const Json& o, const char* k, Color v) { return colorOf(o[k], v); }

    static void contour(const Json& j, Contour& c) {
        if (j.isString()) { // a preset by name (unknown: unchanged)
            for (const auto& [n, preset] : contourPresets())
                if (n == j.toString())
                    c = preset;
            return;
        }
        if (!j.isArray())
            return;
        c.points.clear();
        for (const Json& p : j.items())
            if (p.isArray() && p.size() == 2)
                c.points.push_back({p[0].toNumber(), p[1].toNumber()});
        if (c.points.empty())
            c = Contour::linear();
    }
    static void gradient(const Json& j, Gradient& g) {
        if (j.isString()) { // a preset by name (unknown: unchanged)
            for (const auto& [n, preset] : gradientPresets())
                if (n == j.toString())
                    g = preset;
            return;
        }
        if (!j.isArray())
            return;
        g.stops.clear();
        for (const Json& s : j.items())
            g.stops.push_back({s["position"].toNumber(0.0), colorOf(s["color"], Color::fromRgb(0, 0, 0))});
    }
    static void gradientFill(const Json& o, GradientFill& g) {
        if (!o.isObject())
            return;
        gradient(o["gradient"], g.gradient);
        g.style = named(kGradientStyles, o["style"], g.style);
        g.angle = num(o, "angle", g.angle);
        g.scale = num(o, "scale", g.scale);
        g.reverse = flag(o, "reverse", g.reverse);
        g.alignWithLayer = flag(o, "alignWithLayer", g.alignWithLayer);
        g.dither = flag(o, "dither", g.dither);
        g.offsetX = num(o, "offsetX", g.offsetX);
        g.offsetY = num(o, "offsetY", g.offsetY);
    }
    void patternFill(const Json& o, PatternFill& p) const {
        if (!o.isObject())
            return;
        if (o["pattern"].isNumber()) {
            const int i = o["pattern"].toInt(-1);
            p.pattern = i >= 0 && static_cast<std::size_t>(i) < patterns.size() ? patterns[static_cast<std::size_t>(i)] : nullptr;
        } else if (o["pattern"].isString()) { // a preset by name (unknown: none)
            p.pattern = nullptr;
            for (const auto& [n, pat] : patternPresets())
                if (n == o["pattern"].toString())
                    p.pattern = pat;
        } else if (o.has("pattern")) { // null: none
            p.pattern = nullptr;
        }
        p.scale = num(o, "scale", p.scale);
        p.linkWithLayer = flag(o, "linkWithLayer", p.linkWithLayer);
        p.offsetX = num(o, "offsetX", p.offsetX);
        p.offsetY = num(o, "offsetY", p.offsetY);
    }
    static void shadow(const Json& o, ShadowEffect& e, bool drop) {
        if (!o.isObject())
            return;
        e.enabled = flag(o, "enabled", e.enabled);
        e.blendMode = blendOf(o["blendMode"], e.blendMode);
        e.color = col(o, "color", e.color);
        e.opacity = num(o, "opacity", e.opacity);
        e.angle = num(o, "angle", e.angle);
        e.useGlobalLight = flag(o, "useGlobalLight", e.useGlobalLight);
        e.distance = num(o, "distance", e.distance);
        e.spread = num(o, drop ? "spread" : "choke", e.spread);
        e.size = num(o, "size", e.size);
        contour(o["contour"], e.contour);
        e.antiAliased = flag(o, "antiAliased", e.antiAliased);
        e.noise = num(o, "noise", e.noise);
        if (drop)
            e.layerKnocksOut = flag(o, "layerKnocksOut", e.layerKnocksOut);
    }
    static void colorOverlay(const Json& b, ColorOverlayEffect& e) {
        if (!b.isObject())
            return;
        e.enabled = flag(b, "enabled", e.enabled);
        e.blendMode = blendOf(b["blendMode"], e.blendMode);
        e.color = col(b, "color", e.color);
        e.opacity = num(b, "opacity", e.opacity);
    }
    static void gradientOverlay(const Json& b, GradientOverlayEffect& e) {
        if (!b.isObject())
            return;
        e.enabled = flag(b, "enabled", e.enabled);
        e.blendMode = blendOf(b["blendMode"], e.blendMode);
        e.opacity = num(b, "opacity", e.opacity);
        gradientFill(b["fill"], e.fill);
    }
    void stroke(const Json& b, StrokeEffect& e) const {
        if (!b.isObject())
            return;
        e.enabled = flag(b, "enabled", e.enabled);
        e.size = num(b, "size", e.size);
        e.position = named(kPositions, b["position"], e.position);
        e.blendMode = blendOf(b["blendMode"], e.blendMode);
        e.opacity = num(b, "opacity", e.opacity);
        e.fillType = named(kFillTypes, b["fillType"], e.fillType);
        e.color = col(b, "color", e.color);
        gradientFill(b["gradient"], e.gradient);
        patternFill(b["pattern"], e.pattern);
    }
    static void glow(const Json& o, GlowEffect& e, bool inner) {
        if (!o.isObject())
            return;
        e.enabled = flag(o, "enabled", e.enabled);
        e.blendMode = blendOf(o["blendMode"], e.blendMode);
        e.opacity = num(o, "opacity", e.opacity);
        e.noise = num(o, "noise", e.noise);
        e.useGradient = flag(o, "useGradient", e.useGradient);
        e.color = col(o, "color", e.color);
        gradient(o["gradient"], e.gradient);
        e.technique = named(kTechniques, o["technique"], e.technique);
        if (inner)
            e.source = named(kSources, o["source"], e.source);
        e.spread = num(o, inner ? "choke" : "spread", e.spread);
        e.size = num(o, "size", e.size);
        contour(o["contour"], e.contour);
        e.antiAliased = flag(o, "antiAliased", e.antiAliased);
        e.range = num(o, "range", e.range);
        e.jitter = num(o, "jitter", e.jitter);
    }
};

} // namespace

std::string layerStyleToJson(const LayerStyle& s, std::vector<Pattern>* patterns) {
    const Writer w{patterns};
    Json o = Json::object();
    o.set("enabled", s.enabled);
    o.set("fillOpacity", s.fillOpacity);
    o.set("layerMaskHidesEffects", s.layerMaskHidesEffects);
    o.set("dropShadow", Writer::shadow(s.dropShadow, true));
    o.set("innerShadow", Writer::shadow(s.innerShadow, false));
    o.set("outerGlow", Writer::glow(s.outerGlow, false));
    o.set("innerGlow", Writer::glow(s.innerGlow, true));
    {
        const BevelEffect& e = s.bevel;
        Json b = Json::object();
        b.set("enabled", e.enabled);
        b.set("style", name(kBevelStyles, e.style));
        b.set("technique", name(kBevelTechniques, e.technique));
        b.set("depth", e.depth);
        b.set("direction", name(kDirections, e.direction));
        b.set("size", e.size);
        b.set("soften", e.soften);
        b.set("angle", e.angle);
        b.set("altitude", e.altitude);
        b.set("useGlobalLight", e.useGlobalLight);
        b.set("glossContour", Writer::contour(e.glossContour));
        b.set("glossAntiAliased", e.glossAntiAliased);
        b.set("highlightMode", blendJson(e.highlightMode));
        b.set("highlightColor", colorText(e.highlightColor));
        b.set("highlightOpacity", e.highlightOpacity);
        b.set("shadowMode", blendJson(e.shadowMode));
        b.set("shadowColor", colorText(e.shadowColor));
        b.set("shadowOpacity", e.shadowOpacity);
        b.set("contourEnabled", e.contourEnabled);
        b.set("contour", Writer::contour(e.contour));
        b.set("contourAntiAliased", e.contourAntiAliased);
        b.set("contourRange", e.contourRange);
        b.set("textureEnabled", e.textureEnabled);
        b.set("texture", w.patternFill(e.texture));
        b.set("textureDepth", e.textureDepth);
        b.set("textureInvert", e.textureInvert);
        o.set("bevel", std::move(b));
    }
    {
        const SatinEffect& e = s.satin;
        Json b = Json::object();
        b.set("enabled", e.enabled);
        b.set("blendMode", blendJson(e.blendMode));
        b.set("color", colorText(e.color));
        b.set("opacity", e.opacity);
        b.set("angle", e.angle);
        b.set("distance", e.distance);
        b.set("size", e.size);
        b.set("contour", Writer::contour(e.contour));
        b.set("antiAliased", e.antiAliased);
        b.set("invert", e.invert);
        o.set("satin", std::move(b));
    }
    o.set("colorOverlay", Writer::colorOverlay(s.colorOverlay));
    o.set("gradientOverlay", Writer::gradientOverlay(s.gradientOverlay));
    {
        Json b = Json::object();
        b.set("enabled", s.patternOverlay.enabled);
        b.set("blendMode", blendJson(s.patternOverlay.blendMode));
        b.set("opacity", s.patternOverlay.opacity);
        b.set("fill", w.patternFill(s.patternOverlay.fill));
        o.set("patternOverlay", std::move(b));
    }
    o.set("stroke", w.stroke(s.stroke));
    // more of a kind
    auto list = [&o](const char* key, const auto& items, auto&& one) {
        Json a = Json::array();
        for (const auto& e : items)
            a.push(one(e));
        o.set(key, std::move(a));
    };
    list("moreDropShadows", s.moreDropShadows, [](const ShadowEffect& e) { return Writer::shadow(e, true); });
    list("moreInnerShadows", s.moreInnerShadows, [](const ShadowEffect& e) { return Writer::shadow(e, false); });
    list("moreColorOverlays", s.moreColorOverlays, [](const ColorOverlayEffect& e) { return Writer::colorOverlay(e); });
    list("moreGradientOverlays", s.moreGradientOverlays, [](const GradientOverlayEffect& e) { return Writer::gradientOverlay(e); });
    list("moreStrokes", s.moreStrokes, [&w](const StrokeEffect& e) { return w.stroke(e); });
    return o.dump(-1);
}

bool layerStyleFromJson(const std::string& text, LayerStyle& s, const std::vector<Pattern>& patterns, std::string* error) {
    Json o;
    std::string err;
    if (!Json::parse(text, o, err) || !o.isObject()) {
        if (error)
            *error = err.empty() ? "the style is not a JSON object" : err;
        return false;
    }
    const Reader r{patterns};
    s.enabled = Reader::flag(o, "enabled", s.enabled);
    s.fillOpacity = Reader::num(o, "fillOpacity", s.fillOpacity);
    s.layerMaskHidesEffects = Reader::flag(o, "layerMaskHidesEffects", s.layerMaskHidesEffects);
    Reader::shadow(o["dropShadow"], s.dropShadow, true);
    Reader::shadow(o["innerShadow"], s.innerShadow, false);
    Reader::glow(o["outerGlow"], s.outerGlow, false);
    Reader::glow(o["innerGlow"], s.innerGlow, true);
    if (const Json& b = o["bevel"]; b.isObject()) {
        BevelEffect& e = s.bevel;
        e.enabled = Reader::flag(b, "enabled", e.enabled);
        e.style = named(kBevelStyles, b["style"], e.style);
        e.technique = named(kBevelTechniques, b["technique"], e.technique);
        e.depth = Reader::num(b, "depth", e.depth);
        e.direction = named(kDirections, b["direction"], e.direction);
        e.size = Reader::num(b, "size", e.size);
        e.soften = Reader::num(b, "soften", e.soften);
        e.angle = Reader::num(b, "angle", e.angle);
        e.altitude = Reader::num(b, "altitude", e.altitude);
        e.useGlobalLight = Reader::flag(b, "useGlobalLight", e.useGlobalLight);
        Reader::contour(b["glossContour"], e.glossContour);
        e.glossAntiAliased = Reader::flag(b, "glossAntiAliased", e.glossAntiAliased);
        e.highlightMode = blendOf(b["highlightMode"], e.highlightMode);
        e.highlightColor = Reader::col(b, "highlightColor", e.highlightColor);
        e.highlightOpacity = Reader::num(b, "highlightOpacity", e.highlightOpacity);
        e.shadowMode = blendOf(b["shadowMode"], e.shadowMode);
        e.shadowColor = Reader::col(b, "shadowColor", e.shadowColor);
        e.shadowOpacity = Reader::num(b, "shadowOpacity", e.shadowOpacity);
        e.contourEnabled = Reader::flag(b, "contourEnabled", e.contourEnabled);
        Reader::contour(b["contour"], e.contour);
        e.contourAntiAliased = Reader::flag(b, "contourAntiAliased", e.contourAntiAliased);
        e.contourRange = Reader::num(b, "contourRange", e.contourRange);
        e.textureEnabled = Reader::flag(b, "textureEnabled", e.textureEnabled);
        r.patternFill(b["texture"], e.texture);
        e.textureDepth = Reader::num(b, "textureDepth", e.textureDepth);
        e.textureInvert = Reader::flag(b, "textureInvert", e.textureInvert);
    }
    if (const Json& b = o["satin"]; b.isObject()) {
        SatinEffect& e = s.satin;
        e.enabled = Reader::flag(b, "enabled", e.enabled);
        e.blendMode = blendOf(b["blendMode"], e.blendMode);
        e.color = Reader::col(b, "color", e.color);
        e.opacity = Reader::num(b, "opacity", e.opacity);
        e.angle = Reader::num(b, "angle", e.angle);
        e.distance = Reader::num(b, "distance", e.distance);
        e.size = Reader::num(b, "size", e.size);
        Reader::contour(b["contour"], e.contour);
        e.antiAliased = Reader::flag(b, "antiAliased", e.antiAliased);
        e.invert = Reader::flag(b, "invert", e.invert);
    }
    Reader::colorOverlay(o["colorOverlay"], s.colorOverlay);
    Reader::gradientOverlay(o["gradientOverlay"], s.gradientOverlay);
    if (const Json& b = o["patternOverlay"]; b.isObject()) {
        s.patternOverlay.enabled = Reader::flag(b, "enabled", s.patternOverlay.enabled);
        s.patternOverlay.blendMode = blendOf(b["blendMode"], s.patternOverlay.blendMode);
        s.patternOverlay.opacity = Reader::num(b, "opacity", s.patternOverlay.opacity);
        r.patternFill(b["fill"], s.patternOverlay.fill);
    }
    r.stroke(o["stroke"], s.stroke);
    // more of a kind: an array replaces the list (each item from the kind's defaults, then its
    // fields); missing: the list stays
    auto list = [&o](const char* key, auto& items, auto&& one) {
        const Json& a = o[key];
        if (!a.isArray())
            return;
        items.clear();
        for (std::size_t i = 0; i < a.size(); ++i) {
            items.emplace_back();
            one(a[i], items.back());
        }
    };
    list("moreDropShadows", s.moreDropShadows, [](const Json& j, ShadowEffect& e) { Reader::shadow(j, e, true); });
    list("moreInnerShadows", s.moreInnerShadows, [](const Json& j, ShadowEffect& e) {
        e.layerKnocksOut = false; // (an inner shadow's default)
        Reader::shadow(j, e, false);
    });
    list("moreColorOverlays", s.moreColorOverlays, [](const Json& j, ColorOverlayEffect& e) { Reader::colorOverlay(j, e); });
    list("moreGradientOverlays", s.moreGradientOverlays, [](const Json& j, GradientOverlayEffect& e) { Reader::gradientOverlay(j, e); });
    list("moreStrokes", s.moreStrokes, [&r](const Json& j, StrokeEffect& e) { r.stroke(j, e); });
    return true;
}


// ---- the schema for host dialogs (generic forms) ----

namespace {

struct FieldDef {
    const char* key;   // a path in the effect's JSON object ("fill.style")
    const char* type;  // bool, number, color, enum, contour, gradient, pattern
    const char* label; // English, Photoshop's wording
    double min = 0, max = 0, step = 0;
    std::vector<const char*> options = {};
};

std::vector<const char*> blendNames() {
    std::vector<const char*> v;
    for (int i = 0; i < kBlendModeCount; ++i)
        v.push_back(blendModeName(static_cast<BlendMode>(i)));
    return v;
}

} // namespace

std::vector<LayerStyleSection> layerStyleSchema() {
    const std::vector<const char*> blends = blendNames();
    std::vector<const char*> patternNames;
    for (const auto& [n, p] : patternPresets())
        patternNames.push_back(n.c_str());
    auto pattern = [&](const char* key, const char* label = "Pattern") { return FieldDef{key, "pattern", label, 0, 0, 0, patternNames}; };
    auto op = [](const char* key = "opacity") { return FieldDef{key, "number", "Opacity", 0, 1, 0.01}; };
    auto angle = [](const char* key = "angle") { return FieldDef{key, "number", "Angle", -180, 180, 1}; };
    auto px = [](const char* key, const char* label, double max = 250) { return FieldDef{key, "number", label, 0, max, 1}; };
    auto pct = [](const char* key, const char* label) { return FieldDef{key, "number", label, 0, 1, 0.01}; };
    const FieldDef on{"enabled", "bool", "On"};
    auto shadow = [&](bool drop) {
        std::vector<FieldDef> f{on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, {"color", "color", "Color"}, op(), angle(),
                                {"useGlobalLight", "bool", "Use Global Light"}, px("distance", "Distance", 30000), pct(drop ? "spread" : "choke", drop ? "Spread" : "Choke"),
                                px("size", "Size"), {"contour", "contour", "Contour"}, {"antiAliased", "bool", "Anti-aliased"}, pct("noise", "Noise")};
        if (drop)
            f.push_back({"layerKnocksOut", "bool", "Layer Knocks Out Drop Shadow"});
        return f;
    };
    auto glow = [&](bool inner) {
        std::vector<FieldDef> f{on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, op(), pct("noise", "Noise"), {"useGradient", "bool", "Use Gradient"},
                                {"color", "color", "Color"}, {"gradient", "gradient", "Gradient"}, {"technique", "enum", "Technique", 0, 0, 0, {"Softer", "Precise"}}};
        if (inner)
            f.push_back({"source", "enum", "Source", 0, 0, 0, {"Edge", "Center"}});
        f.push_back(pct(inner ? "choke" : "spread", inner ? "Choke" : "Spread"));
        f.push_back(px("size", "Size"));
        f.push_back({"contour", "contour", "Contour"});
        f.push_back({"antiAliased", "bool", "Anti-aliased"});
        f.push_back(pct("range", "Range"));
        f.push_back(pct("jitter", "Jitter"));
        return f;
    };
    const std::vector<const char*> gradientStyles{"Linear", "Radial", "Angle", "Reflected", "Diamond", "ShapeBurst"};
    struct Section {
        const char* key;
        const char* label;
        std::vector<FieldDef> fields;
        const char* more = "";
    };
    const std::vector<Section> sections{
        {"dropShadow", "Drop Shadow", shadow(true), "moreDropShadows"},
        {"innerShadow", "Inner Shadow", shadow(false), "moreInnerShadows"},
        {"outerGlow", "Outer Glow", glow(false)},
        {"innerGlow", "Inner Glow", glow(true)},
        {"bevel", "Bevel & Emboss",
         {on, {"style", "enum", "Style", 0, 0, 0, {"InnerBevel", "OuterBevel", "Emboss", "PillowEmboss", "StrokeEmboss"}},
          {"technique", "enum", "Technique", 0, 0, 0, {"Smooth", "ChiselHard", "ChiselSoft"}}, {"depth", "number", "Depth", 0.01, 10, 0.01},
          {"direction", "enum", "Direction", 0, 0, 0, {"Up", "Down"}}, px("size", "Size"), px("soften", "Soften", 16), angle(),
          {"altitude", "number", "Altitude", 0, 90, 1}, {"useGlobalLight", "bool", "Use Global Light"}, {"glossContour", "contour", "Gloss Contour"},
          {"highlightMode", "enum", "Highlight Mode", 0, 0, 0, blends}, {"highlightColor", "color", "Highlight Color"}, op("highlightOpacity"),
          {"shadowMode", "enum", "Shadow Mode", 0, 0, 0, blends}, {"shadowColor", "color", "Shadow Color"}, op("shadowOpacity"),
          {"contourEnabled", "bool", "Contour"}, {"contour", "contour", "Contour Shape"}, pct("contourRange", "Contour Range"),
          {"textureEnabled", "bool", "Texture"}, pattern("texture.pattern", "Texture Pattern"), {"texture.scale", "number", "Texture Scale", 0.01, 10, 0.01},
          {"textureDepth", "number", "Texture Depth", -10, 10, 0.1}, {"textureInvert", "bool", "Invert Texture"}, {"texture.linkWithLayer", "bool", "Link Texture with Layer"}}},
        {"satin", "Satin",
         {on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, {"color", "color", "Color"}, op(), angle(), px("distance", "Distance"), px("size", "Size"),
          {"contour", "contour", "Contour"}, {"antiAliased", "bool", "Anti-aliased"}, {"invert", "bool", "Invert"}}},
        {"colorOverlay", "Color Overlay", {on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, {"color", "color", "Color"}, op()}, "moreColorOverlays"},
        {"gradientOverlay", "Gradient Overlay",
         {on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, op(), {"fill.gradient", "gradient", "Gradient"},
          {"fill.style", "enum", "Style", 0, 0, 0, gradientStyles}, angle("fill.angle"), {"fill.scale", "number", "Scale", 0.1, 1.5, 0.01},
          {"fill.reverse", "bool", "Reverse"}, {"fill.alignWithLayer", "bool", "Align with Layer"}, {"fill.dither", "bool", "Dither"}},
         "moreGradientOverlays"},
        {"patternOverlay", "Pattern Overlay",
         {on, {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, op(), pattern("fill.pattern"), {"fill.scale", "number", "Scale", 0.01, 10, 0.01},
          {"fill.linkWithLayer", "bool", "Link with Layer"}}},
        {"stroke", "Stroke",
         {on, px("size", "Size"), {"position", "enum", "Position", 0, 0, 0, {"Outside", "Inside", "Center"}},
          {"blendMode", "enum", "Blend Mode", 0, 0, 0, blends}, op(), {"fillType", "enum", "Fill Type", 0, 0, 0, {"Color", "Gradient", "Pattern"}},
          {"color", "color", "Color"}, {"gradient.gradient", "gradient", "Gradient"}, {"gradient.style", "enum", "Gradient Style", 0, 0, 0, gradientStyles},
          angle("gradient.angle"), pattern("pattern.pattern"), {"pattern.scale", "number", "Pattern Scale", 0.01, 10, 0.01}},
         "moreStrokes"},
    };
    auto out = [](const FieldDef& f) {
        LayerStyleField o{f.key, f.type, f.label, f.min, f.max, f.step, {}, {}};
        for (const char* opt : f.options)
            o.options.emplace_back(opt);
        return o;
    };
    std::vector<LayerStyleSection> result;
    LayerStyleSection general{"", "Blending Options", "", {}, {}};
    for (const FieldDef& f : {FieldDef{"enabled", "bool", "Effects On"}, pct("fillOpacity", "Fill Opacity"),
                              FieldDef{"layerMaskHidesEffects", "bool", "Layer Mask Hides Effects"}})
        general.fields.push_back(out(f));
    result.push_back(std::move(general));
    for (const Section& sec : sections) {
        LayerStyleSection o{sec.key, sec.label, sec.more, {}, {}};
        for (const FieldDef& f : sec.fields)
            o.fields.push_back(out(f));
        result.push_back(std::move(o));
    }
    return result;
}

std::vector<std::pair<std::string, Contour>> contourPresets() {
    return {{"Linear", Contour::linear()},       {"Cone", Contour::cone()},         {"Cone - Inverted", Contour::coneInverted()},
            {"Cove - Deep", Contour::cove()},    {"Gaussian", Contour::gaussian()}, {"Half Round", Contour::halfRound()},
            {"Ring", Contour::ring()},           {"Ring - Double", Contour::ringDouble()}, {"Rolling Slope", Contour::rollingSlope()},
            {"Sawtooth", Contour::sawtooth()}};
}

std::vector<std::pair<std::string, Gradient>> gradientPresets() {
    return {{"Black, White", Gradient::between(Color::fromRgb(0, 0, 0), Color::fromRgb(255, 255, 255))},
            {"White, Transparent", Gradient::between(Color::fromRgb(255, 255, 255), Color::fromRgba(255, 255, 255, 0))},
            {"Black, Transparent", Gradient::between(Color::fromRgb(0, 0, 0), Color::fromRgba(0, 0, 0, 0))},
            {"Yellow Glow", Gradient::between(Color::fromRgb(255, 255, 190), Color::fromRgba(255, 255, 190, 0))},
            {"Spectrum", Gradient{{{0.0, Color::fromRgb(255, 0, 0)}, {0.17, Color::fromRgb(255, 255, 0)}, {0.33, Color::fromRgb(0, 255, 0)},
                                   {0.5, Color::fromRgb(0, 255, 255)}, {0.67, Color::fromRgb(0, 0, 255)}, {0.83, Color::fromRgb(255, 0, 255)},
                                   {1.0, Color::fromRgb(255, 0, 0)}}}},
            {"Copper", Gradient{{{0.0, Color::fromRgb(151, 70, 26)}, {0.3, Color::fromRgb(251, 216, 197)}, {0.6, Color::fromRgb(108, 46, 22)},
                                 {1.0, Color::fromRgb(239, 219, 205)}}}}};
}

namespace {
// an opaque gray tile from f(x, y) -> 0..1
Pattern grayTile(int w, int h, const std::function<double(int, int)>& f) {
    auto img = std::make_shared<Image>(w, h);
    for (int y = 0; y < h; ++y) {
        std::uint8_t* row = img->scanLine(y);
        for (int x = 0; x < w; ++x) {
            const auto g = static_cast<std::uint8_t>(std::lround(std::clamp(f(x, y), 0.0, 1.0) * 255.0));
            row[x * 4] = row[x * 4 + 1] = row[x * 4 + 2] = g;
            row[x * 4 + 3] = 255;
        }
    }
    return img;
}
// 0..1 from a lattice point (wrapped by the caller)
double hash01(int x, int y, int seed) {
    auto v = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(seed) * 2246822519u;
    v = (v ^ (v >> 13)) * 1274126177u;
    return static_cast<double>((v ^ (v >> 16)) & 0xffffu) / 65535.0;
}
// seamless value noise of period `size` (cells of `cell` pixels), smoothstep between lattice points
double valueNoise(int x, int y, int size, int cell, int seed) {
    const int n = size / cell;
    const double fx = static_cast<double>(x) / cell, fy = static_cast<double>(y) / cell;
    const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
    const double tx = fx - x0, ty = fy - y0;
    const double sx = tx * tx * (3 - 2 * tx), sy = ty * ty * (3 - 2 * ty);
    auto at = [&](int i, int j) { return hash01(i % n, j % n, seed); };
    const double a = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * sx;
    const double b = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * sx;
    return a + (b - a) * sy;
}
// coverage of a band |d| < half (1 px soft edge)
double band(double d, double half) { return std::clamp(half + 0.5 - std::abs(d), 0.0, 1.0); }
} // namespace

const std::vector<std::pair<std::string, Pattern>>& patternPresets() {
    static const std::vector<std::pair<std::string, Pattern>> presets = [] {
        std::vector<std::pair<std::string, Pattern>> v;
        v.emplace_back("Checkerboard", grayTile(16, 16, [](int x, int y) { return ((x / 8) + (y / 8)) % 2 ? 0.45 : 0.8; }));
        v.emplace_back("Stripes", grayTile(8, 8, [](int x, int) { return x < 4 ? 0.8 : 0.4; }));
        v.emplace_back("Diagonal Lines", grayTile(12, 12, [](int x, int y) {
            const double d = std::fmod(x + y + 12.0, 12.0); // distance along the diagonal grid, 0..12
            return 0.85 - 0.5 * band(std::min(d, 12.0 - d) / std::sqrt(2.0), 1.2);
        }));
        v.emplace_back("Dots", grayTile(12, 12, [](int x, int y) {
            const double dx = x + 0.5 - 6.0, dy = y + 0.5 - 6.0;
            return 0.85 - 0.55 * std::clamp(3.5 - std::sqrt(dx * dx + dy * dy), 0.0, 1.0);
        }));
        v.emplace_back("Grid", grayTile(16, 16, [](int x, int y) { return x == 0 || y == 0 ? 0.35 : 0.85; }));
        v.emplace_back("Bricks", grayTile(32, 16, [](int x, int y) {
            const int shift = y < 8 ? 0 : 16;
            const bool mortar = y % 8 == 7 || (x + shift) % 32 == 31;
            return mortar ? 0.85 : 0.5 + 0.08 * hash01((x + shift) / 32 % 2, y / 8, 7);
        }));
        v.emplace_back("Noise", grayTile(64, 64, [](int x, int y) { return 0.35 + 0.4 * hash01(x, y, 1); }));
        v.emplace_back("Clouds", grayTile(128, 128, [](int x, int y) {
            double sum = 0, amp = 0.5;
            for (int cell = 32; cell >= 4; cell /= 2, amp *= 0.5)
                sum += amp * valueNoise(x, y, 128, cell, cell);
            return 0.1 + sum * 1.05;
        }));
        v.emplace_back("Weave", grayTile(16, 16, [](int x, int y) {
            // threads 8 px wide, over and under in turn; a shade across each thread
            const bool across = ((x / 8) + (y / 8)) % 2 == 0;
            const int t = across ? y % 8 : x % 8;
            return 0.45 + 0.4 * std::sin((t + 0.5) / 8.0 * 3.14159265358979);
        }));
        return v;
    }();
    return presets;
}

Pattern defaultPattern() { return patternPresets().front().second; }

std::string layerStyleSchemaJson() {
    Json root = Json::object();
    Json secs = Json::array();
    for (const LayerStyleSection& sec : layerStyleSchema()) {
        Json o = Json::object();
        o.set("key", sec.key);
        o.set("label", sec.label);
        o.set("more", sec.more);
        Json fields = Json::array();
        for (const LayerStyleField& f : sec.fields) {
            Json fo = Json::object();
            fo.set("key", f.key);
            fo.set("type", f.type);
            fo.set("label", f.label);
            if (f.type == "number") {
                fo.set("min", f.min);
                fo.set("max", f.max);
                fo.set("step", f.step);
            }
            if (!f.options.empty()) {
                Json a = Json::array();
                for (const std::string& opt : f.options)
                    a.push(opt);
                fo.set("options", std::move(a));
            }
            fields.push(std::move(fo));
        }
        o.set("fields", std::move(fields));
        secs.push(std::move(o));
    }
    root.set("sections", std::move(secs));
    Json contours = Json::object();
    for (const auto& [name, c] : contourPresets())
        contours.set(name, Writer::contour(c));
    root.set("contours", std::move(contours));
    Json gradients = Json::object();
    for (const auto& [name, g] : gradientPresets())
        gradients.set(name, Writer::gradient(g));
    root.set("gradients", std::move(gradients));
    return root.dump(-1);
}


// ---- values by path ----

namespace {
// the JSON node at `path` (dots), or null
const Json* nodeAt(const Json& root, const std::string& path) {
    const Json* cur = &root;
    std::size_t start = 0;
    while (cur && start <= path.size()) {
        const std::size_t dot = std::min(path.find('.', start), path.size());
        const std::string part = path.substr(start, dot - start);
        if (cur->isArray()) { // an index ("moreDropShadows.0.size")
            char* end = nullptr;
            const unsigned long i = std::strtoul(part.c_str(), &end, 10);
            cur = !part.empty() && *end == 0 && i < cur->size() ? &(*cur)[i] : nullptr;
        } else {
            cur = cur->isObject() ? cur->find(part) : nullptr;
        }
        start = dot + 1;
    }
    return cur;
}
bool setAt(Json& root, const std::string& path, Json value) {
    const std::size_t dot = path.find('.');
    if (dot == std::string::npos) {
        if (!root.isObject() || !root.has(path))
            return false;
        root.set(path, std::move(value));
        return true;
    }
    const std::string head = path.substr(0, dot), rest = path.substr(dot + 1);
    const Json* child = root.isObject() ? root.find(head) : nullptr;
    if (!child)
        return false;
    if (child->isArray()) { // "moreDropShadows.0.size": the item's field
        const std::size_t dot2 = std::min(rest.find('.'), rest.size());
        char* end = nullptr;
        const std::string index = rest.substr(0, dot2);
        const unsigned long i = std::strtoul(index.c_str(), &end, 10);
        if (index.empty() || *end != 0 || i >= child->size() || dot2 == rest.size())
            return false;
        Json item = (*child)[i];
        if (!setAt(item, rest.substr(dot2 + 1), std::move(value)))
            return false;
        Json a = Json::array();
        for (std::size_t k = 0; k < child->size(); ++k)
            a.push(k == i ? item : (*child)[k]);
        root.set(head, std::move(a));
        return true;
    }
    if (!child->isObject())
        return false;
    Json copy = *child;
    if (!setAt(copy, rest, std::move(value)))
        return false;
    root.set(head, std::move(copy));
    return true;
}
} // namespace

std::string layerStyleValue(const LayerStyle& style, const std::string& path) {
    std::vector<Pattern> patterns;
    Json root;
    std::string err;
    if (!Json::parse(layerStyleToJson(style, &patterns), root, err))
        return {};
    const Json* n = nodeAt(root, path);
    return n ? n->dump(-1) : std::string();
}

bool setLayerStyleValue(LayerStyle& style, const std::string& path, const std::string& jsonValue) {
    std::vector<Pattern> patterns;
    Json root, value;
    std::string err;
    if (!Json::parse(layerStyleToJson(style, &patterns), root, err) || !Json::parse(jsonValue, value, err))
        return false;
    if (!setAt(root, path, std::move(value)))
        return false;
    return layerStyleFromJson(root.dump(-1), style, patterns);
}
namespace {
template <typename S>
auto* patternFillAt(S& style, const std::string& path) {
    if (path == "patternOverlay.fill.pattern")
        return &style.patternOverlay.fill;
    if (path == "stroke.pattern.pattern")
        return &style.stroke.pattern;
    if (path == "bevel.texture.pattern")
        return &style.bevel.texture;
    const std::string prefix = "moreStrokes.", suffix = ".pattern.pattern";
    if (path.size() > prefix.size() + suffix.size() && path.compare(0, prefix.size(), prefix) == 0 &&
        path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0) {
        const std::string index = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
        char* end = nullptr;
        const unsigned long i = std::strtoul(index.c_str(), &end, 10);
        if (!index.empty() && *end == 0 && i < style.moreStrokes.size())
            return &style.moreStrokes[i].pattern;
    }
    return static_cast<decltype(&style.bevel.texture)>(nullptr);
}
} // namespace

Pattern layerStylePattern(const LayerStyle& style, const std::string& path) {
    const PatternFill* f = patternFillAt(style, path);
    return f ? f->pattern : nullptr;
}

bool setLayerStylePattern(LayerStyle& style, const std::string& path, Pattern pattern) {
    PatternFill* f = patternFillAt(style, path);
    if (!f)
        return false;
    f->pattern = std::move(pattern);
    return true;
}
} // namespace lmb
