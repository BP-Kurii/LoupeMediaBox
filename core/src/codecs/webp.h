#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lmb::detail {

// VP8L (lossless) bitstream incl. the 5-byte header -> ARGB (straight alpha), row-major.
bool decodeVp8l(const std::uint8_t* data, std::size_t size, std::vector<std::uint32_t>& argb, int& width, int& height,
                std::string& error);
// VP8L image data without the header (the ALPH chunk stores alpha like this, in green).
bool decodeVp8lBody(const std::uint8_t* data, std::size_t size, int width, int height, std::vector<std::uint32_t>& argb,
                    std::string& error);

// VP8 (lossy) key frame -> ARGB (alpha 255).
bool decodeVp8(const std::uint8_t* data, std::size_t size, std::vector<std::uint32_t>& argb, int& width, int& height,
               std::string& error);

} // namespace lmb::detail
