#pragma once

// System font discovery without fontconfig/GDI: scans the usual font
// directories (Linux: /usr/share/fonts, /usr/local/share/fonts,
// ~/.local/share/fonts, ~/.fonts; Windows: %WINDIR%\Fonts and the per-user
// font folder; plus the paths in LMB_FONT_PATH), reads each face's name,
// weight and style, and matches CSS-style requests (family lists with
// generic families, weight, italic). Thread-safe; the index is built once.

#include <memory>
#include <string>
#include <vector>

#include "font/truetype.h"

namespace lmb::detail::font {

// The best face for a CSS family list ("Arial", "sans-serif", ...); falls
// back to the generic sans-serif fonts. nullptr only when no font exists.
std::shared_ptr<const Font> match(const std::vector<std::string>& families, int weight, bool italic);

// A face that has a glyph for `cp` (fallback for missing characters), or nullptr.
std::shared_ptr<const Font> fallbackFor(char32_t cp, int weight, bool italic);

// The family names of the indexed faces (sorted, each once).
std::vector<std::string> families();

// Number of indexed faces (tests skip text checks when it is 0).
std::size_t indexedFaces();

} // namespace lmb::detail::font
