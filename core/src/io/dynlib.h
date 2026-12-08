#pragma once

// Loading shared libraries at runtime (FFmpeg, audio backends): dlopen on
// POSIX, LoadLibrary on Windows (its search includes PATH).

#include <string>
#include <vector>

namespace lmb::detail {

class DynamicLibrary {
public:
    DynamicLibrary() = default;
    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;
    DynamicLibrary(DynamicLibrary&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    ~DynamicLibrary();

    // Tries the names in order (file names or paths); true when one loaded.
    bool open(const std::vector<std::string>& names);
    bool isOpen() const { return handle_ != nullptr; }
    void* symbol(const char* name) const;

private:
    void* handle_ = nullptr;
};

} // namespace lmb::detail
