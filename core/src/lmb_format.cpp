// The .lmb file: box.document.save() / load(). A ZIP (io/zip.h) with
//   manifest.json   everything that makes up the work (io/json.h)
//   layers/<n>.png  a layer's current pixels (cache, preview, fallback for a missing source)
//   masks/<n>.png   a layer's pixel mask (gray)
//   preview.png     the document composed

#include <array>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <system_error>

#include "box_impl.h"
#include "codecs/codecs.h"
#include "io/file_io.h"
#include "io/json.h"
#include "io/zip.h"
#include "lmb/version.h"

namespace lmb {

namespace {

namespace fs = std::filesystem;
using detail::Json;

constexpr int kFormatVersion = 1;
constexpr const char* kFormatName = "LoupeMediaBox";

std::string toUtf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(u.begin(), u.end());
}

// ---- enums by name (readable, stable when enums grow) ----
template <std::size_t N>
std::string nameOf(const std::array<const char*, N>& names, int v) {
    return v >= 0 && static_cast<std::size_t>(v) < N ? names[static_cast<std::size_t>(v)] : names[0];
}
template <std::size_t N>
int valueOf(const std::array<const char*, N>& names, const Json& j, int fallback) {
    for (std::size_t i = 0; i < N; ++i)
        if (j.toString() == names[i])
            return static_cast<int>(i);
    return fallback;
}
const std::array<const char*, 3> kScopes{"Global", "WithinGroup", "BelowOnly"};
const std::array<const char*, 4> kStyles{"Crosshair", "Cross", "Circle", "Dot"};
const std::array<const char*, 2> kColorModes{"Single", "Sequence"};
const std::array<const char*, 3> kInterpolations{"Auto", "Nearest", "Bilinear"};
const std::array<const char*, 3> kDownscaleFilters{"Mipmap", "Trilinear", "Lanczos"};
const std::array<const char*, 2> kTransparency{"Checkerboard", "SolidColor"};
const std::array<const char*, 2> kFillRules{"NonZero", "EvenOdd"};

std::string blendName(BlendMode m) { return blendModeName(m); }
BlendMode blendOf(const Json& j) {
    for (int i = 0; i < kBlendModeCount; ++i)
        if (j.toString() == blendModeName(static_cast<BlendMode>(i)))
            return static_cast<BlendMode>(i);
    return BlendMode::Normal;
}

// "#rrggbbaa"
std::string colorText(Color c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}
Color colorOf(const Json& j, Color fallback) {
    const std::string& s = j.toString();
    if (s.size() != 9 || s[0] != '#')
        return fallback;
    unsigned v[4];
    if (std::sscanf(s.c_str() + 1, "%2x%2x%2x%2x", &v[0], &v[1], &v[2], &v[3]) != 4)
        return fallback;
    return Color::fromRgba(static_cast<std::uint8_t>(v[0]), static_cast<std::uint8_t>(v[1]), static_cast<std::uint8_t>(v[2]),
                           static_cast<std::uint8_t>(v[3]));
}

Json optionalNumber(const std::optional<double>& v) { return v ? Json(*v) : Json(); }
std::optional<double> optionalOf(const Json& j) {
    if (j.isNumber())
        return j.toNumber();
    return std::nullopt;
}

// ---- adjustments: every field by name ----
struct NumberField {
    const char* name;
    double AdjustmentSettings::*member;
};
const NumberField kNumberFields[] = {
    {"brightness", &AdjustmentSettings::brightness},
    {"contrast", &AdjustmentSettings::contrast},
    {"gamma", &AdjustmentSettings::gamma},
    {"saturation", &AdjustmentSettings::saturation},
    {"hue", &AdjustmentSettings::hue},
    {"sharpen", &AdjustmentSettings::sharpen},
    {"sharpenRadius", &AdjustmentSettings::sharpenRadius},
    {"grainVariance", &AdjustmentSettings::grainVariance},
    {"deblock", &AdjustmentSettings::deblock},
    {"dering", &AdjustmentSettings::dering},
    {"deband", &AdjustmentSettings::deband},
    {"denoiseLumaSpatial", &AdjustmentSettings::denoiseLumaSpatial},
    {"denoiseLumaTemporal", &AdjustmentSettings::denoiseLumaTemporal},
    {"denoiseChromaSpatial", &AdjustmentSettings::denoiseChromaSpatial},
    {"denoiseChromaTemporal", &AdjustmentSettings::denoiseChromaTemporal},
    {"antiFlicker", &AdjustmentSettings::antiFlicker},
    {"shadows", &AdjustmentSettings::shadows},
    {"highlights", &AdjustmentSettings::highlights},
    {"shadowRadius", &AdjustmentSettings::shadowRadius},
    {"deblur", &AdjustmentSettings::deblur},
    {"deblurRadius", &AdjustmentSettings::deblurRadius},
    {"motionDeblur", &AdjustmentSettings::motionDeblur},
    {"motionDeblurShutter", &AdjustmentSettings::motionDeblurShutter},
    {"thresholdLevel", &AdjustmentSettings::thresholdLevel},
};
struct BoolField {
    const char* name;
    bool AdjustmentSettings::*member;
};
const BoolField kBoolFields[] = {
    {"repairBlocks", &AdjustmentSettings::repairBlocks},
    {"threshold", &AdjustmentSettings::threshold},
};

Json adjustmentsJson(const Layer& l) {
    const AdjustmentSettings s = l.adjustments.settings();
    Json j = Json::object();
    j.set("enabled", l.adjustments.enabled.get());
    for (const NumberField& f : kNumberFields)
        j.set(f.name, s.*f.member);
    for (const BoolField& f : kBoolFields)
        j.set(f.name, s.*f.member);
    return j;
}
void applyAdjustments(Layer& l, const Json& j) {
    if (!j.isObject())
        return;
    AdjustmentSettings s; // missing fields (an older file): the defaults
    for (const NumberField& f : kNumberFields)
        s.*f.member = j[f.name].toNumber(s.*f.member);
    for (const BoolField& f : kBoolFields)
        s.*f.member = j[f.name].toBool(s.*f.member);
    l.adjustments.setSettings(s);
    l.adjustments.enabled = j["enabled"].toBool(true);
}

// ---- vector paths: [["M", x, y], ["L", x, y], ["Q", cx, cy, x, y], ["C", ...], ["Z"]] ----
Json pathJson(const VectorPath& p) {
    Json a = Json::array();
    for (const VectorPath::Element& e : p.elements()) {
        Json el = Json::array();
        int points = 0;
        switch (e.command) {
        case VectorPath::Command::MoveTo: el.push("M"); points = 1; break;
        case VectorPath::Command::LineTo: el.push("L"); points = 1; break;
        case VectorPath::Command::QuadTo: el.push("Q"); points = 2; break;
        case VectorPath::Command::CubicTo: el.push("C"); points = 3; break;
        case VectorPath::Command::Close: el.push("Z"); break;
        }
        for (int i = 0; i < points; ++i) {
            el.push(e.p[i].x);
            el.push(e.p[i].y);
        }
        a.push(std::move(el));
    }
    return a;
}
VectorPath pathOf(const Json& a) {
    VectorPath p;
    for (const Json& el : a.items()) {
        const std::string& c = el[0].toString();
        auto n = [&](std::size_t i) { return el[i].toNumber(); };
        if (c == "M") p.moveTo(n(1), n(2));
        else if (c == "L") p.lineTo(n(1), n(2));
        else if (c == "Q") p.quadTo(n(1), n(2), n(3), n(4));
        else if (c == "C") p.cubicTo(n(1), n(2), n(3), n(4), n(5), n(6));
        else if (c == "Z") p.close();
    }
    return p;
}

// ---- saving ----
struct Saver {
    detail::ZipWriter* zip; // null: a description (no pixels, no profiles)
    const LmbSaveOptions& options;
    fs::path baseDir; // the .lmb's directory (for relative paths)
    int next = 0;

