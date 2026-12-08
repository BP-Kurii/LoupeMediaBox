#pragma once

// A small persistent thread pool (max 8 threads) for row bands: the renderer
// and the mipmap downscaling. Cheap work stays on the calling thread.

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace lmb::detail {

class RenderPool {
public:
    static RenderPool& instance();
    int workers() const { return static_cast<int>(threads_.size()); }
    // Runs job(0 .. count-1), the calling thread helps; returns when all are done.
    // Safe from any thread: while the pool runs another caller's job, the work is
    // done on the calling thread.
    void run(int count, const std::function<void(int)>& job);

private:
    RenderPool();
    ~RenderPool();
    void work();
    void loop();
    std::vector<std::thread> threads_;
    std::mutex m_;
    std::mutex runMutex_; // held by the caller whose job the pool runs
    std::condition_variable cv_, done_;
    const std::function<void(int)>* job_ = nullptr;
    int count_ = 0, next_ = 0, pending_ = 0;
    unsigned long generation_ = 0;
    bool stop_ = false;
};

// Splits rows [0, rows) into bands for the pool; `work` estimates the cost
// (about pixels x operations): below ~1.5 M everything runs on the caller.
void parallelRows(int rows, std::size_t work, const std::function<void(int, int)>& band);

} // namespace lmb::detail
