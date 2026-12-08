// HoverPreview: the picture shown above the timeline while the mouse hovers it. A worker
// thread with its own decoders finds the frame (the keyframe before it, or exact), caches
// the results and never uses the GPU.

#include "hover_preview.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cmath>

#include "box_impl.h"
#include "image_access.h"
#include "media/media_decoder.h"
#include "thread_name.h"

namespace lmb::detail {

namespace {
constexpr std::size_t kCacheBytes = std::size_t{64} << 20;
std::atomic<int> g_lagForTests{0};
} // namespace

void HoverPreview::setLagForTests(int ms) { g_lagForTests = ms; }

HoverPreview::~HoverPreview() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
        ++requestSerial_; // (a running decode stops at its next frame)
    }
    cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

long long HoverPreview::frameKey(const Video& v) {
    if (v.times && !v.times->empty()) { // the frame containing local
        const auto it = std::upper_bound(v.times->begin(), v.times->end(), v.local + 1e-6);
        return static_cast<long long>(it - v.times->begin()) - 1;
    }
    return static_cast<long long>(std::floor((v.local + 1e-6) / std::max(v.frameDuration, 1e-3)));
}

namespace {
long long keyframeKey(double pts) { return -(std::llround(pts * 1000.0) + 1); } // (negative: apart from frame numbers)
} // namespace

const std::pair<std::string, long long>* HoverPreview::entryFor(const Video& v) const {
    thread_local std::pair<std::string, long long> key;
    if (v.exact) {
        key = {v.path, frameKey(v)};
    } else {
        const auto r = resolved_.find({v.path, frameKey(v)});
        if (r == resolved_.end())
            return nullptr;
        key = {v.path, r->second};
    }
    return cache_.count(key) ? &key : nullptr;
}

std::shared_ptr<const Image> HoverPreview::find(const Video& v) const {
    std::lock_guard<std::mutex> lock(m_);
    const auto* key = entryFor(v);
    return key ? cache_.find(*key)->second.image : nullptr;
}

void HoverPreview::request(std::vector<Video> videos, int maxSide) {
    {
        std::lock_guard<std::mutex> lock(m_);
        std::erase_if(videos, [&](const Video& v) { return entryFor(v) != nullptr; });
        // the same as the newest request (a repaint asking again): let it run on
        std::vector<std::pair<std::string, long long>> asked;
        for (const Video& v : videos)
            asked.emplace_back(v.path, frameKey(v) * 2 + (v.exact ? 1 : 0));
        if (asked == asked_ && (working_ || !pending_.empty()))
            return;
        asked_ = std::move(asked);
        pending_ = std::move(videos);
        maxSide_ = std::max(16, maxSide);
        ++requestSerial_;
        if (!worker_.joinable() && !pending_.empty())
            worker_ = std::thread([this] {
                setThreadName("lmb preview");
                run();
            });
    }
    cv_.notify_all();
}

bool HoverPreview::busy() const {
    std::lock_guard<std::mutex> lock(m_);
    return working_ || !pending_.empty();
}

std::uint64_t HoverPreview::serial() const {
    std::lock_guard<std::mutex> lock(m_);
    return serial_;
}

