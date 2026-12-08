#pragma once

// The decoding backends behind FfmpegSource (video) and AudioStream (audio),
// the FFmpeg libraries when they load, else the ffmpeg/ffprobe
// programs through pipes. The sources keep the queues, threads and timing;
// a decoder only delivers frames / samples in order and seeks.

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "deep_image.h"
#include "lmb/image.h"

namespace lmb::detail {

enum class MediaBackend { None, Library, Process };

// The backend in use: the libraries first, then the programs. LMB_FFMPEG=none
// disables both, LMB_FFMPEG=process skips the libraries.
MediaBackend mediaBackend();
// Tests: force a backend (None = no FFmpeg at all), nullopt = as configured.
void setMediaBackendForTests(std::optional<MediaBackend> backend);

struct VideoInfo {
    bool hasVideo = false;     // false: audio only (the duration is still known)
    double duration = 0;       // seconds
    double frameDuration = 1.0 / 25.0;
};

class VideoDecoder {
public:
    virtual ~VideoDecoder() = default;
    // The next frame: 1 (image from acquire(width, height), pts in seconds
    // from the media start), 0 at the end, -1 on errors. Frames that start
    // before `dropBefore` are skipped without conversion. `deep` (optional):
    // a source with more than 8 bits fills it too (image is then its 8-bit copy).
    virtual int decodeNext(Image& image, double& pts, double dropBefore, const std::function<Image(int, int)>& acquire,
                           DeepImage* deep = nullptr) = 0;
    // Bits per channel of the source (known after the first frame for the libraries).
    virtual int sourceBits() const { return 8; }
    // Afterwards decodeNext() continues at the frame containing t (or earlier).
    virtual void seekTo(double t) = 0;
    // Afterwards the first frame decodeNext() gives is the keyframe at or before t (no slack;
    // the timeline preview). Backends that can only seek exactly give the frame at t.
    virtual void seekToKeyframe(double t) { seekTo(t); }
    // Frames come from the GPU decoder right now (any thread; false after a fallback to software).
    virtual bool hardwareDecoded() const { return false; }
    // The frame start times (indexVideoFrames), once known: the program backend
    // then outputs every real frame and takes the times from here (VFR). true:
    // the frames delivered so far had other times, the caller seeks again.
    virtual bool setFrameTimes(std::shared_ptr<const std::vector<double>> /*times*/) { return false; }
    // Frames from now on reduced `level` times by half (sizes like halveImage: (w + 1) / 2),
    // scaled by the conversion itself (zoomed out during playback: no full-size conversion).
    // false: the backend always gives full frames.
    virtual bool setOutputLevel(int /*level*/) { return false; }
    // One of the last frames given reduced (the ones a queue may still hold) converted again
    // at the current output level (zoomed in while playing: sharper at once). false: not kept.
    virtual bool convertAgain(double /*pts*/, Image& /*image*/, const std::function<Image(int, int)>& /*acquire*/) { return false; }
};

// A length reduced `level` times by half, like halveImage ((n + 1) / 2).
inline int reducedLength(int n, int level) {
    for (int i = 0; i < level; ++i)
        n = (n + 1) / 2 > 1 ? (n + 1) / 2 : 1;
    return n;
}

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;
    // The next samples as 48 kHz interleaved stereo float: the frame count
    // (> 0), 0 at the end, < 0 on errors. `firstPts` is the media time of the
    // first sample (< 0 when unknown).
    virtual int decodeSome(std::vector<float>& out, double& firstPts) = 0;
    // Afterwards decodeSome() continues at or before t.
    virtual void seekTo(double t) = 0;
    virtual double duration() const = 0;
};

// The hardware decoding to use: LMB_HWDEC (off/none, auto, cuda, vaapi, vdpau,
// d3d11va, dxva2) overrides the box's setting.
HardwareDecoding effectiveHardwareDecoding(HardwareDecoding requested);
// FFmpeg's device type names to try for a setting, in order (empty for Off).
std::vector<const char*> hardwareDeviceNames(HardwareDecoding mode);
// Tests (library backend), without touching the GPU: 0 = normal; -1 = creating
// the device fails; n > 0 = pretend the software decoder is a hardware one
// that fails after n frames (exercises the fallback). Large n: never fails.
void setHardwareDecodingFaultForTests(int fault);
int hardwareDecodingFaultForTests();

// The start times of the video frames in seconds from the media start, sorted,
// from the container's packet timestamps (no decoding; MP4 reads only its
// index, other containers the whole file). Empty when unknown or stopped.
std::vector<double> indexVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop);
std::vector<double> indexLibraryVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop);
std::vector<double> indexProcessVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop);
// Sorts, removes duplicates and times before the start (shared by both backends).
void finishFrameIndex(std::vector<double>& times);

// nullptr with `error` ("ffmpeg not found" without any backend).
std::unique_ptr<VideoDecoder> openVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error,
                                               HardwareDecoding hw = HardwareDecoding::Off);
// nullptr when the file has no audio.
std::unique_ptr<AudioDecoder> openAudioDecoder(const std::string& pathUtf8);

// Library backend (ffmpeg_lib_decoder.cpp) and program backend (ffmpeg_process.cpp).
std::unique_ptr<VideoDecoder> openLibraryVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error, HardwareDecoding hw);
std::unique_ptr<AudioDecoder> openLibraryAudioDecoder(const std::string& pathUtf8);
std::unique_ptr<VideoDecoder> openProcessVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error, HardwareDecoding hw);
std::unique_ptr<AudioDecoder> openProcessAudioDecoder(const std::string& pathUtf8);
bool processBackendAvailable();   // ffmpeg and ffprobe found
std::string processFfmpegVersion(); // e.g. "6.1.1", "" if not found

} // namespace lmb::detail
