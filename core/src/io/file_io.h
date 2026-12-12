#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lmb::detail {

// Paths in the API are UTF-8. This converts them so non-ASCII paths also work
// on Windows (where the narrow API would use the ANSI code page).
std::filesystem::path pathFromUtf8(const std::string& utf8);

// Only regular files are read: a named pipe or a device (a path stored inside a file
// could name one) would block or never end.
bool readFile(const std::string& pathUtf8, std::vector<std::uint8_t>& out, std::string& error);
// At most `maxBytes` from the start of the file (for sniffing the format).
bool readFileHead(const std::string& pathUtf8, std::size_t maxBytes, std::vector<std::uint8_t>& out, std::string& error);
// True for a path that reaches another machine or a device rather than a local file:
// \\server\share and //server/share (UNC), the \\?\ and \\.\ prefixes, and URLs
// (scheme://, file:). Paths stored inside a document (an .lmb's layer sources, an SVG's
// <image>) are never opened when this is true: on Windows merely opening a UNC path sends
// the Windows account's NTLM credentials to that server, so a crafted file could collect them.
bool isRemoteOrDevicePath(std::string_view pathUtf8);
bool writeFile(const std::string& pathUtf8, const std::vector<std::uint8_t>& data, std::string& error);

} // namespace lmb::detail
