#pragma once

// Frame previews over the control panel's timeline (controlPanel.hoverPreview):
// small pictures of video frames at the hovered time, decoded on one worker
// thread with decoders of its own (never the GPU), the latest request winning
// (an older decode stops between frames). Thumbnails are cached by frame
// (about 64 MB). Animations need none of this: their frames are in memory.

#include <condition_variable>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "lmb/image.h"

namespace lmb::detail {

class HoverPreview {
public:
    struct Video {
        std::string path;
        double local = 0;          // seconds in the video
        double frameDuration = 0.04;
        std::shared_ptr<const std::vector<double>> times; // frame start times (VFR), may be null
        bool exact = false;        // the frame itself; false: the keyframe at or before it (fast)
    };

    HoverPreview() = default;
    ~HoverPreview(); // stops and joins the worker
    HoverPreview(const HoverPreview&) = delete;
    HoverPreview& operator=(const HoverPreview&) = delete;

    // The cached thumbnail (decoded orientation, at most ~2 x maxSide wide), else null.
    std::shared_ptr<const Image> find(const Video& v) const;
    // Asks for these frames (replaces the previous request); cached ones are skipped.
    void request(std::vector<Video> videos, int maxSide);
    bool busy() const;                   // a request is being worked on
    // Tests: the worker waits this long (ms) before each request (a slow 5.3K decode).
    static void setLagForTests(int ms);
    std::uint64_t serial() const;        // bumps whenever a thumbnail arrives

private:
    static long long frameKey(const Video& v);
    // the cache entry for a request (locked): exact frames by frame number, keyframes by
    // their own time (several requests resolve to the same keyframe)
    const std::pair<std::string, long long>* entryFor(const Video& v) const;
    void run();
    struct Entry {
        std::shared_ptr<const Image> image;
        std::list<std::pair<std::string, long long>>::iterator lru;
    };
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread worker_;
    bool stop_ = false;
    bool working_ = false;
    std::vector<Video> pending_;
    std::vector<std::pair<std::string, long long>> asked_; // what the newest request wants (frame keys)
    int maxSide_ = 160;
    std::uint64_t requestSerial_ = 0;   // the newest request
    std::uint64_t serial_ = 0;          // thumbnails delivered
    std::map<std::pair<std::string, long long>, Entry> cache_;
    std::map<std::pair<std::string, long long>, long long> resolved_; // (path, frame) -> keyframe entry
    std::list<std::pair<std::string, long long>> lru_; // front = newest
    std::size_t bytes_ = 0;
};

} // namespace lmb::detail