    // profiles/<name>.icc
    std::string addProfile(const std::string& name, const ColorProfile& profile) {
        if (!zip)
            return std::string();
        const std::string path = "profiles/" + name + ".icc";
        zip->add(path, profile.iccData(), 6);
        return path;
    }

    std::string addPng(const std::string& dir, int id, const Image& img, bool alpha) {
        if (!zip)
            return std::string();
        const std::string name = dir + "/" + std::to_string(id) + ".png";
        zip->add(name, detail::encodePng(img, options.pngCompression, alpha), 0); // PNG is compressed (or not) itself
        return name;
    }

    Json layer(const Layer& l) {
        const int id = next++;
        Json j = Json::object();
        j.set("name", l.name.get());
        const char* kind = l.isGroup() ? "group" : l.isMedia() ? "media" : l.isVector() ? "vector" : l.image().isNull() ? "empty" : "image";
        j.set("kind", kind);
        j.set("visible", l.visible.get());
        j.set("opacity", l.opacity.get());
        j.set("blendMode", blendName(l.blendMode.get()));
        j.set("blendScope", nameOf(kScopes, static_cast<int>(l.blendScope.get())));
        Json tags = Json::array();
        for (const std::string& t : l.tags())
            tags.push(t);
        j.set("tags", std::move(tags));
        if (!l.isGroup()) {
            j.set("rotation", static_cast<int>(l.rotation.get()) * 90);
            const TransformSettings t = l.transform.settings();
            Json tr = Json::object();
            tr.set("x", t.x);
            tr.set("y", t.y);
            tr.set("scaleX", t.scaleX);
            tr.set("scaleY", t.scaleY);
            tr.set("angle", t.angle);
            tr.set("flipHorizontal", t.flipHorizontal);
            tr.set("flipVertical", t.flipVertical);
            j.set("transform", std::move(tr));
            j.set("delay", l.delay.get());
            j.set("volume", l.volume.get());
            j.set("colorManaged", l.colorManaged.get());
            if (!l.colorProfile().isNull() && zip)
                j.set("colorProfile", addProfile("layer" + std::to_string(id), l.colorProfile()));
            if (!l.source().empty()) {
                std::error_code ec;
                const fs::path abs = fs::absolute(detail::pathFromUtf8(l.source()), ec);
                Json src = Json::object();
                src.set("path", toUtf8(ec ? detail::pathFromUtf8(l.source()) : abs));
                if (!ec) {
                    const fs::path rel = abs.lexically_relative(baseDir);
                    if (!rel.empty())
                        src.set("relative", toUtf8(rel));
                    const auto size = fs::file_size(abs, ec);
                    if (!ec)
                        src.set("fileSize", static_cast<double>(size));
                }
                if (l.page() != 0)
                    src.set("page", l.page());
                j.set("source", std::move(src));
            }
            if (l.isMedia()) {
                Json m = Json::object();
                m.set("duration", l.mediaDuration());
                m.set("frame", static_cast<double>(detail::LayerAccess::mediaFrame(l)));
                j.set("media", std::move(m));
            }
            // the pixels: always without a source file or when edited, else when asked for (the fallback)
            if (l.pixelsModified())
                j.set("modified", true); // (loading takes these pixels, not the source file)
            if (l.isText()) {
                const TextSettings& ts = l.textSettings();
                Json tx = Json::object();
                tx.set("text", ts.text);
                tx.set("fontFamily", ts.fontFamily);
                tx.set("size", ts.size);
                tx.set("weight", ts.weight);
                tx.set("italic", ts.italic);
                tx.set("underline", ts.underline);
                tx.set("color", colorText(ts.color));
                tx.set("align", ts.align == TextAlign::Center ? "Center" : ts.align == TextAlign::Right ? "Right" : "Left");
                tx.set("lineHeight", ts.lineHeight);
                tx.set("letterSpacing", ts.letterSpacing);
                tx.set("boxWidth", ts.boxWidth);
                tx.set("strokeColor", colorText(ts.strokeColor));
                tx.set("strokeWidth", ts.strokeWidth);
                j.set("text", std::move(tx));
            }
            // (a text layer is laid out again on load: its pixels only when asked for)
            if (zip && !l.image().isNull() && (options.layerImages || (l.source().empty() && !l.isText()) || l.pixelsModified())) {
                j.set("image", addPng("layers", id, l.image(), true));
                Json size = Json::array();
                size.push(l.image().width());
                size.push(l.image().height());
                j.set("imageSize", std::move(size));
            }
            j.set("adjustments", adjustmentsJson(l));
            if (!(l.style() == LayerStyle())) { // the layer style; its patterns as PNG files
                std::vector<Pattern> patterns;
                Json style;
                std::string err;
                Json::parse(layerStyleToJson(l.style(), &patterns), style, err);
                j.set("style", std::move(style));
                Json files = Json::array();
                for (std::size_t k = 0; k < patterns.size(); ++k)
                    files.push(addPng("patterns", id * 1000 + static_cast<int>(k), *patterns[k], true));
                if (!patterns.empty() && zip)
                    j.set("stylePatterns", std::move(files));
            }
        }
        if (l.hasMask() || l.hasVectorMask() || !l.maskEnabled.get() || l.maskInverted.get()) {
            Json m = Json::object();
            m.set("enabled", l.maskEnabled.get());
            m.set("inverted", l.maskInverted.get());
            if (l.hasMask() && zip)
                m.set("image", addPng("masks", id, l.mask(), false));
            if (l.hasVectorMask()) {
                Json v = Json::object();
                v.set("fillRule", nameOf(kFillRules, static_cast<int>(detail::LayerAccess::vectorRule(l))));
                v.set("path", pathJson(l.vectorMask()));
                m.set("vector", std::move(v));
            }
            j.set("mask", std::move(m));
        }
        if (l.isGroup()) {
            Json children = Json::array();
            for (std::size_t i = 0; i < l.children().count(); ++i)
                children.push(layer(l.children()[i]));
            j.set("children", std::move(children));
        }
        return j;
    }
};

std::string isoTime(std::time_t t) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &tm);
    return buf;
}

