// The JSON parser and writer: ordered objects, doubles with the shortest round-trip
// output, a depth limit.

#include "io/json.h"

#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>

namespace lmb::detail {

namespace {
const Json& nullJson() {
    static const Json n;
    return n;
}
const std::string& emptyString() {
    static const std::string s;
    return s;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xc0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xe0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    } else {
        out += static_cast<char>(0xf0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (cp & 0x3f));
    }
}

void dumpString(std::string& out, const std::string& s) {
    static const char* hex = "0123456789abcdef";
    out += '"';
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20) {
                out += "\\u00";
                out += hex[c >> 4];
                out += hex[c & 15];
            } else {
                out += ch; // UTF-8 stays as it is
            }
        }
    }
    out += '"';
}

struct Parser {
    const std::string& s;
    std::size_t pos = 0;
    std::string error;

    bool fail(const std::string& what) {
        if (error.empty())
            error = "JSON: " + what + " at offset " + std::to_string(pos);
        return false;
    }
    void ws() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r'))
            ++pos;
    }
    bool literal(const char* word) {
        std::size_t n = 0;
        while (word[n]) ++n;
        if (s.compare(pos, n, word) != 0)
            return fail("unexpected token");
        pos += n;
        return true;
    }
    bool hex4(std::uint32_t& v) {
        if (pos + 4 > s.size())
            return fail("short \\u escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s[pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return fail("bad \\u escape");
        }
        return true;
    }
    bool string(std::string& out) {
        ++pos; // "
        while (pos < s.size()) {
            const auto c = static_cast<unsigned char>(s[pos]);
            if (c == '"') {
                ++pos;
                return true;
            }
            if (c < 0x20)
                return fail("control character in string");
            if (c != '\\') {
                out += static_cast<char>(c);
                ++pos;
                continue;
            }
            if (++pos >= s.size())
                break;
            const char e = s[pos++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                std::uint32_t cp = 0;
                if (!hex4(cp))
                    return false;
                if (cp >= 0xd800 && cp < 0xdc00) { // a surrogate pair
                    std::uint32_t lo = 0;
                    if (pos + 2 > s.size() || s[pos] != '\\' || s[pos + 1] != 'u')
                        return fail("lone surrogate");
                    pos += 2;
                    if (!hex4(lo))
                        return false;
                    if (lo < 0xdc00 || lo >= 0xe000)
                        return fail("bad surrogate pair");
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                } else if (cp >= 0xdc00 && cp < 0xe000) {
                    return fail("lone surrogate");
                }
                appendUtf8(out, cp);
                break;
            }
            default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }
    bool number(Json& out) {
        const std::size_t start = pos;
        if (pos < s.size() && s[pos] == '-') ++pos;
        if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos])))
            return fail("bad number");
        if (s[pos] == '0') ++pos;
        else while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        if (pos < s.size() && s[pos] == '.') {
            ++pos;
            if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos])))
                return fail("bad number");
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        }
        if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
            ++pos;
            if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
            if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos])))
                return fail("bad number");
            while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos]))) ++pos;
        }
        double v = 0.0;
        const auto r = std::from_chars(s.data() + start, s.data() + pos, v);
        if (r.ec == std::errc::result_out_of_range)
            v = (s[start] == '-' ? -1.0 : 1.0) * std::numeric_limits<double>::infinity();
        else if (r.ec != std::errc())
            return fail("bad number");
        if (!std::isfinite(v))
            return fail("number out of range");
        out = Json(v);
        return true;
    }
    bool value(Json& out, int depth) {
        if (depth > 512)
            return fail("nested too deeply");
        ws();
        if (pos >= s.size())
            return fail("unexpected end");
        const char c = s[pos];
        if (c == '{') {
            ++pos;
            out = Json::object();
            ws();
            if (pos < s.size() && s[pos] == '}') {
                ++pos;
                return true;
            }
            for (;;) {
                ws();
                if (pos >= s.size() || s[pos] != '"')
                    return fail("expected a key");
                std::string key;
                if (!string(key))
                    return false;
                ws();
                if (pos >= s.size() || s[pos] != ':')
                    return fail("expected ':'");
                ++pos;
                Json v;
                if (!value(v, depth + 1))
                    return false;
                out.set(key, std::move(v));
                ws();
                if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                if (pos < s.size() && s[pos] == '}') { ++pos; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++pos;
            out = Json::array();
            ws();
            if (pos < s.size() && s[pos] == ']') {
                ++pos;
                return true;
            }
            for (;;) {
                Json v;
                if (!value(v, depth + 1))
                    return false;
                out.push(std::move(v));
                ws();
                if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                if (pos < s.size() && s[pos] == ']') { ++pos; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') {
            std::string str;
            if (!string(str))
                return false;
            out = Json(std::move(str));
            return true;
        }
        if (c == 't') { out = Json(true); return literal("true"); }
        if (c == 'f') { out = Json(false); return literal("false"); }
        if (c == 'n') { out = Json(); return literal("null"); }
        return number(out);
    }
};
} // namespace

int Json::toInt(int fallback) const {
    if (type_ != Type::Number || !(number_ >= -2147483648.0 && number_ <= 2147483647.0))
        return fallback;
    return static_cast<int>(std::llround(number_));
}

std::int64_t Json::toInt64(std::int64_t fallback) const {
    if (type_ != Type::Number || !(std::fabs(number_) < 9.2e18))
        return fallback;
    return std::llround(number_);
}

const std::string& Json::toString() const { return type_ == Type::String ? string_ : emptyString(); }

const Json& Json::operator[](std::size_t i) const {
    return type_ == Type::Array && i < items_.size() ? items_[i] : nullJson();
}

Json& Json::push(Json v) {
    if (type_ != Type::Array) {
        *this = array();
    }
    items_.push_back(std::move(v));
    return items_.back();
}

const Json* Json::find(const std::string& key) const {
    if (type_ != Type::Object)
        return nullptr;
    for (const auto& m : members_)
        if (m.first == key)
            return &m.second;
    return nullptr;
}

const Json& Json::operator[](const std::string& key) const {
    const Json* j = find(key);
    return j ? *j : nullJson();
}

Json& Json::set(const std::string& key, Json v) {
    if (type_ != Type::Object)
        *this = object();
    for (auto& m : members_)
        if (m.first == key) {
            m.second = std::move(v);
            return m.second;
        }
    members_.emplace_back(key, std::move(v));
    return members_.back().second;
}

void Json::dumpTo(std::string& out, int indent, int level) const {
    auto newline = [&](int l) {
        if (indent <= 0)
            return;
        out += '\n';
        out.append(static_cast<std::size_t>(indent * l), ' ');
    };
    switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number: {
        if (!std::isfinite(number_)) { // not representable: null (like JavaScript)
            out += "null";
            break;
        }
        char buf[32];
        const double r = std::nearbyint(number_);
        std::to_chars_result res;
        if (r == number_ && std::fabs(r) < 1e15)
            res = std::to_chars(buf, buf + sizeof buf, static_cast<long long>(r));
        else
            res = std::to_chars(buf, buf + sizeof buf, number_); // shortest round trip
        out.append(buf, res.ptr);
        break;
    }
    case Type::String: dumpString(out, string_); break;
    case Type::Array:
        if (items_.empty()) {
            out += "[]";
            break;
        }
        out += '[';
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (i) out += ',';
            newline(level + 1);
            items_[i].dumpTo(out, indent, level + 1);
        }
        newline(level);
        out += ']';
        break;
    case Type::Object:
        if (members_.empty()) {
            out += "{}";
            break;
        }
        out += '{';
        for (std::size_t i = 0; i < members_.size(); ++i) {
            if (i) out += ',';
            newline(level + 1);
            dumpString(out, members_[i].first);
            out += indent > 0 ? ": " : ":";
            members_[i].second.dumpTo(out, indent, level + 1);
        }
        newline(level);
        out += '}';
        break;
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    if (indent > 0)
        out += '\n';
    return out;
}

bool Json::parse(const std::string& text, Json& out, std::string& error) {
    Parser p{text, 0, {}};
    std::size_t start = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xef && static_cast<unsigned char>(text[1]) == 0xbb &&
        static_cast<unsigned char>(text[2]) == 0xbf)
        start = 3; // a UTF-8 BOM
    p.pos = start;
    Json v;
    if (!p.value(v, 0)) {
        error = p.error;
        return false;
    }
    p.ws();
    if (p.pos != text.size()) {
        p.fail("trailing characters");
        error = p.error;
        return false;
    }
    out = std::move(v);
    return true;
}

} // namespace lmb::detail
