#pragma once

// Own SVG renderer (static SVG 1.1 / SVG 2 subset): shapes and paths,
// transforms, fill/stroke (joins, caps, dashes), linear and radial gradients,
// group opacity, clip paths, masks, <use>/<symbol>, nested <svg>, <image>
// (embedded data or relative files), CSS (<style> with simple selectors,
// style attributes, presentation attributes). Not yet: text, filters,
// patterns, markers.
//
// A document is rendered at any scale, for any region, so vector layers stay
// sharp at every zoom.

#include <cstdint>
#include <memory>
#include <string>

#include "lmb/image.h"

namespace lmb::detail {

class SvgDocument {
public:
    // `baseDir` resolves relative <image> references ("" = none allowed).
    static std::shared_ptr<const SvgDocument> parse(const std::uint8_t* data, std::size_t size, const std::string& baseDir,
                                                    std::string& error);
    ~SvgDocument();

    // Intrinsic size in CSS pixels (rounded), e.g. width/height or the viewBox.
    Size size() const;
    // The document scaled by `scale` into a w x h image whose pixel (0, 0)
    // starts at document coordinate (originX, originY).
    Image render(double scale, double originX, double originY, int width, int height) const;

    struct Impl;

private:
    explicit SvgDocument(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Sniffs SVG text (optionally gzip-compressed, .svgz).
bool isSvg(const std::uint8_t* data, std::size_t size);

} // namespace lmb::detail