// ---- loading ----
struct Loader {
    LoupeMediaBox& box;
    const detail::ZipReader* zip; // null: a description (pictures only from their sources)
    fs::path baseDir;
    std::vector<std::string>& warnings;

    ColorProfile profile(const Json& name) {
        if (!name.isString())
            return {};
        if (!zip) {
            warnings.push_back(name.toString() + ": a description holds no files");
            return {};
        }
        std::vector<std::uint8_t> bytes;
        std::string error;
        if (!zip->read(name.toString(), bytes, error)) {
            warnings.push_back(error);
            return {};
        }
        ColorProfile p = ColorProfile::fromIcc(bytes, &error);
        if (p.isNull())
            warnings.push_back(name.toString() + ": " + error);
        return p;
    }

    Image png(const Json& name) {
        if (!name.isString())
            return Image();
        if (!zip) {
            warnings.push_back(name.toString() + ": a description holds no files");
            return Image();
        }
        std::vector<std::uint8_t> bytes;
        std::string error;
        if (!zip->read(name.toString(), bytes, error)) {
            warnings.push_back(error);
            return Image();
        }
        Image img = detail::decodePng(bytes.data(), bytes.size(), error);
        if (img.isNull())
            warnings.push_back(name.toString() + ": " + error);
        return img;
    }

