#pragma once

// Media behind a layer (Phase 4): animated images now, video/audio via
// FFmpeg later. Times are seconds in the media's own time (without delay).

#include <algorithm>
#include <memory>
#include <vector>

#include "codecs/codecs.h"
#include "deep_image.h"
#include "lmb/image.h"

namespace lmb::detail {

class AudioStream;

class MediaSource {
public:
    virtual ~MediaSource() = default;
    virtual double duration() const = 0;
    // Puts the frame for time t (clamped to the media) into `target` when it
    // differs from the frame `index` (the one the caller shows); then updates
    // `index` and returns true. Video sources swap buffers instead of copying
    // and reuse the old one for later frames.
    virtual bool frameInto(double t, long& index, Image& target) = 0;
    // Start of the next / previous frame relative to the one shown at t; < 0 if none.
    virtual double nextFrameTime(double t) const = 0;
    virtual double prevFrameTime(double t) const = 0;
    // Still decoding towards the last requested time (the box keeps ticking until it is there).
    virtual bool pending() const { return false; }
    // The audio of the media, if any (shared with the mixer thread).
    virtual std::shared_ptr<AudioStream> audio() const { return nullptr; }
    // Video decoders: switch hardware decoding (at the current frame) / is it in use.
    virtual void setHardwareDecoding(HardwareDecoding) {}
    virtual bool hardwareDecoded() const { return false; }
    // Sources with more than 8 bits per channel: while wanted, frames come
    // with a 16-bit copy too; deepFrame() is the one of the frame frameInto gave last.
    virtual int sourceBits() const { return 8; }
    virtual void setDeep(bool) {}
    virtual std::shared_ptr<const DeepImage> deepFrame() const { return nullptr; }
    // Videos: frames reduced `level` times by half (zoomed out while playing; 0: full size).
    // `refreshShown`: a smaller level than the shown frame's decodes that frame again (paused).
    // frameSize() is the full size (empty: frames always come full).
    virtual void setOutputLevel(int level, bool refreshShown) {
        (void)level;
        (void)refreshShown;
    }
    virtual Size frameSize() const { return {}; }
    // In-memory sources (animations): the frame for time t without changing anything; else null.
    virtual std::shared_ptr<const Image> frameAt(double t) const { (void)t; return nullptr; }
};

// Composed frames of a GIF, WebP or APNG animation. Up to a memory budget the frames stay
// as they are; beyond it every frame is kept compressed (QOI, lossless) and decoded when
// shown, with the last few decoded ones cached. (Main thread only.)
class AnimationSource : public MediaSource {
public:
    AnimationSource() = default;
    explicit AnimationSource(std::vector<AnimationFrame> frames);
    // The next frame (in order).
    void add(AnimationFrame&& frame);
    std::size_t frameCount() const { return frames_.size(); }
    std::shared_ptr<const Image> frame(std::size_t i) const;
    bool packed() const { return packed_; }
    double duration() const override { return duration_; }
    bool frameInto(double t, long& index, Image& target) override;
    double nextFrameTime(double t) const override;
    double prevFrameTime(double t) const override;
    std::shared_ptr<const Image> frameAt(double t) const override {
        return frames_.empty() ? nullptr : frame(indexAt(std::clamp(t, 0.0, duration_)));
    }
    const std::vector<double>& frameStarts() const { return starts_; }
    // Frames above this many bytes in all are kept compressed (tests lower it).
    static void setRawBudgetForTests(std::size_t bytes);

private:
    struct Stored {
        std::shared_ptr<const Image> image;  // as decoded (within the budget)
        std::vector<std::uint8_t> qoi;       // else compressed
    };
    std::size_t indexAt(double t) const;
    void pack(Stored& s) const;
    std::vector<Stored> frames_;
    std::size_t rawBytes_ = 0;
    bool packed_ = false;
    mutable std::vector<std::pair<std::size_t, std::shared_ptr<const Image>>> cache_; // the last decoded, newest last
    std::vector<double> starts_; // start time of each frame
    long ms_ = 0;                // their sum so far (whole milliseconds: exact starts)
    double duration_ = 0;
};

// The frames of a GIF, WebP or PNG (one frame for still images) into `into`; the count
// (0 for other formats or errors).
std::size_t decodeAnimation(const std::uint8_t* data, std::size_t size, std::string& error, AnimationSource& into);

} // namespace lmb::detail
