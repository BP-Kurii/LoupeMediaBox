// FfmpegSource: a video layer's frames. A worker thread decodes ahead into a small queue,
// seeks frame-exactly, decodes at a reduced size while the view is zoomed out, and
// indexes variable frame rates.

#include "media/ffmpeg_source.h"
#include "image_access.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include "thread_name.h"


namespace lmb::detail {

namespace {
constexpr std::size_t kMaxQueueFrames = 8;
constexpr std::size_t kMaxQueueBytes = std::size_t{96} << 20;
constexpr double kSeekAheadLimit = 1.0; // seconds: further ahead of the decoded frames, seek instead of decoding through
} // namespace

std::unique_ptr<FfmpegSource> FfmpegSource::open(const std::string& pathUtf8, std::string& error, HardwareDecoding hw) {
    std::unique_ptr<FfmpegSource> s(new FfmpegSource());
    s->path_ = pathUtf8;
    VideoInfo info;
    s->decoder_ = openVideoDecoder(pathUtf8, info, error, hw);
    if (!s->decoder_)
        return nullptr;
    s->hasVideo_ = info.hasVideo;
    s->duration_ = info.duration;
    s->frameDuration_ = info.frameDuration;
    if (s->hasVideo_) {
        // the first frame right away, so the layer has its size and picture after loading
        Decoded first;
        if (s->decoder_->decodeNext(first.image, first.pts, -1e300, [p = s.get()](int w, int h) { return p->acquire(w, h); }) != 1) {
            error = "ffmpeg: no decodable video frame";
            return nullptr;
        }
        s->hwDecoded_ = s->decoder_->hardwareDecoded();
        s->bits_ = s->decoder_->sourceBits();
        s->current_ = std::move(first.image);
        s->fullSize_ = s->current_.size();
        s->currentPts_ = first.pts;
        s->decodedUpTo_ = first.pts;
        ++s->serial_;
        if (s->duration_ <= 0)
            s->duration_ = s->currentPts_ + s->frameDuration_;
        s->worker_ = std::thread([p = s.get()] {
            setThreadName("lmb decode");
            p->run();
        });
        s->indexer_ = std::thread([p = s.get()] {
            setThreadName("lmb index");
            p->buildIndex();
        });
    } else {
        s->decoder_.reset(); // audio only: the duration is all the timeline needs
    }
    s->audio_ = AudioStream::open(pathUtf8); // own decoder for the audio track, if there is one
    if (s->audio_ && !s->hasVideo_)
        s->duration_ = std::max(s->duration_, s->audio_->duration());
    return s;
}

FfmpegSource::~FfmpegSource() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    indexStop_ = true;
    cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
    if (indexer_.joinable())
        indexer_.join();
}

void FfmpegSource::buildIndex() {
    std::vector<double> times = indexVideoFrames(path_, indexStop_);
    if (times.size() < 2)
        return; // unknown: the frame grid stays
    std::lock_guard<std::mutex> lock(m_);
    frameTimes_ = std::make_shared<const std::vector<double>>(std::move(times));
    newFrameTimes_ = true;
    cv_.notify_all();
}

double FfmpegSource::frameStartLocked(double t) const {
    if (frameTimes_) {
        const std::vector<double>& ft = *frameTimes_;
        const auto it = std::upper_bound(ft.begin(), ft.end(), t + 1e-6);
        return it == ft.begin() ? ft.front() : *(it - 1);
    }
    return std::floor(t / frameDuration_ + 1e-6) * frameDuration_;
}

double FfmpegSource::frameEndLocked(double t) const {
    if (frameTimes_) {
        const std::vector<double>& ft = *frameTimes_;
        const auto it = std::upper_bound(ft.begin(), ft.end(), t + 1e-6);
        return it == ft.end() ? std::max(duration_, ft.back() + frameDuration_) : *it;
    }
    return (std::floor(t / frameDuration_ + 1e-6) + 1) * frameDuration_;
}