void HoverPreview::run() {
    struct Open {
        std::unique_ptr<VideoDecoder> dec;
        double lastPts = -1e9; // the last frame decoded (continue instead of seeking when just ahead)
        std::uint64_t used = 0;
    };
    std::map<std::string, Open> decoders; // a few files at a time
    std::uint64_t useCounter = 0;
    const auto acquire = [](int w, int h) { return ImageAccess::padded(w, h, 256); };
    for (;;) {
        std::vector<Video> work;
        std::uint64_t mine = 0;
        int maxSide = 160;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] { return stop_ || !pending_.empty(); });
            if (stop_)
                return;
            work = std::move(pending_);
            pending_.clear();
            mine = requestSerial_;
            maxSide = maxSide_;
            working_ = true;
        }
        if (const int lag = g_lagForTests.load(); lag > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(lag));
        auto superseded = [&] {
            std::lock_guard<std::mutex> lock(m_);
            return stop_ || requestSerial_ != mine;
        };
        for (const Video& v : work) {
            if (superseded())
                break;
            Open& o = decoders[v.path];
            o.used = ++useCounter;
            if (!o.dec) {
                VideoInfo info;
                std::string error;
                o.dec = openVideoDecoder(v.path, info, error, HardwareDecoding::Off); // never the GPU
                if (!o.dec || !info.hasVideo) {
                    decoders.erase(v.path);
                    continue;
                }
                if (v.times)
                    o.dec->setFrameTimes(v.times);
                o.lastPts = -1e9;
            }
            if (decoders.size() > 4) { // close the least recently used
                auto oldest = std::min_element(decoders.begin(), decoders.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
                if (oldest->first != v.path)
                    decoders.erase(oldest);
            }
            const double fd = std::max(v.frameDuration, 1e-3);
            Image frame;
            bool got = false;
            double framePts = 0;
            if (!v.exact) { // the keyframe at or before: one seek, one frame (the program backend seeks exactly anyway)
                o.dec->seekToKeyframe(std::max(0.0, v.local));
                o.lastPts = -1e9;
                Image img;
                if (o.dec->decodeNext(img, framePts, -1e300, acquire) == 1) {
                    frame = std::move(img);
                    got = true;
                }
            }
            // exact: just ahead of the last frame: decode on; else seek (to the keyframe before, then up to it)
            if (v.exact && !(v.local > o.lastPts && v.local - o.lastPts < 1.0)) {
                o.dec->seekTo(std::max(0.0, v.local));
                o.lastPts = -1e9;
            }
            for (int guard = 0; v.exact && guard < 2000; ++guard) {
                if (superseded())
                    break;
                Image img;
                double pts = 0;
                const int r = o.dec->decodeNext(img, pts, v.local - fd * 0.5, acquire);
                if (r != 1) {
                    o.lastPts = -1e9; // (at the end: seek next time)
                    break;
                }
                o.lastPts = pts;
                frame = std::move(img);
                got = true;
                if (pts + fd > v.local + 1e-6) // the frame containing local (or the first after it)
                    break;
            }
            if (!got || frame.isNull())
                continue;
            while (frame.width() / 2 >= 2 * maxSide && frame.height() > 2) // small enough to keep many
                frame = halveImage(frame);
            if (frame.width() > 2 * maxSide || frame.stride() != frame.width() * 4) { // (a plain copy, no padding)
                Image copy(frame.width(), frame.height());
                for (int y = 0; y < frame.height(); ++y)
                    std::copy_n(frame.scanLine(y), static_cast<std::size_t>(frame.width()) * 4u, copy.scanLine(y));
                frame = std::move(copy);
            }
            auto shared = std::make_shared<const Image>(std::move(frame));
            const std::size_t size = static_cast<std::size_t>(shared->stride()) * static_cast<std::size_t>(shared->height());
            std::lock_guard<std::mutex> lock(m_);
            const std::pair<std::string, long long> key{v.path, v.exact ? frameKey(v) : keyframeKey(framePts)};
            if (!v.exact) {
                if (resolved_.size() > 200000)
                    resolved_.clear(); // (only a shortcut; rebuilt by new requests)
                resolved_[{v.path, frameKey(v)}] = key.second;
            }
            if (cache_.count(key)) {
                ++serial_; // (another request resolved to a keyframe already there)
                continue;
            }
            lru_.push_front(key);
            cache_[key] = {shared, lru_.begin()};
            bytes_ += size;
            while (bytes_ > kCacheBytes && lru_.size() > 1) {
                const auto last = lru_.back();
                const auto it = cache_.find(last);
                bytes_ -= static_cast<std::size_t>(it->second.image->stride()) * static_cast<std::size_t>(it->second.image->height());
                cache_.erase(it);
                lru_.pop_back();
            }
            ++serial_;
        }
        std::lock_guard<std::mutex> lock(m_);
        working_ = false;
    }
}

} // namespace lmb::detail
