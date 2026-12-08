#pragma once

// Property<T>: gives the spec's assignment syntax
//
//   box.zoom.offsetX = 100;
//   double f = box.zoom.factor;
//
// while every write still goes through the owner's setter (validation,
// clamping, redraw, events). The value itself lives in the owner; the
// property only holds a getter and a setter.
//
// Properties cannot be copied or moved: `auto f = box.zoom.factor;` does not
// compile, write `double f = box.zoom.factor;` or `auto f = box.zoom.factor.get();`.

#include <functional>
#include <type_traits>
#include <utility>

namespace lmb {

template <typename T>
class Property {
public:
    using Getter = std::function<const T&()>;
    using Setter = std::function<void(const T&)>;

    Property(Getter getter, Setter setter) : get_(std::move(getter)), set_(std::move(setter)) {}

    Property(const Property&) = delete;
    Property(Property&&) = delete;

    // Copies the *value* of another property (`a.zoom.factor = b.zoom.factor;`).
    Property& operator=(const Property& other) {
        set(other.get());
        return *this;
    }
    Property& operator=(const T& value) {
        set(value);
        return *this;
    }

    const T& get() const { return get_(); }
    void set(const T& value) { set_(value); }

    operator const T&() const { return get(); }

    // `layer.blendMode == BlendMode::Normal`: GCC/Clang find the built-in enum comparison
    // through the conversion above, MSVC does not for scoped enums. (!= is rewritten from ==.)
    friend bool operator==(const Property& p, const T& v) requires std::is_enum_v<T> { return p.get() == v; }

    template <typename U = T, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    Property& operator+=(const U& v) { set(static_cast<T>(get() + v)); return *this; }
    template <typename U = T, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    Property& operator-=(const U& v) { set(static_cast<T>(get() - v)); return *this; }
    template <typename U = T, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    Property& operator*=(const U& v) { set(static_cast<T>(get() * v)); return *this; }
    template <typename U = T, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    Property& operator/=(const U& v) { set(static_cast<T>(get() / v)); return *this; }

private:
    Getter get_;
    Setter set_;
};

} // namespace lmb
