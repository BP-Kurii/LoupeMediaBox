// AnimationSource: the frames of a GIF, animated WebP or APNG for the timeline. Above a
// memory budget the frames after the first are kept compressed (QOI) and decoded on demand.

#include "media.h"

#include <algorithm>

namespace lmb::detail {

namespace {
std::size_t rawBudget = std::size_t{256} << 20;
constexpr std::size_t kCachedFrames = 4;
std::size_t bytesOf(const Image& img) { return static_cast<std::size_t>(img.stride()) * static_cast<std::size_t>(img.height()); }
} // namespace

void AnimationSource::setRawBudgetForTests(std::size_t bytes) { rawBudget = bytes; }

AnimationSource::AnimationSource(std::vector<AnimationFrame> frames) {
    for (AnimationFrame& f : frames)
        add(std::move(f));
}

void AnimationSource::pack(Stored& s) const {
    if (!s.image)
        return;
    std::vector<std::uint8_t> q = encodeQoi(*s.image);
    if (q.empty())
        return; // (stays as it is)
    s.qoi = std::move(q);
    s.image.reset();
}

void AnimationSource::add(AnimationFrame&& f) {
    starts_.push_back(static_cast<double>(ms_) / 1000.0);
    ms_ += f.delayMs <= 10 ? 100 : f.delayMs; // like browsers: delays of 10 ms or less play as 100 ms
    duration_ = static_cast<double>(ms_) / 1000.0;
    rawBytes_ += bytesOf(f.image);
    frames_.push_back({std::make_shared<const Image>(std::move(f.image)), {}});
    if (!packed_ && rawBytes_ > rawBudget) { // too much: all compressed from here on
        packed_ = true;
        for (std::size_t i = 1; i < frames_.size(); ++i) // (the first stays: it carries the profile and EXIF)
            pack(frames_[i]);
    } else if (packed_) {
        pack(frames_.back());
    }
}

std::shared_ptr<const Image> AnimationSource::frame(std::size_t i) const {
    const Stored& s = frames_.at(i);
    if (s.image)
        return s.image;
    for (std::size_t k = 0; k < cache_.size(); ++k)
        if (cache_[k].first == i) {
            auto hit = cache_[k];
            cache_.erase(cache_.begin() + static_cast<std::ptrdiff_t>(k));
            cache_.push_back(hit);
            return hit.second;
        }
    std::string error;
    auto img = std::make_shared<const Image>(decodeQoi(s.qoi.data(), s.qoi.size(), error));
    if (cache_.size() >= kCachedFrames)
        cache_.erase(cache_.begin());
    cache_.emplace_back(i, img);
    return img;
}

std::size_t AnimationSource::indexAt(double t) const {
    if (starts_.empty())
        return 0;
    // a tiny tolerance: t is often a sum or difference of times (e.g. timeline time - delay)
    const auto it = std::upper_bound(starts_.begin(), starts_.end(), t + 1e-9);
    return it == starts_.begin() ? 0 : static_cast<std::size_t>(it - starts_.begin()) - 1;
}

bool AnimationSource::frameInto(double t, long& index, Image& target) {
    if (frames_.empty())
        return false;
    const auto i = static_cast<long>(indexAt(std::clamp(t, 0.0, duration_)));
    if (i == index)
        return false;
    target = *frame(static_cast<std::size_t>(i));
    index = i;
    return true;
}

double AnimationSource::nextFrameTime(double t) const {
    const std::size_t i = indexAt(t);
    return i + 1 < starts_.size() ? starts_[i + 1] : -1.0;
}

double AnimationSource::prevFrameTime(double t) const {
    const std::size_t i = indexAt(t);
    return i > 0 ? starts_[i - 1] : -1.0;
}

std::size_t decodeAnimation(const std::uint8_t* data, std::size_t size, std::string& error, AnimationSource& into) {
    const FrameSink sink = [&into](AnimationFrame&& f) {
        into.add(std::move(f));
        return true;
    };
    if (isGif(data, size))
        return decodeGifFrames(data, size, error, false, &sink).size();
    if (isWebp(data, size))
        return decodeWebpFrames(data, size, error, false, &sink).size();
    if (isPng(data, size))
        return decodePngFrames(data, size, error, false, &sink).size();
    return 0;
}

} // namespace lmb::detail