    // the source: relative to the .lmb first (moved together), then the absolute path. The
    // paths come from the file, so network and device paths are never touched (not even
    // checked for existence: on Windows that alone sends the account's credentials to the server);
    // the layer then shows its stored pixels.
    std::string findSource(const Json& src) {
        std::error_code ec;
        if (src.isString()) { // (a description: one path, relative to its base directory or absolute)
            Json both = Json::object();
            both.set("relative", src.toString());
            both.set("path", src.toString());
            return findSource(both);
        }
        if (src["relative"].isString()) {
            const fs::path rel = detail::pathFromUtf8(src["relative"].toString());
            const fs::path p = (baseDir / rel).lexically_normal();
            if (!rel.has_root_name() && !rel.has_root_directory() && !detail::isRemoteOrDevicePath(src["relative"].toString()) &&
                fs::is_regular_file(p, ec)) // (an .lmb opened from a share finds its neighbors there)
                return toUtf8(p);
        }
        const std::string& path = src["path"].toString();
        const fs::path abs = detail::pathFromUtf8(path);
        if (!path.empty() && !detail::isRemoteOrDevicePath(path) && fs::is_regular_file(abs, ec))
            return toUtf8(abs);
        return std::string();
    }

    void layer(Layers& into, const Json& j) {
        const std::string& kind = j["kind"].toString();
        Layer& l = kind == "group" ? into.addGroup(j["name"].toString()) : into.add();
        l.name = j["name"].toString();
        if (kind != "group") {
            const Json& src = j["source"];
            bool loaded = false;
            if (const Json& tx = j["text"]; tx.isObject()) { // a text layer: laid out again
                TextSettings t;
                t.text = tx["text"].toString();
                t.fontFamily = tx["fontFamily"].isString() ? tx["fontFamily"].toString() : t.fontFamily;
                t.size = tx["size"].toNumber(t.size);
                t.weight = tx["weight"].toInt(t.weight);
                t.italic = tx["italic"].toBool(false);
                t.underline = tx["underline"].toBool(false);
                t.color = colorOf(tx["color"], t.color);
                const std::string align = tx["align"].isString() ? tx["align"].toString() : std::string();
                t.align = align == "Center" ? TextAlign::Center : align == "Right" ? TextAlign::Right : TextAlign::Left;
                t.lineHeight = tx["lineHeight"].toNumber(t.lineHeight);
                t.letterSpacing = tx["letterSpacing"].toNumber(0.0);
                t.boxWidth = tx["boxWidth"].toNumber(0.0);
                t.strokeColor = colorOf(tx["strokeColor"], t.strokeColor);
                t.strokeWidth = tx["strokeWidth"].toNumber(0.0);
                l.setText(t);
            } else if (src.isObject() && j["modified"].toBool(false) && j.has("image") && zip) { // edited: the saved pixels
                l.setImage(png(j["image"]));
                detail::LayerAccess::setSource(l, src["path"].toString());
            } else if (src.isObject() || src.isString()) {
                const std::string original = src.isString() ? src.toString() : src["path"].toString();
                const std::string found = findSource(src);
                if (found.empty()) {
                    warnings.push_back("missing: " + original + (j.has("image") ? " (the saved picture is shown)" : ""));
                } else if (!l.loadPage(found, src["page"].toInt(0))) {
                    warnings.push_back("could not load " + found + ": " + l.errorMessage() +
                                       (j.has("image") ? " (the saved picture is shown)" : ""));
                } else {
                    loaded = true;
                    std::error_code ec;
                    const auto size = fs::file_size(detail::pathFromUtf8(found), ec);
                    if (!ec && src["fileSize"].isNumber() && static_cast<double>(size) != src["fileSize"].toNumber())
                        warnings.push_back("changed since saving (other size): " + found);
                }
                if (!loaded) {
                    l.setImage(png(j["image"]));
                    detail::LayerAccess::setSource(l, original); // kept: saved again, it is looked for again
                }
            } else if (j.has("image")) {
                l.setImage(png(j["image"]));
            }
            l.delay = j["delay"].toNumber(0.0);
            l.volume = j["volume"].toNumber(100.0);
            l.setColorProfile(j.has("colorProfile") ? profile(j["colorProfile"]) : ColorProfile()); // (the stored one: also host-assigned)
            l.colorManaged = j["colorManaged"].toBool(true);
            l.rotation = static_cast<Rotation>(((j["rotation"].toInt(0) / 90) % 4 + 4) % 4);
            const Json& tr = j["transform"];
            if (tr.isObject()) {
                TransformSettings t;
                t.x = tr["x"].toNumber(0.0);
                t.y = tr["y"].toNumber(0.0);
                t.scaleX = tr["scaleX"].toNumber(1.0);
                t.scaleY = tr["scaleY"].toNumber(1.0);
                t.angle = tr["angle"].toNumber(0.0);
                t.flipHorizontal = tr["flipHorizontal"].toBool(false);
                t.flipVertical = tr["flipVertical"].toBool(false);
                l.transform.setSettings(t);
            }
            applyAdjustments(l, j["adjustments"]);
            if (j["style"].isObject()) {
                std::vector<Pattern> patterns;
                for (const Json& p : j["stylePatterns"].items())
                    patterns.push_back(std::make_shared<Image>(png(p)));
                LayerStyle style;
                if (layerStyleFromJson(j["style"].dump(-1), style, patterns))
                    l.setStyle(style);
            }
        }
        l.visible = j["visible"].toBool(true);
        l.opacity = j["opacity"].toNumber(1.0);
        l.blendMode = blendOf(j["blendMode"]);
        l.blendScope = static_cast<BlendScope>(valueOf(kScopes, j["blendScope"], 0));
        std::vector<std::string> tags;
        for (const Json& t : j["tags"].items())
            if (t.isString())
                tags.push_back(t.toString());
        l.setTags(std::move(tags));
        const Json& m = j["mask"];
        if (m.isObject()) {
            if (m.has("image")) {
                Image mask = png(m["image"]);
                if (!mask.isNull())
                    l.setMask(mask);
            }
            if (m["vector"].isObject())
                l.setVectorMask(pathOf(m["vector"]["path"]),
                                static_cast<FillRule>(valueOf(kFillRules, m["vector"]["fillRule"], 0)));
            l.maskEnabled = m["enabled"].toBool(true);
            l.maskInverted = m["inverted"].toBool(false);
        }
        if (kind == "group")
            for (const Json& c : j["children"].items())
                layer(l.children(), c);
    }
};

