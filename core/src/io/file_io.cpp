// Reading and writing whole files with UTF-8 paths (wide paths on Windows).

#include "io/file_io.h"

#include <algorithm>
#include <fstream>

namespace lmb::detail {

std::filesystem::path pathFromUtf8(const std::string& utf8) {
    const std::u8string u8(utf8.begin(), utf8.end());
    return std::filesystem::path(u8);
}

bool readFile(const std::string& pathUtf8, std::vector<std::uint8_t>& out, std::string& error) {
    std::ifstream in(pathFromUtf8(pathUtf8), std::ios::binary | std::ios::ate);
    if (!in) {
        error = "cannot open file: " + pathUtf8;
        return false;
    }
    const std::streamoff size = in.tellg();
    if (size < 0) {
        error = "cannot read file: " + pathUtf8;
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    in.seekg(0);
    if (size > 0 && !in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size))) {
        error = "cannot read file: " + pathUtf8;
        return false;
    }
    return true;
}

bool readFileHead(const std::string& pathUtf8, std::size_t maxBytes, std::vector<std::uint8_t>& out, std::string& error) {
    std::ifstream in(pathFromUtf8(pathUtf8), std::ios::binary);
    if (!in) {
        error = "cannot open file: " + pathUtf8;
        return false;
    }
    out.resize(maxBytes);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(maxBytes));
    out.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    return true;
}

bool writeFile(const std::string& pathUtf8, const std::vector<std::uint8_t>& data, std::string& error) {
    std::ofstream outFile(pathFromUtf8(pathUtf8), std::ios::binary | std::ios::trunc);
    if (!outFile) {
        error = "cannot create file: " + pathUtf8;
        return false;
    }
    outFile.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!outFile) {
        error = "cannot write file: " + pathUtf8;
        return false;
    }
    return true;
}

} // namespace lmb::detail
