#pragma once

// FFmpeg loaded at runtime: the shared libraries of one supported
// major version (5.x .. 8.x), the functions LoupeMediaBox calls, and the
// struct field offsets of that version (ffmpeg_abi.inc, generated from the
// FFmpeg headers by tools/ffmpeg_abi). No FFmpeg headers are needed.
//
// LMB_FFMPEG=none disables FFmpeg (tests of the "ffmpeg not found" path);
// LMB_FFMPEG=<directory> loads the libraries from that directory first.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace lmb::detail {

struct FfmpegAbi {
    const char* version;
    int lavf, lavc, lavu, sws, swr;
    std::size_t fmtNbStreams, fmtStreams, fmtStartTime, fmtDuration;
    std::size_t stTimeBase, stStartTime, stDuration, stNbFrames, stAvgFrameRate, stRFrameRate, stCodecpar;
    std::size_t parCodecType, parWidth, parHeight, parSampleRate, parChLayout;
    std::size_t pktPts, pktDts, pktStreamIndex, pktFlags;
    std::size_t frData, frLinesize, frWidth, frHeight, frNbSamples, frFormat, frPts, frBestEffortTimestamp, frSampleRate, frChLayout;
    std::size_t pixDescFlags;
    std::size_t ctxHwDeviceCtx;                         // AVCodecContext.hw_device_ctx
    std::size_t hwcPixFmt, hwcMethods, hwcDeviceType;   // AVCodecHWConfig
};

// FFmpeg constants (identical in all supported versions, checked by tools/ffmpeg_abi/probe.c)
namespace av {
constexpr int kMediaVideo = 0, kMediaAudio = 1;
constexpr int kPixBgra = 28;
constexpr int kSampleFlt = 3;
constexpr int kSeekBackward = 1;
constexpr int kErrorEof = -541478725;
constexpr int kErrorEagain = -11;
constexpr int kSwsBilinear = 2, kSwsAccurateRnd = 0x40000, kSwsFullChrHInt = 0x2000;
constexpr std::uint64_t kPixFmtFlagAlpha = 128;
constexpr std::int64_t kNoPts = INT64_MIN;
constexpr int kTimeBase = 1000000;
constexpr int kLogQuiet = -8;
constexpr int kHwConfigMethodHwDeviceCtx = 1;
constexpr int kHwDeviceTypeNone = 0;
constexpr int kPktFlagDiscard = 4;
struct Rational {
    int num, den;
};
} // namespace av

struct Ffmpeg {
    const FfmpegAbi* abi = nullptr;
    std::string version; // e.g. "7.1 (libavformat 61)"

    // libavformat
    int (*avformat_open_input)(void** ctx, const char* url, const void* fmt, void** options);
    int (*avformat_find_stream_info)(void* ctx, void** options);
    int (*av_find_best_stream)(void* ctx, int type, int wanted, int related, const void** decoder, int flags);
    int (*av_read_frame)(void* ctx, void* packet);
    int (*av_seek_frame)(void* ctx, int stream, std::int64_t timestamp, int flags);
    void (*avformat_close_input)(void** ctx);
    // libavcodec
    void* (*avcodec_alloc_context3)(const void* codec);
    int (*avcodec_parameters_to_context)(void* ctx, const void* par);
    int (*avcodec_open2)(void* ctx, const void* codec, void** options);
    int (*avcodec_send_packet)(void* ctx, const void* packet);
    int (*avcodec_receive_frame)(void* ctx, void* frame);
    void (*avcodec_flush_buffers)(void* ctx);
    void (*avcodec_free_context)(void** ctx);
    void* (*av_packet_alloc)();
    void (*av_packet_unref)(void* packet);
    void (*av_packet_free)(void** packet);
    // libavutil
    void* (*av_frame_alloc)();
    void (*av_frame_unref)(void* frame);
    void (*av_frame_free)(void** frame);
    void* (*av_frame_clone)(const void* frame);
    int (*av_opt_set_int)(void* obj, const char* name, std::int64_t value, int flags);
    void (*av_log_set_level)(int level);
    unsigned (*avutil_version)();
    const void* (*av_pix_fmt_desc_get)(int format);
    int (*av_get_pix_fmt)(const char* name); // (pixel format numbers differ between versions: by name)
    int (*av_dict_set)(void** dict, const char* key, const char* value, int flags);
    void (*av_dict_free)(void** dict);
    // libswscale
    void* (*sws_getCachedContext)(void* ctx, int srcW, int srcH, int srcFormat, int dstW, int dstH, int dstFormat, int flags,
                                  void* srcFilter, void* dstFilter, const double* param);
    int (*sws_scale)(void* ctx, const std::uint8_t* const src[], const int srcStride[], int y, int h, std::uint8_t* const dst[],
                     const int dstStride[]);
    void (*sws_freeContext)(void* ctx);
    // libswresample + channel layouts (AVChannelLayout is 24 bytes in all supported versions)
    int (*swr_alloc_set_opts2)(void** ctx, const void* outLayout, int outFormat, int outRate, const void* inLayout, int inFormat, int inRate,
                               int logOffset, void* logCtx);
    int (*swr_init)(void* ctx);
    int (*swr_convert)(void* ctx, std::uint8_t* const* out, int outCount, const std::uint8_t* const* in, int inCount);
    void (*swr_free)(void** ctx);
    void (*av_channel_layout_default)(void* layout, int channels);
    void (*av_channel_layout_uninit)(void* layout);
    // hardware decoding (optional: null when this FFmpeg lacks them)
    const void* (*avcodec_get_hw_config)(const void* codec, int index) = nullptr;
    int (*av_hwdevice_find_type_by_name)(const char* name) = nullptr;
    int (*av_hwdevice_ctx_create)(void** deviceRef, int type, const char* device, void* options, int flags) = nullptr;
    int (*av_hwframe_transfer_data)(void* dst, const void* src, int flags) = nullptr;
    void* (*av_buffer_ref)(const void* buffer) = nullptr;
    void (*av_buffer_unref)(void** buffer) = nullptr;
    bool hasHardwareDecoding() const {
        return avcodec_get_hw_config && av_hwdevice_find_type_by_name && av_hwdevice_ctx_create && av_hwframe_transfer_data && av_buffer_ref &&
               av_buffer_unref;
    }

    // reads a field at `offset` of an FFmpeg struct
    template <typename T>
    static T field(const void* obj, std::size_t offset) {
        T v;
        std::memcpy(&v, static_cast<const char*>(obj) + offset, sizeof v);
        return v;
    }
};

// The input FFmpeg opens for a local file: "file:" + the path, so FFmpeg never reads a name
// like "concat:a|b", "subfile,..." or "http://..." as a protocol, and the ffmpeg/ffprobe
// programs never read a name starting with '-' as an option.
std::string ffmpegInput(const std::string& pathUtf8);
// The only protocols FFmpeg may use, also for the files a playlist (HLS) or a concat list
// names: local files. A crafted media file could otherwise make FFmpeg fetch URLs (telling
// a server that the file was opened) or reach other protocols.
inline constexpr const char* kFfmpegProtocols = "file";
// avformat_open_input on ffmpegInput(path) with kFfmpegProtocols.
int openFfmpegInput(const Ffmpeg& f, void** format, const std::string& pathUtf8);

// The loaded FFmpeg (loaded once, thread-safe), or nullptr when no supported version was found.
const Ffmpeg* ffmpeg();
// Tests: pretend FFmpeg is missing.
void setFfmpegDisabledForTests(bool disabled);

} // namespace lmb::detail
