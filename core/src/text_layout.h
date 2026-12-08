#pragma once

// Text layer layout: code points -> lines (wrapping, alignment) -> caret
// positions, and an SVG drawing that puts every character exactly there (x lists), so
// the drawing and the caret geometry always agree.

#include <string>
#include <vector>

#include "lmb/text.h"

namespace lmb::detail {

struct TextLayout {
    struct Line {
        int start = 0, end = 0; // [start, end): the characters on it (without its '\n')
        bool wrapped = false;   // ends by wrapping (the next line starts at `end`)
        double width = 0.0;     // without trailing spaces
        double offset = 0.0;    // alignment shift
    };

    TextSettings settings;
    std::vector<char32_t> chars;
    std::vector<double> advance; // per character (kerning to the next one included)
    std::vector<Line> lines;
    double lineHeight = 0.0, baseline = 0.0, pad = 0.0;
    int width = 1, height = 1; // the layer's size

    static TextLayout make(const TextSettings& s);

    int length() const { return static_cast<int>(chars.size()); }
    int lineOf(int index) const;          // the line the caret at `index` is drawn on
    double caretX(int line, int index) const;
    RectF caret(int index) const;         // zero width, the line's height
    int indexAt(PointF p) const;
    std::vector<RectF> rangeRects(int from, int to) const;
    int lineStart(int index) const { return lines[static_cast<std::size_t>(lineOf(index))].start; }
    int lineEnd(int index) const { return lines[static_cast<std::size_t>(lineOf(index))].end; }
    std::string svg() const;
};

std::vector<char32_t> decodeUtf8(const std::string& s);
std::string encodeUtf8(char32_t c);

} // namespace lmb::detail
