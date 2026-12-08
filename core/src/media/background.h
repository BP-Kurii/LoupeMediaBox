#pragma once

// Work split for the background jobs (enhanced stills, deblurring): a few
// threads of their own, because the render pool belongs to the main thread.

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>
#include "thread_name.h"

namespace lmb::detail {

// Runs f(i) for i in [0, n) on up to 4 threads (the caller helps).
template <class F>
void parallelFor(int n, F f) {
    const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 4);
    std::atomic<int> next{0};
    auto work = [&] {
        for (int i; (i = next++) < n;)
            f(i);
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < std::min(threads, n); ++t)
        pool.emplace_back([&] {
            setThreadName("lmb still pool");
            work();
        });
    work();
    for (std::thread& t : pool)
        t.join();
}

} // namespace lmb::detail
