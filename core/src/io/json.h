#pragma once

// Own small JSON (RFC 8259) value, parser and writer (the .lmb manifest).
// Objects keep their key order (stable, readable output). Numbers are doubles
// (integers exact up to 2^53: frame numbers, sizes); the writer prints the
// shortest form that reads back to the same double.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lmb::detail {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int v) : type_(Type::Number), number_(v) {}
    Json(std::int64_t v) : type_(Type::Number), number_(static_cast<double>(v)) {}
    Json(double v) : type_(Type::Number), number_(v) {}
    Json(const char* s) : type_(Type::String), string_(s) {}
    Json(std::string s) : type_(Type::String), string_(std::move(s)) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    // with a fallback when the type doesn't match
    bool toBool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    double toNumber(double fallback = 0.0) const { return type_ == Type::Number ? number_ : fallback; }
    int toInt(int fallback = 0) const;
    std::int64_t toInt64(std::int64_t fallback = 0) const;
    const std::string& toString() const; // "" when not a string
    std::string toString(const std::string& fallback) const { return isString() ? string_ : fallback; }

    // arrays
    std::size_t size() const { return type_ == Type::Array ? items_.size() : members_.size(); }
    const Json& operator[](std::size_t i) const; // null outside
    Json& push(Json v);                          // makes it an array
    const std::vector<Json>& items() const { return items_; }

    // objects
    bool has(const std::string& key) const { return find(key) != nullptr; }
    const Json* find(const std::string& key) const;
    const Json& operator[](const std::string& key) const; // null when missing
    Json& set(const std::string& key, Json v);           // makes it an object; replaces
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }

    // Pretty-printed with `indent` spaces (0: one line).
    std::string dump(int indent = 2) const;
    // Fails on syntax errors, more than 512 levels of nesting, invalid UTF-16 escapes.
    static bool parse(const std::string& text, Json& out, std::string& error);

private:
    void dumpTo(std::string& out, int indent, int level) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

} // namespace lmb::detail
