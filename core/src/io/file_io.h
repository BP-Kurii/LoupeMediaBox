#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace lmb::detail {

// Paths in the API are UTF-8. This converts them so non-ASCII paths also work
// on Windows (where the narrow API would use the ANSI code page).
std::filesystem::path pathFromUtf8(const std::string& utf8);

bool readFile(const std::string& pathUtf8, std::vector<std::uint8_t>& out, std::string& error);
// At most `maxBytes` from the start of the file (for sniffing the format).
bool readFileHead(const std::string& pathUtf8, std::size_t maxBytes, std::vector<std::uint8_t>& out, std::string& error);
bool writeFile(const std::string& pathUtf8, const std::vector<std::uint8_t>& data, std::string& error);

} // namespace lmb::detail
