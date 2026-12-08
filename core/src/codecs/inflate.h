#pragma once

// Own DEFLATE decoder (RFC 1951) and zlib wrapper (RFC 1950). No third-party
// code. Used by the PNG decoder.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lmb::detail {

// Decodes a raw DEFLATE stream and appends to `out`. Fails if more than
// `maxOutput` bytes would be produced. `consumed` receives the number of
// input bytes used (up to the end of the final block).
bool inflateRaw(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out,
                std::size_t maxOutput, std::string& error, std::size_t* consumed = nullptr);

// zlib container: 2-byte header, DEFLATE data, Adler-32 (checked if present).
bool zlibDecompress(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out,
                    std::size_t maxOutput, std::string& error);

// zlib container with *stored* (uncompressed) DEFLATE blocks. Always valid,
// not compressed. Placeholder until the deflate encoder exists.
std::vector<std::uint8_t> zlibStore(const std::uint8_t* data, std::size_t size);

} // namespace lmb::detail
