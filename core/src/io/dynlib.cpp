// DynamicLibrary: loads a shared library at run time (LoadLibrary / dlopen) and looks up
// its symbols. Used for FFmpeg and the audio systems.

#include "io/dynlib.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace lmb::detail {

DynamicLibrary::~DynamicLibrary() {
    if (!handle_)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle_));
#else
    dlclose(handle_);
#endif
}

bool DynamicLibrary::open(const std::vector<std::string>& names) {
    for (const std::string& name : names) {
#ifdef _WIN32
        const int n = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0);
        std::wstring w(static_cast<std::size_t>(n > 0 ? n : 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, w.data(), n);
        // no error dialogs for missing DLLs
        const UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
        handle_ = LoadLibraryW(w.c_str());
        SetErrorMode(old);
#else
        handle_ = dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        if (handle_)
            return true;
    }
    return false;
}

void* DynamicLibrary::symbol(const char* name) const {
    if (!handle_)
        return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle_), name));
#else
    return dlsym(handle_, name);
#endif
}

} // namespace lmb::detail
