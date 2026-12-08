#pragma once

// Own OpenType/TrueType font reader: sfnt container (incl. collections),
// cmap (formats 4, 12), metrics (head, hhea, hmtx, OS/2, post), kerning
// (kern format 0, GPOS pair adjustment), glyph outlines from glyf
// (quadratic, composite glyphs) and CFF (Type 2 charstrings).
// Coordinates are font units with y pointing up.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/vector_path.h"

namespace lmb::detail::font {

struct FaceInfo {
    std::string family;     // typographic family if present (name id 16), else id 1
    std::string style;      // subfamily
    int weight = 400;       // OS/2 usWeightClass
    bool italic = false;
    bool monospace = false; // post.isFixedPitch
};

class Font {
public:
    // `data` holds the whole file; `faceIndex` selects a face of a collection.
    static std::shared_ptr<const Font> load(std::vector<std::uint8_t> data, int faceIndex, std::string& error);
    // Number of faces in a file (collections), 0 if it is no font.
    static int faceCount(const std::uint8_t* data, std::size_t size);
    // Family/style/weight from the name and OS/2 tables only (fast, for the font index).
    static bool readInfo(const std::uint8_t* data, std::size_t size, int faceIndex, FaceInfo& info);
    // The same from the raw name/OS/2/post tables (the index reads only these from disk).
    static bool readInfoFromTables(const std::uint8_t* name, std::size_t nameSize, const std::uint8_t* os2, std::size_t os2Size,
                                   const std::uint8_t* post, std::size_t postSize, FaceInfo& info);

    const FaceInfo& info() const { return info_; }
    int unitsPerEm() const { return unitsPerEm_; }
    int ascender() const { return ascender_; }   // typo/hhea ascender (positive)
    int descender() const { return descender_; } // negative
    int underlinePosition() const { return underlinePosition_; }
    int underlineThickness() const { return underlineThickness_; }

    int glyphIndex(char32_t codepoint) const; // 0 = .notdef (missing)
    int advance(int glyph) const;
    int kerning(int left, int right) const;   // added to the left glyph's advance
    // The glyph outline in font units (y up). Empty for spaces and missing data.
    VectorPath outline(int glyph) const;

    ~Font();

private:
    Font() = default;
    struct Impl;
    std::unique_ptr<Impl> d_;
    FaceInfo info_;
    int unitsPerEm_ = 1000, ascender_ = 800, descender_ = -200;
    int underlinePosition_ = -100, underlineThickness_ = 50;
};

} // namespace lmb::detail::font
