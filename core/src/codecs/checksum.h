#pragma once

#include <cstddef>
#include <cstdint>

namespace lmb::detail {

// Same conventions as zlib: start with crc32(0, ...) / adler32(1, ...) and
// pass the previous result to continue.
std::uint32_t crc32(std::uint32_t crc, const std::uint8_t* data, std::size_t size);
std::uint32_t adler32(std::uint32_t adler, const std::uint8_t* data, std::size_t size);

} // namespace lmb::detail
