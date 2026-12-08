// A small XML parser for SVG: elements, attributes, text, entities, CDATA.

#include "svg/xml.h"

#include <cstdint>

namespace lmb::detail::xml {

const std::string* Node::attribute(std::string_view key) const {
    for (const auto& [k, v] : attributes)
        if (k == key)
            return &v;
    return nullptr;
}

namespace {

constexpr int kMaxDepth = 256;

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool isNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
           c == ':' || static_cast<unsigned char>(c) >= 0x80;
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        cp = 0xFFFD;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Replaces entities; unknown named entities are kept literally.
std::string decode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const std::size_t semi = s.find(';', i);
        if (semi == std::string_view::npos || semi - i > 12) {
            out += '&';
            continue;
        }
        const std::string_view name = s.substr(i + 1, semi - i - 1);
        if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name == "amp") out += '&';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else if (name.size() > 1 && name[0] == '#') {
            std::uint32_t cp = 0;
            const bool hex = name[1] == 'x' || name[1] == 'X';
            bool ok = name.size() > (hex ? 2u : 1u);
            for (std::size_t k = hex ? 2 : 1; k < name.size() && ok; ++k) {
                const char c = name[k];
                int d = -1;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (hex && c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (hex && c >= 'A' && c <= 'F') d = c - 'A' + 10;
                ok = d >= 0 && cp < 0x110000;
                cp = cp * (hex ? 16u : 10u) + static_cast<std::uint32_t>(d);
            }
            if (!ok) {
                out += '&';
                continue;
            }
            appendUtf8(out, cp);
        } else {
            out += '&';
            continue;
        }
        i = semi;
    }
    return out;
}

class Parser {
public:
    Parser(std::string_view t, std::string& error) : t_(t), error_(error) {}

    std::unique_ptr<Node> run() {
        std::unique_ptr<Node> root;
        std::vector<Node*> stack;
        while (pos_ < t_.size()) {
            if (t_[pos_] != '<') {
                const std::size_t lt = t_.find('<', pos_);
                const std::size_t end = lt == std::string_view::npos ? t_.size() : lt;
                if (!stack.empty())
                    addText(*stack.back(), decode(t_.substr(pos_, end - pos_)));
                pos_ = end;
                continue;
            }
            if (starts("<!--")) {
                if (!skipPast("-->"))
                    return fail("unterminated comment");
            } else if (starts("<![CDATA[")) {
                const std::size_t end = t_.find("]]>", pos_ + 9);
                if (end == std::string_view::npos)
                    return fail("unterminated CDATA");
                if (!stack.empty())
                    addText(*stack.back(), std::string(t_.substr(pos_ + 9, end - pos_ - 9)));
                pos_ = end + 3;
            } else if (starts("<?")) {
                if (!skipPast("?>"))
                    return fail("unterminated processing instruction");
            } else if (starts("<!")) { // DOCTYPE, possibly with an internal subset [...]
                int depth = 0;
                for (; pos_ < t_.size(); ++pos_) {
                    if (t_[pos_] == '[') ++depth;
                    else if (t_[pos_] == ']') --depth;
                    else if (t_[pos_] == '>' && depth <= 0) break;
                }
                ++pos_;
            } else if (starts("</")) {
                pos_ += 2;
                const std::string name = readName();
                skipSpace();
                if (pos_ >= t_.size() || t_[pos_] != '>')
                    return fail("malformed end tag");
                ++pos_;
                if (stack.empty() || stack.back()->name != name)
                    return fail("mismatched end tag </" + name + ">");
                stack.pop_back();
                if (stack.empty())
                    return root; // anything after the root element is ignored
            } else {
                ++pos_;
                auto node = std::make_unique<Node>();
                node->name = readName();
                if (node->name.empty())
                    return fail("malformed start tag");
                bool selfClosing = false;
                for (;;) {
                    skipSpace();
                    if (pos_ >= t_.size())
                        return fail("unterminated start tag");
                    if (t_[pos_] == '>') {
                        ++pos_;
                        break;
                    }
                    if (starts("/>")) {
                        pos_ += 2;
                        selfClosing = true;
                        break;
                    }
                    std::string key = readName();
                    if (key.empty())
                        return fail("malformed attribute");
                    skipSpace();
                    if (pos_ >= t_.size() || t_[pos_] != '=')
                        return fail("attribute without value");
                    ++pos_;
                    skipSpace();
                    if (pos_ >= t_.size() || (t_[pos_] != '"' && t_[pos_] != '\''))
                        return fail("unquoted attribute value");
                    const char q = t_[pos_++];
                    const std::size_t end = t_.find(q, pos_);
                    if (end == std::string_view::npos)
                        return fail("unterminated attribute value");
                    node->attributes.emplace_back(std::move(key), decode(t_.substr(pos_, end - pos_)));
                    pos_ = end + 1;
                }
                Node* raw = node.get();
                if (stack.empty()) {
                    if (root)
                        return fail("more than one root element");
                    root = std::move(node);
                } else {
                    if (stack.size() >= kMaxDepth)
                        return fail("elements nested too deeply");
                    raw->parent = stack.back();
                    stack.back()->children.push_back(std::move(node));
                }
                if (!selfClosing)
                    stack.push_back(raw);
                else if (stack.empty())
                    return root;
            }
        }
        if (!root)
            return fail("no root element");
        if (!stack.empty())
            return fail("unexpected end of document");
        return root;
    }

private:
    // character data: appended to the element's text and kept in document order as a "#text" child
    static void addText(Node& parent, std::string text) {
        if (text.empty())
            return;
        parent.text += text;
        if (!parent.children.empty() && parent.children.back()->name == "#text") {
            parent.children.back()->text += text;
            return;
        }
        auto n = std::make_unique<Node>();
        n->name = "#text";
        n->text = std::move(text);
        n->parent = &parent;
        parent.children.push_back(std::move(n));
    }

    bool starts(std::string_view s) const { return t_.substr(pos_, s.size()) == s; }
    bool skipPast(std::string_view s) {
        const std::size_t end = t_.find(s, pos_);
        if (end == std::string_view::npos)
            return false;
        pos_ = end + s.size();
        return true;
    }
    void skipSpace() {
        while (pos_ < t_.size() && isSpace(t_[pos_]))
            ++pos_;
    }
    std::string readName() {
        const std::size_t start = pos_;
        while (pos_ < t_.size() && isNameChar(t_[pos_]))
            ++pos_;
        return std::string(t_.substr(start, pos_ - start));
    }
    std::unique_ptr<Node> fail(std::string msg) {
        error_ = "xml: " + msg;
        return nullptr;
    }

    std::string_view t_;
    std::string& error_;
    std::size_t pos_ = 0;
};

} // namespace

std::unique_ptr<Node> parse(std::string_view text, std::string& error) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") // UTF-8 BOM
        text.remove_prefix(3);
    return Parser(text, error).run();
}

} // namespace lmb::detail::xml
