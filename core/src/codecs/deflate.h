#pragma once

// Own DEFLATE encoder (RFC 1951) with zlib container (RFC 1950).
// Level 0 = stored, 1..9 = LZ77 (hash chains, lazy matching from level 4)
// with per-block choice of dynamic Huffman, fixed Huffman or stored.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lmb::detail {

std::vector<std::uint8_t> deflateRaw(const std::uint8_t* data, std::size_t size, int level);
std::vector<std::uint8_t> zlibCompress(const std::uint8_t* data, std::size_t size, int level);

// Code lengths (max `maxBits`) for the given frequencies, package-merge
// algorithm (optimal length-limited Huffman). Unused symbols get 0.
std::vector<std::uint8_t> limitedHuffmanLengths(const std::vector<std::uint32_t>& freqs, int maxBits);

} // namespace lmb::detail
