#pragma once

// Minimal XML reader for SVG: elements, attributes, character data, CDATA,
// comments, processing instructions and DOCTYPE (skipped), predefined and
// numeric entities. Namespace prefixes are kept in the names ("xlink:href").

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lmb::detail::xml {

struct Node {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<std::unique_ptr<Node>> children; // elements and "#text" nodes, in document order
    std::string text; // all character data directly inside this element (for "#text": its text)
    Node* parent = nullptr;

    const std::string* attribute(std::string_view key) const;
};

// Returns the root element, or nullptr with `error` set.
std::unique_ptr<Node> parse(std::string_view text, std::string& error);

} // namespace lmb::detail::xml
