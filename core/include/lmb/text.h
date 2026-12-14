#pragma once

// Text layers: `layer.setText(TextSettings)` makes a layer show text, laid out
// by the library (own font engine, line wrapping, alignment) and drawn as a vector
// drawing, so it stays sharp at any zoom and works with masks, transforms, adjustments
// and blend modes like any layer. The library has no text tool: hosts build editing on
// the caret geometry (Layer::textCaret, textIndexAt, textRangeRects, textLineStart/End)
// and the keyboard hooks (box.editing.textInput, onEditKey, onEditText).
//
// Indexes are code points of `text` (UTF-8), 0..textLength(). Geometry is in layer pixels
// as shown (after the layer's rotation, before its transform: layer.transform.mapToDocument
// takes it to the document).

#include <cstdint>
#include <string>
#include <vector>

#include "lmb/export.h"
#include "lmb/types.h"

namespace lmb {

enum class TextAlign : std::uint8_t { Left, Center, Right };

struct TextSettings {
    std::string text;                      // UTF-8; '\n' starts a new line
    std::string fontFamily = "sans-serif"; // a CSS family list ("Noto Serif, serif")
    double size = 32.0;                    // font size in image pixels
    int weight = 400;                      // 100..900 (700 = bold)
    bool italic = false;
    bool underline = false;
    Color color{0, 0, 0, 255};
    TextAlign align = TextAlign::Left;
    double lineHeight = 1.25;              // line distance in multiples of size
    double letterSpacing = 0.0;            // extra pixels after each character
    double boxWidth = 0.0;                 // > 0: lines wrap at this width (pixels); 0: only at '\n'
    Color strokeColor{0, 0, 0, 255};
    double strokeWidth = 0.0;              // an outline around the letters (0: none)

    friend bool operator==(const TextSettings&, const TextSettings&) = default;
    Reserved<64> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// The font families installed on this system (sorted), for a font chooser.
LMB_API std::vector<std::string> availableFontFamilies();

} // namespace lmb
