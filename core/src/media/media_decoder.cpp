// Picks the media backend (FFmpeg libraries, else the ffmpeg/ffprobe programs) and the
// hardware decoding mode, and opens video and audio decoders through it.

#include "media/media_decoder.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <string>

#include "media/ffmpeg_api.h"

namespace lmb::detail {

namespace {
std::atomic<int> forced{-1}; // -1: as configured, else a MediaBackend
std::atomic<int> hwFault{0};
} // namespace

void setHardwareDecodingFaultForTests(int fault) { hwFault = fault; }
int hardwareDecodingFaultForTests() { return hwFault; }

HardwareDecoding effectiveHardwareDecoding(HardwareDecoding requested) {
    const char* env = std::getenv("LMB_HWDEC");
    if (!env || !*env)
        return requested;
    const std::string v = env;
    if (v == "off" || v == "none" || v == "0" || v == "no")
        return HardwareDecoding::Off;
    if (v == "auto" || v == "1" || v == "yes")
        return HardwareDecoding::Auto;
    if (v == "cuda" || v == "nvdec")
        return HardwareDecoding::Cuda;
    if (v == "vaapi")
        return HardwareDecoding::Vaapi;
    if (v == "vdpau")
        return HardwareDecoding::Vdpau;
    if (v == "d3d11va")
        return HardwareDecoding::D3d11va;
    if (v == "dxva2")
        return HardwareDecoding::Dxva2;
    return HardwareDecoding::Off; // unknown value: the safe choice
}

std::vector<const char*> hardwareDeviceNames(HardwareDecoding mode) {
    switch (mode) {
    case HardwareDecoding::Off: return {};
#ifdef _WIN32
    case HardwareDecoding::Auto: return {"d3d11va", "dxva2", "cuda"};
#else
    case HardwareDecoding::Auto: return {"vaapi", "cuda", "vdpau"};
#endif
    case HardwareDecoding::Cuda: return {"cuda"};
    case HardwareDecoding::Vaapi: return {"vaapi"};
    case HardwareDecoding::Vdpau: return {"vdpau"};
    case HardwareDecoding::D3d11va: return {"d3d11va"};
    case HardwareDecoding::Dxva2: return {"dxva2"};
    }
    return {};
}

void setMediaBackendForTests(std::optional<MediaBackend> backend) { forced = backend ? static_cast<int>(*backend) : -1; }

MediaBackend mediaBackend() {
    const int f = forced;
    if (f >= 0) {
        const auto b = static_cast<MediaBackend>(f);
        if (b == MediaBackend::Library)
            return ffmpeg() ? b : MediaBackend::None;
        if (b == MediaBackend::Process)
            return processBackendAvailable() ? b : MediaBackend::None;
        return MediaBackend::None;
    }
    const char* env = std::getenv("LMB_FFMPEG");
    const std::string setting = env ? env : "";
    if (setting == "none")
        return MediaBackend::None;
    if (setting != "process" && ffmpeg())
        return MediaBackend::Library;
    return processBackendAvailable() ? MediaBackend::Process : MediaBackend::None;
}

std::unique_ptr<VideoDecoder> openVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error, HardwareDecoding hw) {
    hw = effectiveHardwareDecoding(hw);
    switch (mediaBackend()) {
    case MediaBackend::Library: return openLibraryVideoDecoder(pathUtf8, info, error, hw);
    case MediaBackend::Process: return openProcessVideoDecoder(pathUtf8, info, error, hw);
    case MediaBackend::None: break;
    }
    error = "ffmpeg not found";
    return nullptr;
}

std::vector<double> indexVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop) {
    switch (mediaBackend()) {
    case MediaBackend::Library: return indexLibraryVideoFrames(pathUtf8, stop);
    case MediaBackend::Process: return indexProcessVideoFrames(pathUtf8, stop);
    case MediaBackend::None: break;
    }
    return {};
}

void finishFrameIndex(std::vector<double>& times) {
    std::sort(times.begin(), times.end());
    // packets before the start (edit lists, priming) are not shown; equal times are one frame
    times.erase(std::remove_if(times.begin(), times.end(), [](double t) { return t < -1e-6; }), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](double a, double b) { return b - a < 1e-6; }), times.end());
}

std::unique_ptr<AudioDecoder> openAudioDecoder(const std::string& pathUtf8) {
    switch (mediaBackend()) {
    case MediaBackend::Library: return openLibraryAudioDecoder(pathUtf8);
    case MediaBackend::Process: return openProcessAudioDecoder(pathUtf8);
    case MediaBackend::None: break;
    }
    return nullptr;
}

} // namespace lmb::detail

#include "lmb/loupe_media_box.h"

std::string lmb::ffmpegVersion() {
    switch (detail::mediaBackend()) {
    case detail::MediaBackend::Library: return detail::ffmpeg()->version;
    case detail::MediaBackend::Process: return detail::processFfmpegVersion() + " (ffmpeg program)";
    case detail::MediaBackend::None: break;
    }
    return {};
}
