#pragma once
// Numbers in text that other programs or parsers read (SVG, PostScript, FFmpeg arguments,
// tool output): always with a '.' as the decimal point. printf/scanf/strtod follow the
// process locale, and a host application (Qt does this at start-up) may have switched
// LC_NUMERIC to one with a decimal comma.

#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

namespace lmb::detail {

// `v` with `decimals` digits after the point (like "%.*f" in the C locale)
inline std::string formatFixed(double v, int decimals) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals);
    if (r.ec != std::errc())
        return "0";
    return std::string(buf, r.ptr);
}

// a number at the start of `s` (after blanks; a leading '+' allowed); false if there is none.
// `rest` (optional) gets what follows it.
inline bool parseNumber(std::string_view s, double& v, std::string_view* rest = nullptr) {
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n'))
        ++i;
    if (i < s.size() && s[i] == '+')
        ++i;
    const auto r = std::from_chars(s.data() + i, s.data() + s.size(), v);
    if (r.ec != std::errc())
        return false;
    if (rest)
        *rest = s.substr(static_cast<std::size_t>(r.ptr - s.data()));
    return true;
}

// `count` numbers separated by blanks
inline bool parseNumbers(std::string_view s, double* v, int count) {
    for (int k = 0; k < count; ++k)
        if (!parseNumber(s, v[k], &s))
            return false;
    return true;
}

} // namespace lmb::detail
