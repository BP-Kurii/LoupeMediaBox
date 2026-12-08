// RenderPool: a persistent pool of up to 8 threads that renders row bands in parallel
// (compositing, mipmaps, adjustments).

#include "render_pool.h"

#include <algorithm>
#include "thread_name.h"

namespace lmb::detail {

RenderPool& RenderPool::instance() {
    static RenderPool pool;
    return pool;
}

RenderPool::RenderPool() {
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned n = std::min(hw == 0 ? 1u : hw, 8u);
    for (unsigned i = 1; i < n; ++i)
        threads_.emplace_back([this] {
            setThreadName("lmb render");
            loop();
        });
}

RenderPool::~RenderPool() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    for (std::thread& t : threads_)
        t.join();
}

void RenderPool::run(int count, const std::function<void(int)>& job) {
    // one caller at a time: the pool has a single job. Another thread (a decoder, a
    // still job) or a nested call from inside a job does its work itself instead of
    // waiting (no deadlock, never a job overwritten while running)
    std::unique_lock<std::mutex> busy(runMutex_, std::try_to_lock);
    if (!busy.owns_lock()) {
        for (int i = 0; i < count; ++i)
            job(i);
        return;
    }
    std::unique_lock<std::mutex> lock(m_);
    job_ = &job;
    count_ = count;
    next_ = 0;
    pending_ = count;
    ++generation_;
    lock.unlock();
    cv_.notify_all();
    work();
    lock.lock();
    done_.wait(lock, [&] { return pending_ == 0; });
    job_ = nullptr;
}

void RenderPool::work() {
    for (;;) {
        int i;
        const std::function<void(int)>* job;
        {
            std::lock_guard<std::mutex> lock(m_);
            if (!job_ || next_ >= count_)
                return;
            i = next_++;
            job = job_;
        }
        (*job)(i);
        std::lock_guard<std::mutex> lock(m_);
        if (--pending_ == 0)
            done_.notify_all();
    }
}

void RenderPool::loop() {
    unsigned long seen = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] { return stop_ || generation_ != seen; });
            if (stop_)
                return;
            seen = generation_;
        }
        work();
    }
}

void parallelRows(int rows, std::size_t work, const std::function<void(int, int)>& band) {
    RenderPool& pool = RenderPool::instance();
    const int bands = static_cast<int>(std::min<std::size_t>({static_cast<std::size_t>(pool.workers() + 1), work / 1500000u + 1u,
                                                              static_cast<std::size_t>(std::max(rows, 1))}));
    if (bands <= 1) {
        band(0, rows);
        return;
    }
    const int size = (rows + bands - 1) / bands;
    pool.run(bands, [&](int i) { band(i * size, std::min(rows, (i + 1) * size)); });
}

} // namespace lmb::detail
