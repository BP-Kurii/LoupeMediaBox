// AsyncRaster: renders a raster (a zoomed vector region) on a worker thread. The newest
// request wins; the box polls with take() on its ticks.

#include "async_raster.h"

#include <thread>

namespace lmb::detail {

struct AsyncRaster::State {
    std::mutex m;
    bool running = false, arrived = false;
    Key runningKey, nextKey, doneKey;
    bool hasNext = false, hasDone = false;
    Render next;
    Image done;
};

AsyncRaster::AsyncRaster() : s_(std::make_shared<State>()) {}

AsyncRaster::~AsyncRaster() {
    std::lock_guard<std::mutex> lock(s_->m);
    s_->hasNext = false; // (a running job finishes on its own and drops its result)
    s_->next = nullptr;
}

bool AsyncRaster::take(const Key& key, Image& out) {
    std::lock_guard<std::mutex> lock(s_->m);
    if (!s_->hasDone || !(s_->doneKey == key))
        return false;
    out = std::move(s_->done);
    s_->done = Image();
    s_->hasDone = false;
    return true;
}

bool AsyncRaster::request(const Key& key, Render render) {
    std::lock_guard<std::mutex> lock(s_->m);
    if ((s_->running && s_->runningKey == key) || (s_->hasDone && s_->doneKey == key) || (s_->hasNext && s_->nextKey == key))
        return false;
    s_->nextKey = key;
    s_->next = std::move(render);
    s_->hasNext = true;
    if (s_->running)
        return true; // (the worker picks it up when its job is done)
    s_->running = true;
    std::thread([state = s_] {
        for (;;) {
            Render job;
            Key k;
            {
                std::lock_guard<std::mutex> guard(state->m);
                if (!state->hasNext) {
                    state->running = false;
                    return;
                }
                job = std::move(state->next);
                k = state->nextKey;
                state->hasNext = false;
                state->runningKey = k;
            }
            Image img = job ? job() : Image();
            std::lock_guard<std::mutex> guard(state->m);
            state->done = std::move(img);
            state->doneKey = k;
            state->hasDone = true;
            state->arrived = true;
        }
    }).detach();
    return true;
}

bool AsyncRaster::pending() const {
    std::lock_guard<std::mutex> lock(s_->m);
    return s_->running || s_->hasNext || s_->hasDone;
}

bool AsyncRaster::arrived() {
    std::lock_guard<std::mutex> lock(s_->m);
    const bool a = s_->arrived;
    s_->arrived = false;
    return a;
}

} // namespace lmb::detail
