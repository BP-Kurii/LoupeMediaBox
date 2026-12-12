// Reading and writing whole files with UTF-8 paths (wide paths on Windows).

#include "io/file_io.h"

#include <algorithm>
#include <fstream>

namespace lmb::detail {

std::filesystem::path pathFromUtf8(const std::string& utf8) {
    const std::u8string u8(utf8.begin(), utf8.end());
    return std::filesystem::path(u8);
}

namespace {
bool regularFile(const std::string& pathUtf8, std::string& error) {
    std::error_code ec;
    const auto status = std::filesystem::status(pathFromUtf8(pathUtf8), ec);
    if (ec || !std::filesystem::exists(status)) {
        error = "cannot open file: " + pathUtf8;
        return false;
    }
    if (!std::filesystem::is_regular_file(status)) {
        error = "not a regular file: " + pathUtf8;
        return false;
    }
    return true;
}
} // namespace

bool isRemoteOrDevicePath(std::string_view p) {
    const auto slash = [](char c) { return c == '/' || c == '\\'; };
    if (p.size() >= 2 && slash(p[0]) && (slash(p[1]) || p[1] == '?'))
        return true; // UNC, \\?\, \\.\, \??\ (and //x, which some systems also treat as a network path)
    // a URL: scheme "://", or "file:" (one letter before ':' is a drive)
    const std::size_t colon = p.find(':');
    if (colon != std::string_view::npos && colon >= 2) {
        bool scheme = true;
        for (std::size_t i = 0; i < colon; ++i) {
            const char c = p[i];
            scheme = scheme && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (i > 0 && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')));
        }
        const std::string_view name = p.substr(0, colon);
        const bool file = name.size() == 4 && (name[0] | 0x20) == 'f' && (name[1] | 0x20) == 'i' && (name[2] | 0x20) == 'l' &&
                          (name[3] | 0x20) == 'e';
        if (scheme && (file || p.substr(colon + 1, 2) == "//"))
            return true;
    }
    return false;
}

bool readFile(const std::string& pathUtf8, std::vector<std::uint8_t>& out, std::string& error) {
    if (!regularFile(pathUtf8, error))
        return false;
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
    if (!regularFile(pathUtf8, error))
        return false;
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