void FfmpegSource::setHardwareDecoding(HardwareDecoding mode) {
    if (!hasVideo_)
        return;
    {
        std::lock_guard<std::mutex> lock(m_);
        switchRequested_ = true;
        switchTo_ = mode;
    }
    cv_.notify_all();
}

std::shared_ptr<DeepImage> FfmpegSource::deepBuffer() {
    // A pooled frame only the pool holds is free: the queue, the shown frame and the
    // layer got theirs under m_ (frameInto), so nobody can take it back meanwhile.
    for (const auto& d : deepPool_)
        if (d.use_count() == 1)
            return d;
    auto d = std::make_shared<DeepImage>();
    if (deepPool_.size() < 6)
        deepPool_.push_back(d);
    return d;
}

void FfmpegSource::setDeep(bool on) {
    if (!hasVideo_ || on == deepWanted_)
        return;
    deepWanted_ = on;
    if (!on) {
        shownDeep_.reset();
        std::lock_guard<std::mutex> lock(m_);
        deepPool_.clear(); // (the memory goes once the layer lets go of its frame)
        return;            // the next frames come without; nothing to decode again
    }
    if (bits_ <= 8)
        return;
    {
        std::lock_guard<std::mutex> lock(m_);
        // the shown frame again, now with its 16-bit copy (also while paused)
        seekRequested_ = true;
        seekTarget_ = currentPts_ >= 0 ? currentPts_ : lastRequest_;
        ++seeksStarted_;
    }
    cv_.notify_all();
}

void FfmpegSource::setOutputLevel(int level, bool refreshShown) {
    level = std::clamp(level, 0, 6);
    if (!hasVideo_ || level == outLevel_)
        return;
    const int before = outLevel_.exchange(level);
    if (!refreshShown) {
        if (level < before) { // finer: the queued frames again (the decoder kept their sources)
            {
                std::lock_guard<std::mutex> lock(m_);
                refine_ = true;
            }
            cv_.notify_all();
        }
        return; // the next frames come at the new level
    }
    if (level >= shownLevel_)
        return;
    {
        std::lock_guard<std::mutex> lock(m_);
        // the shown frame again, with more pixels (paused, zoomed in)
        seekRequested_ = true;
        seekTarget_ = currentPts_ >= 0 ? currentPts_ : lastRequest_;
        ++seeksStarted_;
    }
    cv_.notify_all();
}

Image FfmpegSource::acquire(int width, int height) {
    // swscale's SIMD paths round the row width up and write past the end of
    // the last row (600 px wide: 32 bytes), so every frame buffer has padding.
    constexpr std::size_t kSwsPadding = 256;
    {
        std::lock_guard<std::mutex> lock(m_); // a buffer the layer handed back (no allocation, no clearing)
        if (!spare_.empty() && spare_.back().width() == width && spare_.back().height() == height &&
            ImageAccess::padding(spare_.back()) >= kSwsPadding) {
            Image img = std::move(spare_.back());
            spare_.pop_back();
            return img;
        }
    }
    return ImageAccess::padded(width, height, kSwsPadding);
}