// The manifest of the box: everything but the pixels, which the saver puts into its ZIP
// (none for a description). `whole` (a .lmb file) adds the view and the timeline position.
Json manifestOf(detail::BoxImpl& d, Saver& saver, bool whole) {
    LoupeMediaBox& box = d.box;
    Json m = Json::object();
    m.set("format", kFormatName);
    m.set("formatVersion", kFormatVersion);
    Json lib = Json::object();
    lib.set("version", LMB_VERSION_STRING);
    lib.set("revision", LMB_REVISION);
    m.set("library", std::move(lib));
    if (whole)
        m.set("saved", isoTime(std::time(nullptr)));

    Json doc = Json::object();
    doc.set("width", d.document.size.width);
    doc.set("height", d.document.size.height);
    doc.set("automatic", d.document.automatic);
    doc.set("channels", d.document.channels);
    doc.set("name", d.document.name);
    doc.set("globalLightAngle", d.document.lightAngle);
    doc.set("globalLightAltitude", d.document.lightAltitude);
    if (whole)
        doc.set("revision", d.document.revision + 1);
    if (!d.document.colorProfile.isNull() && saver.zip)
        doc.set("colorProfile", saver.addProfile("document", d.document.colorProfile));
    m.set("document", std::move(doc));

    if (whole) {
        Json view = Json::object();
        view.set("factor", box.zoom.factor.get());
        view.set("offsetX", box.zoom.offsetX.get());
        view.set("offsetY", box.zoom.offsetY.get());
        view.set("viewportWidth", d.viewport.width);
        view.set("viewportHeight", d.viewport.height);
        m.set("view", std::move(view));
    }

    Json display = Json::object();
    display.set("backgroundColor", colorText(box.backgroundColor.get()));
    display.set("transparencyBackground", nameOf(kTransparency, static_cast<int>(box.transparencyBackground.get())));
    display.set("transparencyColor", colorText(box.transparencyColor.get()));
    display.set("checkerColor1", colorText(box.checkerColor1.get()));
    display.set("checkerColor2", colorText(box.checkerColor2.get()));
    display.set("checkerSize", box.checkerSize.get());
    display.set("interpolation", nameOf(kInterpolations, static_cast<int>(box.zoom.interpolation.get())));
    display.set("enhancedUpscaling", box.zoom.enhancedUpscaling.get());
    display.set("downscaleFilter", nameOf(kDownscaleFilters, static_cast<int>(box.zoom.downscaleFilter.get())));
    m.set("display", std::move(display));

    ControlPanel& cp = box.controlPanel;
    Json play = Json::object();
    if (whole) {
        play.set("currentTime", cp.currentTime.get()); // the exact double: seeking back shows the same frame
        play.set("duration", cp.duration());
    }
    play.set("volume", cp.volume.get());
    play.set("muted", cp.muted.get());
    play.set("speed", cp.speed.get());
    play.set("repeat", cp.repeat.get());
    play.set("stillEnhancement", cp.stillEnhancement.get());
    play.set("stillEnhancementRadius", cp.stillEnhancementRadius.get());
    play.set("timeRangesEnabled", cp.timeRangesEnabled.get());
    Json ranges = Json::array();
    for (std::size_t i = 0; i < cp.timeRangeCount(); ++i) {
        const TimeRange r = cp.timeRange(i);
        Json jr = Json::object();
        jr.set("start", optionalNumber(r.start));
        jr.set("end", optionalNumber(r.end));
        ranges.push(std::move(jr));
    }
    play.set("timeRanges", std::move(ranges));
    play.set("selectedTimeRange", cp.selectedTimeRange.get());
    play.set("playSelectedTimeRangeOnly", cp.playSelectedTimeRangeOnly.get());
    m.set("playback", std::move(play));

    Markers& mk = box.markers;
    Json markers = Json::object();
    markers.set("enabled", mk.enabled.get());
    markers.set("style", nameOf(kStyles, static_cast<int>(mk.style.get())));
    markers.set("numbered", mk.numbered.get());
    markers.set("colorMode", nameOf(kColorModes, static_cast<int>(mk.colorMode.get())));
    markers.set("color", colorText(mk.color.get()));
    Json seq = Json::array();
    for (const Color& c : mk.colorSequence.get())
        seq.push(colorText(c));
    markers.set("colorSequence", std::move(seq));
    markers.set("size", mk.size.get());
    markers.set("lineWidth", mk.lineWidth.get());
    Json items = Json::array();
    for (std::size_t i = 0; i < mk.count(); ++i) {
        Json p = Json::array();
        p.push(mk[i].x.get());
        p.push(mk[i].y.get());
        items.push(std::move(p));
    }
    markers.set("items", std::move(items));
    m.set("markers", std::move(markers));

    Json layers = Json::array(); // bottom first, like box.layers
    for (std::size_t i = 0; i < box.layers.count(); ++i)
        layers.push(saver.layer(box.layers[i]));
    m.set("layers", std::move(layers));
    return m;
}

