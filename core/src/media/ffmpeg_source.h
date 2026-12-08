#pragma once

// Video (and, for the duration, audio-only) files through FFmpeg (libraries
// or programs, see media_decoder.h). A worker
// thread decodes ahead into a small queue of BGRA frames; frameInto(t) takes
// the frame for t from it. Seeking (backwards, or far ahead) restarts the
// worker at the nearest keyframe before t and decodes up to t, so every
// position is frame-exact. A second thread reads the frame start times from
// the container (indexVideoFrames); once they are known, frame steps and seek
// targets follow the real frames (variable frame rate), before that the
// average frame rate's grid.

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "media.h"
#include "media/audio_stream.h"
#include "media/media_decoder.h"

namespace lmb::detail {

struct TemporaryFile;

class FfmpegSource : public MediaSource {
public:
    // nullptr with `error` set when the file can't be opened ("ffmpeg not found" without FFmpeg).
    static std::unique_ptr<FfmpegSource> open(const std::string& pathUtf8, std::string& error,
                                              HardwareDecoding hw = HardwareDecoding::Off);
    ~FfmpegSource() override;

    double duration() const override { return duration_; }
    bool frameInto(double t, long& index, Image& target) override;
    double nextFrameTime(double t) const override;
    double prevFrameTime(double t) const override;
    bool pending() const override;
    std::shared_ptr<AudioStream> audio() const override { return audio_; }
    // The worker opens a new decoder and continues after the newest decoded frame.
    void setHardwareDecoding(HardwareDecoding mode) override;
    bool hardwareDecoded() const override { return hwDecoded_; }
    int sourceBits() const override { return bits_; }
    // On: the worker decodes 16-bit copies too; the shown frame is decoded again with one.
    void setDeep(bool on) override;
    std::shared_ptr<const DeepImage> deepFrame() const override { return shownDeep_; }
    void setOutputLevel(int level, bool refreshShown) override;
    Size frameSize() const override { return fullSize_; }
    long decoderSwitches() const { // tests
        std::lock_guard<std::mutex> lock(m_);
        return switchesDone_;
    }
    bool frameIndexReady() const { // tests
        std::lock_guard<std::mutex> lock(m_);
        return frameTimes_ != nullptr;
    }

    // A media file the source owns (loadFromMemory: the bytes in a temporary file),
    // removed after the source and its threads.
    void keepFile(std::shared_ptr<const TemporaryFile> file) { file_ = std::move(file); }
    bool hasVideo() const { return hasVideo_; }
    const std::string& path() const { return path_; }
    double shownPts() const { return currentPts_; } // main thread: the frame the layer got last
    std::shared_ptr<const std::vector<double>> frameTimes() const {
        std::lock_guard<std::mutex> lock(m_);
        return frameTimes_;
    }
    double frameDuration() const { return frameDuration_; }
    long seeksStarted() const { // tests
        std::lock_guard<std::mutex> lock(m_);
        return seeksStarted_;
    }

private:
    std::shared_ptr<const TemporaryFile> file_; // (first: destroyed last)
    struct Decoded {
        double pts;
        Image image;
        int level = 0; // reduced this many times (outLevel_ when converted)
        std::shared_ptr<DeepImage> deep; // with deepWanted_ for a source of more than 8 bits
        std::size_t bytes() const {
            return static_cast<std::size_t>(image.stride()) * static_cast<std::size_t>(image.height()) + (deep ? deep->px.size() * 2u : 0u);
        }
    };
    FfmpegSource() = default;
    Image acquire(int width, int height); // a recycled or new (padded) frame buffer
    void run();
    // m_ held (`lock`, released while converting): queued frames coarser than outLevel_ converted again
    void refineQueue(std::unique_lock<std::mutex>& lock);
    void buildIndex();
    // m_ held: start of the frame containing t / of the one after it (from the index, else the grid)
    double frameStartLocked(double t) const;
    double frameEndLocked(double t) const;

    std::string path_;
    std::unique_ptr<VideoDecoder> decoder_; // the worker's (replaced by a switch)
    std::atomic<bool> hwDecoded_{false};
    std::shared_ptr<AudioStream> audio_;
    bool hasVideo_ = false;
    int bits_ = 8;                           // bits per channel of the source
    std::atomic<bool> deepWanted_{false};
    std::atomic<int> outLevel_{0};   // the reduction the worker decodes at
    Size fullSize_;                  // of the frames at level 0
    int shownLevel_ = 0;             // main thread: the reduction of the frame the layer got last
    std::shared_ptr<const DeepImage> shownDeep_; // main thread: the 16-bit copy of the frame the layer got last
    double duration_ = 0;
    double frameDuration_ = 1.0 / 25.0;

    // shared with the worker
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Decoded> queue_;
    std::size_t queueBytes_ = 0;
    bool seekRequested_ = false; // a new seek waits for the worker
    bool refine_ = false;        // zoomed in while playing: queued frames converted again, finer
    bool refining_ = false;      // the worker does that now
    bool seeking_ = false;       // the worker seeks / decodes up to the target
    double seekTarget_ = 0;
    long seeksStarted_ = 0;
    bool switchRequested_ = false; // a new decoder with switchTo_
    HardwareDecoding switchTo_ = HardwareDecoding::Off;
    long switchesDone_ = 0;
    std::shared_ptr<const std::vector<double>> frameTimes_; // the frame index, null until known
    bool newFrameTimes_ = false;   // the worker hands them to the decoder
    std::atomic<bool> indexStop_{false};
    std::thread indexer_;
    bool eof_ = false;
    bool stop_ = false;
    double decodedUpTo_ = -1;    // pts of the newest decoded frame
    std::thread worker_;

    std::vector<Image> spare_;   // buffers handed back by the layer, reused by the worker (guarded by m_)
    // the 16-bit frames made so far (5.3K: 127 MB each): one nobody else holds any more is
    // filled again instead of a new one (guarded by m_)
    std::vector<std::shared_ptr<DeepImage>> deepPool_;
    std::shared_ptr<DeepImage> deepBuffer(); // m_ held

    // main thread
    Image current_;              // the first frame until the layer takes it
    double currentPts_ = -1;
    long serial_ = 0;
    bool stale_ = false;
    double lastRequest_ = 0;     // the last time frameInto was asked for (guarded by m_)         // the frame for the last requested time isn't decoded yet
};

} // namespace lmb::detail