void FfmpegSource::run() {
    double dropBefore = -1e300;
    for (;;) {
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [&] {
                return stop_ || seekRequested_ || switchRequested_ || newFrameTimes_ || refine_ ||
                       (!eof_ && queue_.size() < kMaxQueueFrames && queueBytes_ < kMaxQueueBytes);
            });
            if (stop_)
                return;
            if (newFrameTimes_) {
                newFrameTimes_ = false;
                if (decoder_->setFrameTimes(frameTimes_) && !seekRequested_) {
                    // the queued frames had counted times: decode again from the shown time
                    seekRequested_ = true;
                    seekTarget_ = lastRequest_;
                }
                continue;
            }
            if (switchRequested_) {
                switchRequested_ = false;
                const HardwareDecoding mode = switchTo_;
                const double resume = decodedUpTo_; // the newest frame the queue / layer has
                lock.unlock();
                VideoInfo info;
                std::string error;
                std::unique_ptr<VideoDecoder> d = openVideoDecoder(path_, info, error, mode);
                if (d && info.hasVideo) { // else keep the old decoder
                    decoder_ = std::move(d); // the old one (and its GPU memory) goes now
                    lock.lock();
                    decoder_->setFrameTimes(frameTimes_);
                    lock.unlock();
                    hwDecoded_ = decoder_->hardwareDecoded();
                    if (resume >= 0) {
                        decoder_->seekTo(resume + frameDuration_);
                        dropBefore = resume + frameDuration_ * 0.5;
                    }
                }
                lock.lock();
                ++switchesDone_;
                continue; // a seek requested meanwhile comes next
            }
            if (refine_ && !seekRequested_ && !switchRequested_) {
                refine_ = false;
                refining_ = true;
                refineQueue(lock);
                refining_ = false;
                continue;
            }
            if (seekRequested_) {
                refine_ = false;
                seekRequested_ = false;
                seeking_ = true;
                eof_ = false;
                queue_.clear();
                queueBytes_ = 0;
                const double target = seekTarget_;
                // frames that end before the target are skipped (decoded, not converted);
                // the frame whose interval contains the target is kept
                if (frameTimes_) {
                    const std::vector<double>& ft = *frameTimes_;
                    const auto it = std::upper_bound(ft.begin(), ft.end(), target + 1e-6);
                    const std::size_t j = static_cast<std::size_t>(it - ft.begin());
                    dropBefore = j <= 1 ? -1e300 : (ft[j - 2] + ft[j - 1]) / 2; // between that frame and the one before
                } else {
                    dropBefore = target - frameDuration_ * 0.999;
                }
                lock.unlock();
                decoder_->seekTo(target);
                continue;
            }
        }
        Decoded d;
        DeepImage* deepOut = nullptr;
        if (deepWanted_ && bits_ > 8) {
            {
                std::lock_guard<std::mutex> lock(m_);
                d.deep = deepBuffer();
            }
            deepOut = d.deep.get();
        }
        const int level = outLevel_;
        const bool reducing = decoder_->setOutputLevel(level); // (a backend without it gives full frames)
        const int r = decoder_->decodeNext(d.image, d.pts, dropBefore, [this](int w, int h) { return acquire(w, h); }, deepOut);
        if (d.deep && d.deep->isNull())
            d.deep.reset();
        hwDecoded_ = decoder_->hardwareDecoded();
        std::lock_guard<std::mutex> lock(m_);
        if (seekRequested_ || stop_ || switchRequested_)
            continue; // superseded (after a switch the new decoder decodes it again)
        if (r != 1) {
            eof_ = true;
            seeking_ = false;
            continue;
        }
        dropBefore = -1e300;
        seeking_ = false;
        d.level = reducing ? level : 0;
        if (d.level > outLevel_)
            refine_ = true; // (zoomed in while it was converted)
        decodedUpTo_ = d.pts;
        queueBytes_ += d.bytes();
        queue_.push_back(std::move(d));
    }
}

void FfmpegSource::refineQueue(std::unique_lock<std::mutex>& lock) {
    const int level = outLevel_;
    std::vector<double> todo; // the next shown first
    for (const Decoded& d : queue_)
        if (d.level > level)
            todo.push_back(d.pts);
    for (const double pts : todo) {
        lock.unlock();
        Image img;
        const bool ok = decoder_->setOutputLevel(level) && decoder_->convertAgain(pts, img, [this](int w, int h) { return acquire(w, h); });
        lock.lock();
        if (!ok || stop_ || seekRequested_ || switchRequested_ || refine_)
            return; // (not kept / superseded; a newer level comes round again)
        for (Decoded& d : queue_)
            if (d.pts == pts) { // (still queued)
                queueBytes_ -= d.bytes();
                d.image = std::move(img);
                d.deep.reset();
                d.level = level;
                queueBytes_ += d.bytes();
                break;
            }
    }
}