// Applies a manifest. `whole` (a .lmb file): everything is replaced, missing values take
// their defaults. Otherwise (a description) only the parts it has: "layers" replaces the
// layers, "document" the document, and single settings change only when they are there.
void applyManifest(detail::BoxImpl& d, Document& document, const Json& m, const detail::ZipReader* zip,
                   const fs::path& baseDir, std::vector<std::string>& warnings, bool whole) {
    LoupeMediaBox& box = d.box;
    auto given = [whole](const Json& section, const char* key) { return whole || section.has(key); };
    const bool layers = whole || m["layers"].isArray();
    if (layers) {
        box.controlPanel.pause();
        box.layers.clear();
    }
    if (whole) {
        box.markers.removeAll();
        box.controlPanel.clearTimeRanges();
    }

    // the document first: the layers don't set it then
    const Json& doc = m["document"];
    Loader loader{box, zip, baseDir, warnings};
    if (whole || doc.isObject()) {
        document.reset();
        const Size docSize{doc["width"].toInt(0), doc["height"].toInt(0)};
        if (!docSize.isEmpty())
            d.setDocumentSize(docSize, doc["automatic"].toBool(false));
        document.channels = doc["channels"].toInt(4);
        document.globalLightAngle = doc["globalLightAngle"].toNumber(120.0);
        document.globalLightAltitude = doc["globalLightAltitude"].toNumber(30.0);
        document.name = doc["name"].toString();
        d.document.revision = doc["revision"].toInt(0);
        if (doc.has("colorProfile")) { // (before the layers: they convert into it)
            std::string perr;
            if (!document.setColorProfile(loader.profile(doc["colorProfile"]), &perr))
                warnings.push_back("document color profile: " + perr);
        }
    }

    const Json& display = m["display"];
    if (display.isObject()) {
        if (given(display, "backgroundColor"))
            box.backgroundColor = colorOf(display["backgroundColor"], box.backgroundColor.get());
        if (given(display, "transparencyBackground"))
            box.transparencyBackground = static_cast<TransparencyBackground>(valueOf(kTransparency, display["transparencyBackground"], 0));
        if (given(display, "transparencyColor"))
            box.transparencyColor = colorOf(display["transparencyColor"], box.transparencyColor.get());
        if (given(display, "checkerColor1"))
            box.checkerColor1 = colorOf(display["checkerColor1"], box.checkerColor1.get());
        if (given(display, "checkerColor2"))
            box.checkerColor2 = colorOf(display["checkerColor2"], box.checkerColor2.get());
        if (given(display, "checkerSize"))
            box.checkerSize = display["checkerSize"].toInt(box.checkerSize.get());
        if (given(display, "interpolation"))
            box.zoom.interpolation = static_cast<Interpolation>(valueOf(kInterpolations, display["interpolation"], 0));
        if (given(display, "enhancedUpscaling"))
            box.zoom.enhancedUpscaling = display["enhancedUpscaling"].toBool(true);
        if (given(display, "downscaleFilter"))
            box.zoom.downscaleFilter = static_cast<DownscaleFilter>(valueOf(kDownscaleFilters, display["downscaleFilter"], 0));
    }

    if (layers)
        for (const Json& l : m["layers"].items())
            loader.layer(box.layers, l);

    const Json& mk = m["markers"];
    if (mk.isObject()) {
        Markers& markers = box.markers;
        if (given(mk, "enabled"))
            markers.enabled = mk["enabled"].toBool(false);
        if (given(mk, "style"))
            markers.style = static_cast<MarkerStyle>(valueOf(kStyles, mk["style"], 0));
        if (given(mk, "numbered"))
            markers.numbered = mk["numbered"].toBool(true);
        if (given(mk, "colorMode"))
            markers.colorMode = static_cast<MarkerColorMode>(valueOf(kColorModes, mk["colorMode"], 0));
        if (given(mk, "color"))
            markers.color = colorOf(mk["color"], markers.color.get());
        std::vector<Color> seq;
        for (const Json& c : mk["colorSequence"].items())
            seq.push_back(colorOf(c, Color{}));
        if (!seq.empty())
            markers.colorSequence = seq;
        if (given(mk, "size"))
            markers.size = mk["size"].toNumber(markers.size.get());
        if (given(mk, "lineWidth"))
            markers.lineWidth = mk["lineWidth"].toNumber(markers.lineWidth.get());
        if (!whole && mk.has("items"))
            markers.removeAll();
        for (const Json& p : mk["items"].items())
            markers.add(p[0].toNumber(), p[1].toNumber());
    }

    const Json& play = m["playback"];
    if (play.isObject()) {
        ControlPanel& cp = box.controlPanel;
        if (given(play, "volume"))
            cp.volume = play["volume"].toNumber(100.0);
        if (given(play, "muted"))
            cp.muted = play["muted"].toBool(false);
        if (given(play, "speed"))
            cp.speed = play["speed"].toNumber(1.0);
        if (given(play, "repeat"))
            cp.repeat = play["repeat"].toBool(false);
        if (given(play, "stillEnhancement"))
            cp.stillEnhancement = play["stillEnhancement"].toBool(true);
        if (given(play, "stillEnhancementRadius"))
            cp.stillEnhancementRadius = play["stillEnhancementRadius"].toInt(0);
        if (!whole && play.has("timeRanges"))
            cp.clearTimeRanges();
        for (const Json& r : play["timeRanges"].items())
            cp.addTimeRange(optionalOf(r["start"]), optionalOf(r["end"]));
        if (given(play, "timeRangesEnabled"))
            cp.timeRangesEnabled = play["timeRangesEnabled"].toBool(true);
        if (given(play, "selectedTimeRange"))
            cp.selectedTimeRange = play["selectedTimeRange"].toInt(-1);
        if (given(play, "playSelectedTimeRangeOnly"))
            cp.playSelectedTimeRangeOnly = play["playSelectedTimeRangeOnly"].toBool(false);
        if (given(play, "currentTime"))
            cp.currentTime = play["currentTime"].toNumber(0.0);
    }

    // the view last (loading the layers may have fitted it); without a viewport it
    // is kept for when one comes, like the other early view requests
    const Json& view = m["view"];
    if (view["factor"].isNumber()) {
        d.setView(view["factor"].toNumber(), view["offsetX"].toNumber(), view["offsetY"].toNumber());
        d.pendingView = detail::BoxImpl::PendingView::None; // no fit on load over it
        d.pendingAutoFit = false;
    }
}

