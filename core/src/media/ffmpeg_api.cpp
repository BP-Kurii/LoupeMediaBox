// Loads FFmpeg's libraries (versions 5 to 8) at run time and binds the functions the
// library uses; struct offsets come from ffmpeg_abi.inc, so no FFmpeg headers are needed.

#include "media/ffmpeg_api.h"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>

#include "io/dynlib.h"

namespace lmb::detail {

namespace {

#include "media/ffmpeg_abi.inc"

struct Loaded {
    DynamicLibrary avutil, swresample, swscale, avcodec, avformat;
    Ffmpeg api;
};

std::string libName(const std::string& dir, const char* base, int major) {
#ifdef _WIN32
    std::string name = std::string(base) + "-" + std::to_string(major) + ".dll";
    return dir.empty() ? name : dir + "\\" + name;
#else
    std::string name = "lib" + std::string(base) + ".so." + std::to_string(major);
    return dir.empty() ? name : dir + "/" + name;
#endif
}

template <typename F>
bool bind(const DynamicLibrary& lib, const char* name, F& fn) {
    fn = reinterpret_cast<F>(lib.symbol(name));
    return fn != nullptr;
}

std::unique_ptr<Loaded> tryVersion(const FfmpegAbi& abi, const std::string& dir) {
    auto l = std::make_unique<Loaded>();
    // dependencies first, so the dependent libraries find the same versions
    if (!l->avutil.open({libName(dir, "avutil", abi.lavu)}) || !l->swresample.open({libName(dir, "swresample", abi.swr)}) ||
        !l->swscale.open({libName(dir, "swscale", abi.sws)}) || !l->avcodec.open({libName(dir, "avcodec", abi.lavc)}) ||
        !l->avformat.open({libName(dir, "avformat", abi.lavf)}))
        return nullptr;
    Ffmpeg& f = l->api;
    const bool ok =
        bind(l->avformat, "avformat_open_input", f.avformat_open_input) && bind(l->avformat, "avformat_find_stream_info", f.avformat_find_stream_info) &&
        bind(l->avformat, "av_find_best_stream", f.av_find_best_stream) && bind(l->avformat, "av_read_frame", f.av_read_frame) &&
        bind(l->avformat, "av_seek_frame", f.av_seek_frame) && bind(l->avformat, "avformat_close_input", f.avformat_close_input) &&
        bind(l->avcodec, "avcodec_alloc_context3", f.avcodec_alloc_context3) &&
        bind(l->avcodec, "avcodec_parameters_to_context", f.avcodec_parameters_to_context) && bind(l->avcodec, "avcodec_open2", f.avcodec_open2) &&
        bind(l->avcodec, "avcodec_send_packet", f.avcodec_send_packet) && bind(l->avcodec, "avcodec_receive_frame", f.avcodec_receive_frame) &&
        bind(l->avcodec, "avcodec_flush_buffers", f.avcodec_flush_buffers) && bind(l->avcodec, "avcodec_free_context", f.avcodec_free_context) &&
        bind(l->avcodec, "av_packet_alloc", f.av_packet_alloc) && bind(l->avcodec, "av_packet_unref", f.av_packet_unref) &&
        bind(l->avcodec, "av_packet_free", f.av_packet_free) && bind(l->avutil, "av_frame_alloc", f.av_frame_alloc) &&
        bind(l->avutil, "av_frame_unref", f.av_frame_unref) && bind(l->avutil, "av_frame_free", f.av_frame_free) &&
        bind(l->avutil, "av_frame_clone", f.av_frame_clone) &&
        bind(l->avutil, "av_opt_set_int", f.av_opt_set_int) && bind(l->avutil, "av_log_set_level", f.av_log_set_level) &&
        bind(l->avutil, "avutil_version", f.avutil_version) && bind(l->avutil, "av_pix_fmt_desc_get", f.av_pix_fmt_desc_get) &&
        bind(l->avutil, "av_get_pix_fmt", f.av_get_pix_fmt) && bind(l->avutil, "av_dict_set", f.av_dict_set) &&
        bind(l->avutil, "av_dict_free", f.av_dict_free) && bind(l->swscale, "sws_getCachedContext", f.sws_getCachedContext) &&
        bind(l->swscale, "sws_scale", f.sws_scale) && bind(l->swscale, "sws_freeContext", f.sws_freeContext) &&
        bind(l->swresample, "swr_alloc_set_opts2", f.swr_alloc_set_opts2) && bind(l->swresample, "swr_init", f.swr_init) &&
        bind(l->swresample, "swr_convert", f.swr_convert) && bind(l->swresample, "swr_free", f.swr_free) &&
        bind(l->avutil, "av_channel_layout_default", f.av_channel_layout_default) &&
        bind(l->avutil, "av_channel_layout_uninit", f.av_channel_layout_uninit);
    if (!ok || static_cast<int>(f.avutil_version() >> 16) != abi.lavu)
        return nullptr;
    const bool hw = bind(l->avcodec, "avcodec_get_hw_config", f.avcodec_get_hw_config) &&
                    bind(l->avutil, "av_hwdevice_find_type_by_name", f.av_hwdevice_find_type_by_name) &&
                    bind(l->avutil, "av_hwdevice_ctx_create", f.av_hwdevice_ctx_create) &&
                    bind(l->avutil, "av_hwframe_transfer_data", f.av_hwframe_transfer_data) &&
                    bind(l->avutil, "av_buffer_ref", f.av_buffer_ref) && bind(l->avutil, "av_buffer_unref", f.av_buffer_unref);
    if (!hw)
        f.avcodec_get_hw_config = nullptr; // hasHardwareDecoding() false
    f.abi = &abi;
    f.version = std::string(abi.version) + " (libavformat " + std::to_string(abi.lavf) + ")";
    f.av_log_set_level(av::kLogQuiet);
    return l;
}

} // namespace

namespace {
std::atomic<bool> disabledForTests{false};
} // namespace

void setFfmpegDisabledForTests(bool disabled) { disabledForTests = disabled; }

std::string ffmpegInput(const std::string& pathUtf8) { return "file:" + pathUtf8; }

int openFfmpegInput(const Ffmpeg& f, void** format, const std::string& pathUtf8) {
    void* options = nullptr;
    f.av_dict_set(&options, "protocol_whitelist", kFfmpegProtocols, 0);
    const int result = f.avformat_open_input(format, ffmpegInput(pathUtf8).c_str(), nullptr, &options);
    f.av_dict_free(&options); // (what the demuxer did not take)
    return result;
}

const Ffmpeg* ffmpeg() {
    if (disabledForTests)
        return nullptr;
    static std::once_flag once;
    static Loaded* loaded = nullptr; // never unloaded: decoder threads may still run during static destruction
    std::call_once(once, [] {
        const char* env = std::getenv("LMB_FFMPEG");
        const std::string setting = env ? env : "";
        if (setting == "none")
            return;
        std::vector<std::string> dirs;
        if (!setting.empty())
            dirs.push_back(setting);
        dirs.emplace_back(); // the system search (Windows: includes PATH)
        for (const std::string& dir : dirs)
            for (auto it = std::rbegin(kFfmpegAbis); it != std::rend(kFfmpegAbis) && !loaded; ++it) // newest first
                loaded = tryVersion(*it, dir).release();
    });
    return loaded ? &loaded->api : nullptr;
}

} // namespace lmb::detail