bool FfmpegSource::frameInto(double t, long& index, Image& target) {
    if (!hasVideo_)
        return false;
    bool changed = false;
    const double eps = frameDuration_ * 0.01 + 1e-6;
    {
        std::lock_guard<std::mutex> lock(m_);
        lastRequest_ = t;
        const double newest = std::max(decodedUpTo_, currentPts_);
        const bool waiting = seekRequested_ || seeking_;
        // a new frame index not handed to the decoder yet: the queued frames may get other
        // times (program backend), so nothing is taken until the worker has it (microseconds)
        if (newFrameTimes_) {
        } else if (!waiting) {
            const bool behind = t + eps < currentPts_ && (queue_.empty() || t + eps < queue_.front().pts);
            // t lies after the shown frame but before the last seek's target: the decoder went
            // there (a jump far ahead, then back in between), the frames for t never come
            const bool skipped = frameEndLocked(currentPts_) <= t + eps && t + eps < seekTarget_ - frameDuration_ * 0.5;
            const bool farAhead = t > newest + kSeekAheadLimit && !(eof_ && queue_.empty() && t >= newest);
            if (behind || farAhead || skipped) {
                seekRequested_ = true;
                seekTarget_ = t;
                ++seeksStarted_;
            }
        } else if (t + eps < seekTarget_ || t > seekTarget_ + kSeekAheadLimit) {
            // the target jumped while seeking (backwards, or far ahead). Playback moving on
            // is no new target: restarting for that would never finish when reaching the
            // target takes longer than a tick (4K: decoding from the keyframe)
            seekRequested_ = true;
            seekTarget_ = t;
            ++seeksStarted_;
        }
        if (!seekRequested_ && !newFrameTimes_) {
            // the newest decoded frame that starts at or before t
            while (queue_.size() >= 2 && queue_[1].pts <= t + eps) {
                queueBytes_ -= queue_.front().bytes();
                queue_.pop_front();
            }
            if (!queue_.empty() && queue_.front().pts <= t + eps) {
                currentPts_ = queue_.front().pts;
                queueBytes_ -= queue_.front().bytes();
                // hand the frame to the caller; its previous buffer comes back for reuse
                if (!target.isNull() && spare_.size() < 3)
                    spare_.push_back(std::move(target));
                target = std::move(queue_.front().image);
                shownLevel_ = 0;
                for (int w = fullSize_.width; w > target.width() && shownLevel_ < 8; w = std::max(1, (w + 1) / 2))
                    ++shownLevel_;
                // (null without; frames queued while 16 bits were wanted lose theirs once they aren't)
                shownDeep_ = deepWanted_ ? std::move(queue_.front().deep) : nullptr;
                queue_.pop_front();
                index = ++serial_;
                changed = true;
            }
        }
        // still waiting for the right frame? (t lies after the current frame's interval and more frames may come)
        stale_ = seekRequested_ || seeking_ || newFrameTimes_ || (!eof_ && queue_.empty() && frameEndLocked(currentPts_) <= t + eps);
    }
    cv_.notify_all();
    // the first frame (decoded while opening) until someone takes it
    if (!changed && !current_.isNull() && index != serial_) {
        target = std::move(current_);
        current_ = Image();
        shownLevel_ = 0;
        shownDeep_.reset();
        index = serial_;
        changed = true;
    }
    return changed;
}

bool FfmpegSource::pending() const {
    std::lock_guard<std::mutex> lock(m_);
    return stale_ || seekRequested_ || seeking_ || newFrameTimes_ || refine_ || refining_;
}

double FfmpegSource::nextFrameTime(double t) const {
    std::lock_guard<std::mutex> lock(m_);
    const double next = frameEndLocked(t);
    return next < duration_ - 1e-9 ? next : -1.0;
}

double FfmpegSource::prevFrameTime(double t) const {
    std::lock_guard<std::mutex> lock(m_);
    const double start = frameStartLocked(t);
    const double prev = frameStartLocked(start - 1e-4);
    return start > 1e-9 && prev < start - 1e-9 ? std::max(0.0, prev) : -1.0;
}

} // namespace lmb::detail
