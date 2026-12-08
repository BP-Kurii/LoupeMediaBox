#pragma once

// SVG filter effects (Filter Effects 1): feGaussianBlur, feOffset, feFlood,
// feComposite, feMerge, feBlend, feColorMatrix, feComponentTransfer,
// feDropShadow, feMorphology, feTurbulence, feConvolveMatrix,
// feDisplacementMap, feTile, feImage, feDiffuseLighting, feSpecularLighting.
// Results are named and chained, each with its primitive subregion;
// color-interpolation-filters (linearRGB by default) is honored per primitive.

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "lmb/image.h"
#include "svg/svg_geometry.h"
#include "svg/xml.h"

namespace lmb::detail::svg {

struct FilterContext {
    Affine ctm;                  // user space of the filtered element -> buffer pixels
    std::optional<RectF> bbox;   // the element's bounding box in user space (for objectBoundingBox units)
    // cascaded property lookup (attribute, CSS, style) and color parsing from the document
    std::function<const std::string*(const xml::Node&, std::string_view)> declared;
    std::function<bool(std::string_view, Color&)> parseColor;
    // feImage: the referenced picture ("#id" of an element, or an image URL) drawn into a
    // buffer-sized image, fitted into the subregion `region` (user space) by preserveAspectRatio
    std::function<Image(const xml::Node& feImage, const RectF& region)> image;
    // lengths (user units) -> the buffer's scale, for z of the lights
    double meanScale = 1.0;
};

// How far (in buffer pixels) the primitives can move content outwards
// (blur radius plus offsets), so the caller can render that much extra.
double filterMargin(const xml::Node& filter, const FilterContext& ctx);

// Runs the <filter> element's primitives on `source` (premultiplied BGRA
// in buffer pixels) and returns the result (same size).
Image applyFilter(const xml::Node& filter, const Image& source, const FilterContext& ctx);

} // namespace lmb::detail::svg