fs::path baseDirectory(const std::string& dir) {
    std::error_code ec;
    const fs::path p = fs::absolute(detail::pathFromUtf8(dir.empty() ? std::string(".") : dir), ec);
    return ec ? fs::path() : p;
}

} // namespace

bool Document::save(const std::string& path, const LmbSaveOptions& options, std::string* error) {
    std::error_code ec;
    const fs::path file = fs::absolute(detail::pathFromUtf8(path), ec);
    detail::ZipWriter zip;
    Saver saver{&zip, options, file.parent_path(), 0};
    Json m = manifestOf(d_, saver, true);

    if (options.preview && d_.document.size.width > 0) {
        zip.add("preview.png", detail::encodePng(d_.box.composite(), options.pngCompression, true), 0);
        m.set("preview", "preview.png");
    }
    // the manifest first in the listing is nicer, but the writer appends: so it goes in
    // last and readers find it by name
    const std::string text = m.dump(2);
    zip.add("manifest.json", reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), 6);

    std::string err;
    if (!detail::writeFile(path, zip.finish(), err)) {
        if (error)
            *error = err;
        return false;
    }
    ++d_.document.revision;
    return true;
}

bool Document::load(const std::string& path, std::string* error, std::vector<std::string>* warningsOut) {
    auto fail = [&](const std::string& e) {
        if (error)
            *error = e;
        return false;
    };
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!detail::readFile(path, bytes, err))
        return fail(err);
    detail::ZipReader zip;
    if (!zip.open(bytes, err))
        return fail(path + ": not a .lmb file (" + err + ")");
    std::vector<std::uint8_t> text;
    if (!zip.read("manifest.json", text, err, 256u << 20))
        return fail(path + ": not a .lmb file (" + err + ")");
    Json m;
    if (!Json::parse(std::string(text.begin(), text.end()), m, err))
        return fail(path + ": broken manifest (" + err + ")");
    if (m["format"].toString() != kFormatName)
        return fail(path + ": not a .lmb file");
    if (m["formatVersion"].toInt(0) > kFormatVersion)
        return fail(path + ": written by a newer LoupeMediaBox (format " + std::to_string(m["formatVersion"].toInt(0)) +
                    ", this one reads up to " + std::to_string(kFormatVersion) + ")");

    std::error_code ec;
    const fs::path file = fs::absolute(detail::pathFromUtf8(path), ec);
    std::vector<std::string> warnings;
    applyManifest(d_, *this, m, &zip, file.parent_path(), warnings, true);
    if (warningsOut)
        *warningsOut = std::move(warnings);
    return true;
}

