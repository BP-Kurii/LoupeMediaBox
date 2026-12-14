#pragma once

// Layer styles: Photoshop's layer effects as settings of a layer. The host only
// describes them ("drop shadow, 12 px away, size 8, Multiply"); the library computes the
// effects from the layer's shape (its alpha times its mask) and draws them with the layer
// in Photoshop's order: drop shadow and outer glow below the layer's content, then
// pattern / gradient / color overlay, satin, inner glow, inner shadow, stroke and bevel &
// emboss on top. Each effect has its own blend mode and opacity against what is below;
// layer.opacity applies to all of them, fillOpacity only to the layer's own pixels.
//
// Sizes and distances are in layer pixels, angles in degrees (0 = light from the right,
// 90 = from above, Photoshop's convention). Opacities, spread/choke, range, jitter and
// noise are 0..1.

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "lmb/blend_mode.h"
#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/types.h"

namespace lmb {

// A curve that reshapes an effect's 0..1 ramp ("Contour" in Photoshop): points (in, out) in
// 0..1, sorted by in; straight lines between them (smooth curves: enough points).
struct LMB_API Contour {
    std::vector<PointF> points{{0.0, 0.0}, {1.0, 1.0}};
    double map(double v) const; // v in 0..1

    // Photoshop's presets
    static Contour linear();
    static Contour cone();
    static Contour coneInverted();
    static Contour cove();
    static Contour gaussian();
    static Contour halfRound();
    static Contour ring();
    static Contour ringDouble();
    static Contour rollingSlope();
    static Contour sawtooth();
    friend bool operator==(const Contour&, const Contour&) = default;
};

struct GradientStop {
    double position = 0.0; // 0..1
    Color color;           // with alpha (Photoshop's color and opacity stops in one)
    friend bool operator==(const GradientStop&, const GradientStop&) = default;
};

struct LMB_API Gradient {
    std::vector<GradientStop> stops{{0.0, Color::fromRgb(0, 0, 0)}, {1.0, Color::fromRgb(255, 255, 255)}};
    Color at(double t) const; // straight color at 0..1
    static Gradient between(Color a, Color b);
    friend bool operator==(const Gradient&, const Gradient&) = default;
};

enum class GradientStyle : std::uint8_t { Linear, Radial, Angle, Reflected, Diamond, ShapeBurst };
enum class GlowTechnique : std::uint8_t { Softer, Precise };
enum class GlowSource : std::uint8_t { Edge, Center }; // inner glow
enum class StrokePosition : std::uint8_t { Outside, Inside, Center };
enum class FillType : std::uint8_t { Color, Gradient, Pattern };
enum class BevelStyle : std::uint8_t { InnerBevel, OuterBevel, Emboss, PillowEmboss, StrokeEmboss };
enum class BevelTechnique : std::uint8_t { Smooth, ChiselHard, ChiselSoft };
enum class BevelDirection : std::uint8_t { Up, Down };

// A tiled picture for pattern fills (shared: settings copy cheaply).
using Pattern = std::shared_ptr<const Image>;

// The built-in patterns (gray, seamless; made once, the same objects every call, so JSON
// writes them by name: {"pattern": "Bricks"}); defaultPattern() is the first.
LMB_API const std::vector<std::pair<std::string, Pattern>>& patternPresets();
LMB_API Pattern defaultPattern();

// How a gradient lies on the layer (gradient overlay, gradient stroke).
struct GradientFill {
    Gradient gradient;
    GradientStyle style = GradientStyle::Linear;
    double angle = 90.0;        // degrees
    double scale = 1.0;         // 0.1 .. 1.5
    bool reverse = false;
    bool alignWithLayer = true; // over the layer's bounds, else over the document
    bool dither = false;
    double offsetX = 0.0, offsetY = 0.0; // of its center, in fractions of the size
    friend bool operator==(const GradientFill&, const GradientFill&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct PatternFill {
    Pattern pattern = defaultPattern();
    double scale = 1.0;
    bool linkWithLayer = true;
    double offsetX = 0.0, offsetY = 0.0; // pixels
    friend bool operator==(const PatternFill&, const PatternFill&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// drop shadow and inner shadow
struct ShadowEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Multiply;
    Color color = Color::fromRgb(0, 0, 0);
    double opacity = 0.75;
    double angle = 120.0;
    bool useGlobalLight = true;
    double distance = 5.0;
    double spread = 0.0; // drop shadow: spread; inner shadow: choke
    double size = 5.0;
    Contour contour;
    bool antiAliased = false;
    double noise = 0.0;
    bool layerKnocksOut = true; // drop shadow: none under the layer's own (semi-transparent) pixels
    friend bool operator==(const ShadowEffect&, const ShadowEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// outer glow and inner glow
struct GlowEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Screen;
    double opacity = 0.75;
    double noise = 0.0;
    bool useGradient = false;
    Color color = Color::fromRgb(255, 255, 190);
    Gradient gradient = Gradient::between(Color::fromRgb(255, 255, 190), Color::fromRgba(255, 255, 190, 0));
    GlowTechnique technique = GlowTechnique::Softer;
    GlowSource source = GlowSource::Edge; // inner glow
    double spread = 0.0;                  // outer glow: spread; inner glow: choke
    double size = 5.0;
    Contour contour;
    bool antiAliased = false;
    double range = 0.5;
    double jitter = 0.0; // gradient glows
    friend bool operator==(const GlowEffect&, const GlowEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct BevelEffect {
    bool enabled = false;
    BevelStyle style = BevelStyle::InnerBevel;
    BevelTechnique technique = BevelTechnique::Smooth;
    double depth = 1.0; // 0.01 .. 10 (Photoshop's 1 % .. 1000 %)
    BevelDirection direction = BevelDirection::Up;
    double size = 5.0;
    double soften = 0.0; // pixels
    double angle = 120.0;
    double altitude = 30.0;
    bool useGlobalLight = true;
    Contour glossContour;
    bool glossAntiAliased = false;
    BlendMode highlightMode = BlendMode::Screen;
    Color highlightColor = Color::fromRgb(255, 255, 255);
    double highlightOpacity = 0.75;
    BlendMode shadowMode = BlendMode::Multiply;
    Color shadowColor = Color::fromRgb(0, 0, 0);
    double shadowOpacity = 0.75;
    // "Contour" below Bevel & Emboss: the profile of the edge
    bool contourEnabled = false;
    Contour contour;
    bool contourAntiAliased = false;
    double contourRange = 1.0;
    // "Texture": a pattern pressed into the surface
    bool textureEnabled = false;
    PatternFill texture;
    double textureDepth = 1.0; // -10 .. 10
    bool textureInvert = false;
    friend bool operator==(const BevelEffect&, const BevelEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct SatinEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Multiply;
    Color color = Color::fromRgb(0, 0, 0);
    double opacity = 0.5;
    double angle = 19.0;
    double distance = 11.0;
    double size = 14.0;
    Contour contour = Contour::gaussian();
    bool antiAliased = true;
    bool invert = true;
    friend bool operator==(const SatinEffect&, const SatinEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct ColorOverlayEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Normal;
    Color color = Color::fromRgb(255, 0, 0);
    double opacity = 1.0;
    friend bool operator==(const ColorOverlayEffect&, const ColorOverlayEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct GradientOverlayEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Normal;
    double opacity = 1.0;
    GradientFill fill;
    friend bool operator==(const GradientOverlayEffect&, const GradientOverlayEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct PatternOverlayEffect {
    bool enabled = false;
    BlendMode blendMode = BlendMode::Normal;
    double opacity = 1.0;
    PatternFill fill;
    friend bool operator==(const PatternOverlayEffect&, const PatternOverlayEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct StrokeEffect {
    bool enabled = false;
    double size = 3.0;
    StrokePosition position = StrokePosition::Outside;
    BlendMode blendMode = BlendMode::Normal;
    double opacity = 1.0;
    FillType fillType = FillType::Color;
    Color color = Color::fromRgb(0, 0, 0);
    GradientFill gradient; // fillType Gradient (ShapeBurst: across the stroke's width)
    PatternFill pattern;   // fillType Pattern
    friend bool operator==(const StrokeEffect&, const StrokeEffect&) = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

struct LayerStyle {
    bool enabled = true;                // all effects on / off at once
    double fillOpacity = 1.0;           // the layer's own pixels (effects keep their opacity)
    bool layerMaskHidesEffects = false; // the mask cuts the effects too (else they follow the masked shape)
    ShadowEffect dropShadow;
    ShadowEffect innerShadow = [] {
        ShadowEffect s;
        s.layerKnocksOut = false;
        return s;
    }();
    GlowEffect outerGlow;
    GlowEffect innerGlow;
    BevelEffect bevel;
    SatinEffect satin;
    ColorOverlayEffect colorOverlay;
    GradientOverlayEffect gradientOverlay;
    PatternOverlayEffect patternOverlay;
    StrokeEffect stroke;
    // more of a kind (Photoshop allows several): drawn above the one before, in list order;
    // JSON / paths: "moreDropShadows": [...], "moreDropShadows.0.distance"
    std::vector<ShadowEffect> moreDropShadows;
    std::vector<ShadowEffect> moreInnerShadows;
    std::vector<ColorOverlayEffect> moreColorOverlays;
    std::vector<GradientOverlayEffect> moreGradientOverlays;
    std::vector<StrokeEffect> moreStrokes;

    // any effect switched on (or a fill opacity below 1)
    bool active() const {
        auto any = [](const auto& list) {
            for (const auto& e : list)
                if (e.enabled)
                    return true;
            return false;
        };
        return enabled && (fillOpacity < 1.0 || dropShadow.enabled || innerShadow.enabled || outerGlow.enabled || innerGlow.enabled ||
                           bevel.enabled || satin.enabled || colorOverlay.enabled || gradientOverlay.enabled || patternOverlay.enabled ||
                           stroke.enabled || any(moreDropShadows) || any(moreInnerShadows) || any(moreColorOverlays) ||
                           any(moreGradientOverlays) || any(moreStrokes));
    }
    friend bool operator==(const LayerStyle&, const LayerStyle&) = default;
    Reserved<64> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// The style as JSON (the .lmb manifest's "style" object, the C API's format); patterns are
// referenced by index ({"pattern": 0}) into a list given separately.
LMB_API std::string layerStyleToJson(const LayerStyle& style, std::vector<Pattern>* patterns = nullptr);
// fills `style` from JSON (missing fields keep their values); false + error on invalid JSON
LMB_API bool layerStyleFromJson(const std::string& json, LayerStyle& style, const std::vector<Pattern>& patterns = {},
                                std::string* error = nullptr);

// ---- for host dialogs: the settings as a schema, values by path ----
struct LayerStyleField {
    std::string key;   // the path within its section ("fill.style"); with the section: "gradientOverlay.fill.style"
    std::string type;  // bool, number, color, enum, contour, gradient, pattern (options: the presets' names)
    std::string label; // English, Photoshop's wording
    double min = 0, max = 0, step = 0;  // numbers
    std::vector<std::string> options;   // enums
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};
struct LayerStyleSection {
    std::string key;   // "dropShadow", ...; "" for the general settings (fillOpacity, ...)
    std::string label;
    std::string more;  // the list of more of this kind ("moreDropShadows"; its items have the same fields), or ""

    std::vector<LayerStyleField> fields;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};
LMB_API std::vector<LayerStyleSection> layerStyleSchema();
LMB_API std::string layerStyleSchemaJson(); // the same as JSON, plus "contours" and "gradients" presets
LMB_API std::vector<std::pair<std::string, Contour>> contourPresets();
LMB_API std::vector<std::pair<std::string, Gradient>> gradientPresets();
// One value by its full path ("dropShadow.distance", "fillOpacity") as JSON text: true, 12.5,
// "#ff0000ff", "InnerBevel", [[0,0],[1,1]], [{"position":0,"color":"#..."}]; "" for an unknown path.
LMB_API std::string layerStyleValue(const LayerStyle& style, const std::string& path);
LMB_API bool setLayerStyleValue(LayerStyle& style, const std::string& path, const std::string& jsonValue);
// A pattern field by its full path ("patternOverlay.fill.pattern", "stroke.pattern.pattern",
// "bevel.texture.pattern"), e.g. a host's own picture; false for another path.
LMB_API Pattern layerStylePattern(const LayerStyle& style, const std::string& path);
LMB_API bool setLayerStylePattern(LayerStyle& style, const std::string& path, Pattern pattern);

} // namespace lmb
