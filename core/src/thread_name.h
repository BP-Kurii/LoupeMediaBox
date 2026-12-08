#pragma once

// Names the calling thread (shown by top -H, debuggers and the tests' crash
// handler; at most 15 characters on Linux). A no-op elsewhere.

#if defined(__linux__)
#  include <pthread.h>
#endif

namespace lmb::detail {

inline void setThreadName(const char* name) {
#if defined(__linux__)
    pthread_setname_np(pthread_self(), name);
#else
    (void)name;
#endif
}

} // namespace lmb::detail
