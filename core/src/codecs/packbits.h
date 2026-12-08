#pragma once

// PackBits run-length coding (Apple), used by TIFF and PSD.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lmb::detail {

// Decodes until `expected` bytes are produced or the input ends. false on truncated runs.
bool packBitsDecode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::size_t expected);
std::vector<std::uint8_t> packBitsEncode(const std::uint8_t* data, std::size_t size);

} // namespace lmb::detail
