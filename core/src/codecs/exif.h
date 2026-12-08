#pragma once
// EXIF as a TIFF structure (Image::exif): parsing in either byte order, canonical writing.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "lmb/types.h"

namespace lmb::detail {

struct TiffEntry {
    std::uint16_t tag = 0, type = 0;
    std::uint32_t count = 0;
    std::vector<std::uint8_t> data; // the values, little-endian
};

// IFD0's metadata tags (image-structure tags and maker notes left out) and the sub-IFDs.
struct ExifData {
    std::vector<TiffEntry> ifd0, exif, gps, interop;
};

// From a TIFF structure (an EXIF block or a whole TIFF file: its first IFD).
bool parseExif(const std::uint8_t* t, std::size_t n, ExifData& out);
// Little-endian "II*\0", IFD0 and the sub-IFDs; no thumbnail.
std::vector<std::uint8_t> buildExif(const ExifData& d);
// Orientation 1; PixelX/YDimension = size (when given).
void normalizeExif(ExifData& d, Size size);
// What a saved file of `size` carries: normalized, without thumbnail (empty: nothing).
std::vector<std::uint8_t> exifForSave(const std::vector<std::uint8_t>& exif, Size size);
// The metadata of a TIFF file as an EXIF block (empty: none).
std::vector<std::uint8_t> exifFromTiffFile(const std::uint8_t* data, std::size_t size);

// Writing into a little-endian TIFF: an IFD at the end of `out` (out-of-line values
// before it), returns its offset; the sub-IFDs of `d`, returns IFD0's entries incl. the pointers.
std::uint32_t writeIfd(std::vector<std::uint8_t>& out, std::vector<TiffEntry> entries);
std::vector<TiffEntry> writeExifSubIfds(std::vector<std::uint8_t>& out, const ExifData& d);

} // namespace lmb::detail
