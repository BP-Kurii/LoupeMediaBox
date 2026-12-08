#pragma once

// ColorProfile: an ICC profile (sRGB, Display P3, Adobe RGB, gray, or any profile from a
// file). Used for the document's working space, the layers' source profiles and the
// monitor profile the view is converted to.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/export.h"

namespace lmb {

namespace detail { struct IccProfile; }

enum class ColorModel : std::uint8_t { Unknown, Rgb, Gray, Cmyk, Lab, Xyz };

// An ICC color profile. Layers carry the profile of their file (or one
// the host assigns); box.document.colorProfile is the working space everything is
// converted into, and box.displayProfile describes the monitor. A null profile
// means "no profile", which is taken as sRGB.
//
// Supported: ICC v2 and v4 matrix/TRC profiles (RGB, the usual working-space and
// monitor profiles) and gray TRC profiles, and as a source also lookup-table
// profiles (lut8, lut16, lutAtoB). Only matrix/TRC RGB profiles can be a document
// or display profile (canBeOutput()).
class LMB_API ColorProfile {
public:
    ColorProfile() = default;

    // Parses ICC data; a null profile with *error set when it isn't usable.
    static ColorProfile fromIcc(const void* data, std::size_t size, std::string* error = nullptr);
    static ColorProfile fromIcc(const std::vector<std::uint8_t>& data, std::string* error = nullptr);
    static ColorProfile load(const std::string& path, std::string* error = nullptr); // an .icc/.icm file (UTF-8 path)

    // Built-in profiles (ICC v4 data is generated for them, e.g. to embed on save).
    static ColorProfile srgb();
    static ColorProfile displayP3();
    static ColorProfile adobeRgb();     // Adobe RGB (1998) compatible
    static ColorProfile proPhotoRgb();  // ROMM RGB
    static ColorProfile rec2020();      // ITU-R BT.2020 primaries, BT.709 transfer curve
    static ColorProfile linearSrgb();   // sRGB primaries, linear
    // By name: "sRGB", "Display P3", "Adobe RGB", "ProPhoto RGB", "Rec. 2020", "Linear sRGB"
    // (case-insensitive); null for an unknown name.
    static ColorProfile builtin(const std::string& name);

    bool isNull() const { return d_ == nullptr; }
    std::string description() const;       // the profile's own name ("sRGB IEC61966-2.1", ...)
    ColorModel colorModel() const;           // of the device side
    bool canBeOutput() const;                // usable as a document or display profile
    const std::vector<std::uint8_t>& iccData() const;
    // Describes the same colors (two sRGB profiles from different vendors, or a null
    // profile and sRGB): no conversion is needed between them.
    bool isEquivalent(const ColorProfile& other) const;

    // The same data (or both null).
    friend LMB_API bool operator==(const ColorProfile& a, const ColorProfile& b);

private:
    friend struct detail::IccProfile;
    explicit ColorProfile(std::shared_ptr<const detail::IccProfile> d) : d_(std::move(d)) {}
    std::shared_ptr<const detail::IccProfile> d_;
};

} // namespace lmb
