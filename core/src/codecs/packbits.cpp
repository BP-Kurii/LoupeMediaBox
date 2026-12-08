// PackBits run-length coding (TIFF and PSD).

#include "codecs/packbits.h"

namespace lmb::detail {

bool packBitsDecode(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::size_t expected) {
    out.clear();
    std::size_t pos = 0;
    while (pos < size && out.size() < expected) {
        const auto n = static_cast<std::int8_t>(data[pos++]);
        if (n >= 0) {
            const std::size_t count = static_cast<std::size_t>(n) + 1;
            if (pos + count > size)
                return false;
            out.insert(out.end(), data + pos, data + pos + count);
            pos += count;
        } else if (n != -128) {
            if (pos >= size)
                return false;
            out.insert(out.end(), static_cast<std::size_t>(1 - n), data[pos++]);
        }
    }
    if (out.size() > expected)
        out.resize(expected);
    return true;
}

std::vector<std::uint8_t> packBitsEncode(const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> out;
    std::size_t i = 0;
    while (i < size) {
        std::size_t run = 1;
        while (i + run < size && run < 128 && data[i + run] == data[i])
            ++run;
        if (run >= 2) {
            out.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(1 - static_cast<int>(run))));
            out.push_back(data[i]);
            i += run;
            continue;
        }
        std::size_t lit = 1;
        while (i + lit < size && lit < 128 && !(i + lit + 1 < size && data[i + lit] == data[i + lit + 1]))
            ++lit;
        out.push_back(static_cast<std::uint8_t>(lit - 1));
        out.insert(out.end(), data + i, data + i + lit);
        i += lit;
    }
    return out;
}

} // namespace lmb::detail
