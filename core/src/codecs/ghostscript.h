#pragma once
// Ghostscript as a separate process (EPS, PDF).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/image.h"

namespace lmb::detail {

// An EPS or PDF page kept for sharper renders when zoomed in (the layer's 100 % image is
// this box at 96 dpi).
struct GhostDocument {
    std::shared_ptr<const std::vector<std::uint8_t>> bytes;
    bool pdf = false;
    int page = 0;
    double box[4] = {}; // llx, lly, urx, ury in points
};

// The executable, or empty (not found, or LMB_GHOSTSCRIPT=none).
std::string ghostscript();
// Renders `input` (written to a temporary file with `suffix`) at 96 dpi with -dSAFER into
// RGBA; `options` choose the page and the crop.
// `dpi` 0: 96; `postscript`: run before the input (-c ... -f).
Image renderWithGhostscript(const std::string& gs, const std::uint8_t* input, std::size_t size, const std::string& suffix,
                            const std::vector<std::string>& options, std::string& error, double dpi = 0, const std::string& postscript = {});
// A part of a page at `dpi`: the window of width x height pixels whose lower left corner is
// at (left, bottom) in PostScript points of the page; `options` choose the page.
Image renderRegionWithGhostscript(const std::string& gs, const std::uint8_t* input, std::size_t size, const std::string& suffix,
                                  const std::vector<std::string>& options, double dpi, double left, double bottom, int width, int height,
                                  std::string& error);
// The page's box in points (llx, lly, urx, ury): an EPS's (HiRes)BoundingBox, a PDF page's
// CropBox or MediaBox (asked from Ghostscript). false when unknown.
bool epsBoundingBox(const std::uint8_t* data, std::size_t size, double box[4]);
bool pdfPageBox(const std::uint8_t* data, std::size_t size, int page, double box[4]);

} // namespace lmb::detail