std::string Document::description(const std::string& baseDirectory_) {
    LmbSaveOptions options;
    Saver saver{nullptr, options, baseDirectory(baseDirectory_), 0};
    return manifestOf(d_, saver, false).dump(2);
}

bool Document::loadDescription(const std::string& json, const std::string& baseDirectory_, std::string* error,
                               std::vector<std::string>* warningsOut) {
    auto fail = [&](const std::string& e) {
        if (error)
            *error = e;
        return false;
    };
    Json m;
    std::string err;
    if (!Json::parse(json, m, err))
        return fail("broken description (" + err + ")");
    if (!m.isObject())
        return fail("a description is a JSON object");
    if (m.has("format") && m["format"].toString() != kFormatName)
        return fail("not a LoupeMediaBox description");
    if (m["formatVersion"].toInt(0) > kFormatVersion)
        return fail("written by a newer LoupeMediaBox (format " + std::to_string(m["formatVersion"].toInt(0)) +
                    ", this one reads up to " + std::to_string(kFormatVersion) + ")");
    std::vector<std::string> warnings;
    applyManifest(d_, *this, m, nullptr, baseDirectory(baseDirectory_), warnings, false);
    if (warningsOut)
        *warningsOut = std::move(warnings);
    return true;
}

} // namespace lmb
