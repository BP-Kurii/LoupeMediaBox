// Decoding through the FFmpeg libraries loaded at runtime.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <thread>
#include <mutex>

#include "media/audio_output.h"
#include "media/background.h"
#include "media/ffmpeg_api.h"
#include "media/media_decoder.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

// ---- hardware devices ----------------------------------------------------------

// One device context per type, shared by all decoders that use it (a CUDA
// context alone takes GPU memory) and released with the last one.
class HwDevices {
public:
    static HwDevices& instance() {
        static auto* d = new HwDevices(); // never destroyed: decoders may close during static destruction
        return *d;
    }
    // A new reference for a codec context (it takes ownership), nullptr when the device can't be created.
    void* acquire(const Ffmpeg& f, int type) {
        std::lock_guard<std::mutex> lock(m_);
        Entry& e = devices_[type];
        if (!e.ref) {
            if (f.av_hwdevice_ctx_create(&e.ref, type, nullptr, nullptr, 0) < 0 || !e.ref) {
                e.ref = nullptr;
                return nullptr;
            }
        }
        void* ref = f.av_buffer_ref(e.ref);
        if (ref)
            ++e.users;
        else if (e.users == 0)
            f.av_buffer_unref(&e.ref);
        return ref;
    }
    void release(const Ffmpeg& f, int type) {
        std::lock_guard<std::mutex> lock(m_);
        auto it = devices_.find(type);
        if (it != devices_.end() && --it->second.users <= 0) {
            f.av_buffer_unref(&it->second.ref);
            devices_.erase(it);
        }
    }

private:
    struct Entry {
        void* ref = nullptr;
        int users = 0;
    };
    std::mutex m_;
    std::map<int, Entry> devices_;
};

// ---- video ----------------------------------------------------------------------

class LibVideoDecoder : public VideoDecoder {
public:
    explicit LibVideoDecoder(const Ffmpeg& f) : f_(f) {}
    ~LibVideoDecoder() override {
        for (Converter* c : {&sws_, &swsDeep_})
            if (c->ctx)
                f_.sws_freeContext(c->ctx);
        for (std::vector<Converter>& bands : bands_) // (the per-band contexts of large frames)
            for (Converter& c : bands)
                if (c.ctx)
                    f_.sws_freeContext(c.ctx);
        dropKept();
        if (frame_)
            f_.av_frame_free(&frame_);
        if (swFrame_)
            f_.av_frame_free(&swFrame_);
        if (packet_)
            f_.av_packet_free(&packet_);
        closeCodec();
        if (format_)
            f_.avformat_close_input(&format_);
    }
    bool open(const std::string& path, VideoInfo& info, std::string& error, HardwareDecoding hw);
    int decodeNext(Image& image, double& pts, double dropBefore, const std::function<Image(int, int)>& acquire,
                   DeepImage* deep = nullptr) override;
    void seekTo(double t) override;
    void seekToKeyframe(double t) override;
    bool hardwareDecoded() const override { return hwActive_; }
    bool setOutputLevel(int level) override {
        outLevel_ = std::clamp(level, 0, 6);
        return true;
    }
    bool convertAgain(double pts, Image& image, const std::function<Image(int, int)>& acquire) override {
        for (const auto& [p, frame] : kept_)
            if (p == pts)
                return convert(frame, image, acquire, nullptr);
        return false;
    }

private:
    bool convert(void* frame, Image& out, const std::function<Image(int, int)>& acquire, DeepImage* deep);
    int sourceBits() const override { return bits_; }
    // a decoder context for the stream: with the first hardware device that works (if `hw`), else software
    bool openCodec(HardwareDecoding hw);
    void closeCodec();
    // the GPU failed: continue in software after the last delivered frame
    bool fallBackToSoftware();

    const Ffmpeg& f_;
    void* format_ = nullptr;
    void* codec_ = nullptr;
    const void* decoderCodec_ = nullptr; // the AVCodec
    void* packet_ = nullptr;
    void* frame_ = nullptr;
    void* swFrame_ = nullptr;  // a hardware frame downloaded to memory
    // a conversion context for (size, formats), with swscale's own slice threads
    struct Converter {
        void* ctx = nullptr;
        int w = 0, h = 0, src = -1, dst = -1, dw = 0, dh = 0;
    };
    void* converter(Converter& c, int w, int h, int src, int dst, int dw = 0, int dh = 0);
    Converter sws_;
    Converter swsDeep_;        // to 16-bit BGRA
    // Big frames: the conversion in horizontal bands on several threads (swscale's own
    // threads need its frame API). Each band converts 16 rows more on both sides (the
    // vertical chroma filter) into its own buffer and keeps its middle.
    // `level` > 0: the output reduced that many times by half (each band scales its own rows).
    bool scaleBanded(int w, int h, int format, int dstFormat, const std::uint8_t* const src[], const int srcStride[], std::uint8_t* dst,
                     int dstStride, int level = 0);
    int outLevel_ = 0;
    // the source frames of the last ones given reduced (references; convertAgain)
    static constexpr std::size_t kKept = 9;
    std::deque<std::pair<double, void*>> kept_;
    void dropKept() {
        for (auto& k : kept_)
            f_.av_frame_free(&k.second);
        kept_.clear();
    }
    std::vector<Converter> bands_[2];                // [0] BGRA, [1] BGRA64
    std::vector<std::vector<std::uint8_t>> bandBuf_; // per band
    int pixBgra64_ = -2;       // AV_PIX_FMT_BGRA64LE (looked up by name), -1: unknown
    int bits_ = 8;             // bits per channel of the frames' format
    int hwDeviceType_ = av::kHwDeviceTypeNone; // device in use (released with the codec)
    int hwPixFmt_ = -1;        // the pixel format of hardware frames
    std::atomic<bool> hwActive_{false};
    int fakeFailAfter_ = 0;    // tests: pretend hardware, fail after this many frames
    double resumeAfter_ = -1e300; // after a fallback: frames up to here were delivered already
    int videoStream_ = -1;
    av::Rational timeBase_{1, 1};
    std::int64_t startTs_ = 0;
    double frameDuration_ = 1.0 / 25.0;
    bool draining_ = false;   // the decoder was sent the end-of-stream flush
    double lastPts_ = -1;     // pts of the last decoded frame
    int alphaFormat_ = -2;    // pixel format whose alpha flag was looked up
    bool formatHasAlpha_ = false;
};

bool LibVideoDecoder::open(const std::string& path, VideoInfo& info, std::string& error, HardwareDecoding hw) {
    const FfmpegAbi& a = *f_.abi;
    if (f_.avformat_open_input(&format_, path.c_str(), nullptr, nullptr) < 0 || !format_) {
        format_ = nullptr;
        error = "ffmpeg: cannot open the file";
        return false;
    }
    if (f_.avformat_find_stream_info(format_, nullptr) < 0) {
        error = "ffmpeg: no stream information";
        return false;
    }
    const auto streams = Ffmpeg::field<void**>(format_, a.fmtStreams);
    const auto streamCount = Ffmpeg::field<unsigned>(format_, a.fmtNbStreams);
    auto durationOf = [&](void* st) {
        const av::Rational tb = Ffmpeg::field<av::Rational>(st, a.stTimeBase);
        const auto d = Ffmpeg::field<std::int64_t>(st, a.stDuration);
        return d > 0 && d != av::kNoPts && tb.den > 0 ? static_cast<double>(d) * tb.num / tb.den : 0.0;
    };
    const auto formatDuration = Ffmpeg::field<std::int64_t>(format_, a.fmtDuration);
    info.duration = formatDuration > 0 && formatDuration != av::kNoPts ? static_cast<double>(formatDuration) / av::kTimeBase : 0.0;

    const void* decoder = nullptr;
    videoStream_ = f_.av_find_best_stream(format_, av::kMediaVideo, -1, -1, &decoder, 0);
    if (videoStream_ < 0 || static_cast<unsigned>(videoStream_) >= streamCount || !decoder) {
        videoStream_ = -1;
        // audio only: the duration is all the timeline needs
        const int audio = f_.av_find_best_stream(format_, av::kMediaAudio, -1, -1, nullptr, 0);
        if (audio < 0) {
            error = "ffmpeg: no video or audio stream";
            return false;
        }
        info.hasVideo = false;
        info.duration = std::max(info.duration, durationOf(streams[audio]));
        return true;
    }
    void* st = streams[videoStream_];
    timeBase_ = Ffmpeg::field<av::Rational>(st, a.stTimeBase);
    if (timeBase_.num <= 0 || timeBase_.den <= 0)
        timeBase_ = {1, av::kTimeBase};
    const auto start = Ffmpeg::field<std::int64_t>(st, a.stStartTime);
    startTs_ = start == av::kNoPts ? 0 : start;
    if (const double d = durationOf(st); d > 0)
        info.duration = d;
    av::Rational rate = Ffmpeg::field<av::Rational>(st, a.stAvgFrameRate);
    if (rate.num <= 0 || rate.den <= 0)
        rate = Ffmpeg::field<av::Rational>(st, a.stRFrameRate);
    if (rate.num > 0 && rate.den > 0)
        frameDuration_ = static_cast<double>(rate.den) / rate.num;
    info.frameDuration = frameDuration_;

    decoderCodec_ = decoder;
    if (!openCodec(hw) && (hw == HardwareDecoding::Off || !openCodec(HardwareDecoding::Off))) {
        error = "ffmpeg: cannot open the decoder";
        return false;
    }
    packet_ = f_.av_packet_alloc();
    frame_ = f_.av_frame_alloc();
    swFrame_ = f_.av_frame_alloc();
    if (!packet_ || !frame_ || !swFrame_) {
        error = "ffmpeg: out of memory";
        return false;
    }
    info.hasVideo = true;
    return true;
}

bool LibVideoDecoder::openCodec(HardwareDecoding hw) {
    const FfmpegAbi& a = *f_.abi;
    closeCodec();
    void* par = Ffmpeg::field<void*>(Ffmpeg::field<void**>(format_, a.fmtStreams)[videoStream_], a.stCodecpar);
    codec_ = f_.avcodec_alloc_context3(decoderCodec_);
    if (!codec_ || f_.avcodec_parameters_to_context(codec_, par) < 0) {
        closeCodec();
        return false;
    }
    const int fault = hw == HardwareDecoding::Off ? 0 : hardwareDecodingFaultForTests();
    if (fault > 0) {
        fakeFailAfter_ = fault; // tests: software, reported as hardware
    } else if (hw != HardwareDecoding::Off && fault == 0 && f_.hasHardwareDecoding()) {
        // the first device type the codec supports (through a device context) that can be created
        for (const char* name : hardwareDeviceNames(hw)) {
            const int type = f_.av_hwdevice_find_type_by_name(name);
            if (type == av::kHwDeviceTypeNone)
                continue;
            int pixFmt = -1;
            for (int i = 0;; ++i) {
                const void* cfg = f_.avcodec_get_hw_config(decoderCodec_, i);
                if (!cfg)
                    break;
                if ((Ffmpeg::field<int>(cfg, a.hwcMethods) & av::kHwConfigMethodHwDeviceCtx) &&
                    Ffmpeg::field<int>(cfg, a.hwcDeviceType) == type) {
                    pixFmt = Ffmpeg::field<int>(cfg, a.hwcPixFmt);
                    break;
                }
            }
            if (pixFmt < 0)
                continue;
            void* ref = HwDevices::instance().acquire(f_, type);
            if (!ref)
                continue;
            // the codec owns this reference; FFmpeg's default get_format picks the hardware
            // format when a device is set (and falls back to software formats by itself)
            std::memcpy(static_cast<char*>(codec_) + a.ctxHwDeviceCtx, &ref, sizeof ref);
            hwDeviceType_ = type;
            hwPixFmt_ = pixFmt;
            break;
        }
    }
    // frame threads only for software: with a GPU decoder they just hold more GPU surfaces
    f_.av_opt_set_int(codec_, "threads", hwDeviceType_ != av::kHwDeviceTypeNone ? 1 : 0, 0);
    if (f_.avcodec_open2(codec_, decoderCodec_, nullptr) < 0) {
        closeCodec();
        return false;
    }
    hwActive_ = hwDeviceType_ != av::kHwDeviceTypeNone || fakeFailAfter_ > 0;
    return true;
}

void LibVideoDecoder::closeCodec() {
    dropKept(); // (they may hold the decoder's buffers)
    if (codec_)
        f_.avcodec_free_context(&codec_); // drops its device reference
    if (hwDeviceType_ != av::kHwDeviceTypeNone)
        HwDevices::instance().release(f_, hwDeviceType_);
    hwDeviceType_ = av::kHwDeviceTypeNone;
    hwPixFmt_ = -1;
    fakeFailAfter_ = 0;
    hwActive_ = false;
}

bool LibVideoDecoder::fallBackToSoftware() {
    if (!openCodec(HardwareDecoding::Off))
        return false;
    const double last = lastPts_;
    seekTo(std::max(0.0, last));
    resumeAfter_ = last; // seekTo reset lastPts_
    return true;
}

void* LibVideoDecoder::converter(Converter& c, int w, int h, int src, int dst, int dw, int dh) {
    if (dw <= 0 || dh <= 0) {
        dw = w;
        dh = h;
    }
    if (c.ctx && c.w == w && c.h == h && c.src == src && c.dst == dst && c.dw == dw && c.dh == dh)
        return c.ctx;
    if (c.ctx)
        f_.sws_freeContext(c.ctx);
    c = Converter{};
    // (bilinear widens its kernel when reducing: an area-like average, no aliasing)
    void* ctx = f_.sws_getCachedContext(nullptr, w, h, src, dw, dh, dst, av::kSwsBilinear, nullptr, nullptr, nullptr);
    if (ctx)
        c = Converter{ctx, w, h, src, dst, dw, dh};
    return ctx;
}

bool LibVideoDecoder::scaleBanded(int w, int h, int format, int dstFormat, const std::uint8_t* const src[], const int srcStride[],
                                  std::uint8_t* dst, int dstStride, int level) {
    Converter& whole = dstFormat == av::kPixBgra ? sws_ : swsDeep_;
    const int f = 1 << level; // the reduction
    const int dw = reducedLength(w, level), dh = reducedLength(h, level);
    const void* desc = f_.av_pix_fmt_desc_get(format);
    const std::uint64_t flags = desc ? Ffmpeg::field<std::uint64_t>(desc, f_.abi->pixDescFlags) : 0;
    // descriptor: name (pointer), nb_components, log2_chroma_w, log2_chroma_h (bytes after it)
    const int chromaShift = desc ? Ffmpeg::field<std::uint8_t>(desc, sizeof(void*) + 2) : 0;
    constexpr std::uint64_t kPal = 2, kBitstream = 4;
    const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, 8);
    const bool banded = desc && !(flags & (kPal | kBitstream)) && chromaShift <= 2 && threads > 1 &&
                        static_cast<std::int64_t>(w) * h >= 1920 * 1080;
    // swscale's unscaled SIMD path leaves the last (width % 16) pixels unwritten when that is
    // 1-7 and the rows aren't 64-byte aligned (1366, 2002 px: black columns):
    // then it writes into an aligned buffer and the rows are copied
    const int rowBytes = dw * (dstFormat == av::kPixBgra ? 4 : 8);
    const int bufStride = dstStride % 64 == 0 ? dstStride : (rowBytes + 63) / 64 * 64;
    auto copyRows = [&](const std::uint8_t* from, int rows, std::uint8_t* to) {
        if (bufStride == dstStride) {
            std::copy_n(from, static_cast<std::size_t>(rows) * static_cast<std::size_t>(dstStride), to);
            return;
        }
        for (int y = 0; y < rows; ++y)
            std::copy_n(from + static_cast<std::size_t>(y) * static_cast<std::size_t>(bufStride), static_cast<std::size_t>(rowBytes),
                        to + static_cast<std::size_t>(y) * static_cast<std::size_t>(dstStride));
    };
    if (!banded) { // small frames, palettes, bit formats: in one go
        void* ctx = converter(whole, w, h, format, dstFormat, dw, dh);
        if (!ctx)
            return false;
        if (bufStride == dstStride) {
            std::uint8_t* const d[4] = {dst, nullptr, nullptr, nullptr};
            const int ds[4] = {dstStride, 0, 0, 0};
            return f_.sws_scale(ctx, src, srcStride, 0, h, d, ds) > 0;
        }
        if (bandBuf_.empty())
            bandBuf_.resize(1);
        std::vector<std::uint8_t>& buf = bandBuf_[0];
        buf.resize(static_cast<std::size_t>(dh) * static_cast<std::size_t>(bufStride) + 256u);
        std::uint8_t* const d[4] = {buf.data(), nullptr, nullptr, nullptr};
        const int ds[4] = {bufStride, 0, 0, 0};
        if (f_.sws_scale(ctx, src, srcStride, 0, h, d, ds) <= 0)
            return false;
        copyRows(buf.data(), dh, dst);
        return true;
    }
    // bands on multiples of 16 x f source rows: each band's rows map to whole output rows
    const int kAlign = 16 * f, kPad = 16 * f;
    const int bandH = ((h + threads - 1) / threads + kAlign - 1) / kAlign * kAlign;
    const int count = (h + bandH - 1) / bandH;
    std::vector<Converter>& convs = bands_[dstFormat == av::kPixBgra ? 0 : 1];
    if (static_cast<int>(convs.size()) < count)
        convs.resize(static_cast<std::size_t>(count));
    if (static_cast<int>(bandBuf_.size()) < count)
        bandBuf_.resize(static_cast<std::size_t>(count));
    std::atomic<bool> ok{true};
    parallelFor(count, [&](int b) {
        const int y0 = b * bandH, y1 = std::min(h, y0 + bandH);
        const int s0 = std::max(0, y0 - kPad), s1 = std::min(h, y1 + kPad); // (multiples of 16 f or the frame's ends)
        // output rows: [y0 / f, ceil(y1 / f)) from the band's source rows [s0, s1) -> (s1 - s0) / f rows (rounded up at the end)
        const int o0 = y0 / f, o1 = y1 == h ? dh : y1 / f, os = s0 / f, oe = s1 == h ? dh : s1 / f;
        void* ctx = converter(convs[static_cast<std::size_t>(b)], w, s1 - s0, format, dstFormat, dw, oe - os);
        if (!ctx) {
            ok = false;
            return;
        }
        const std::uint8_t* sp[4];
        for (int p = 0; p < 4; ++p) { // planes 1 and 2 are the (subsampled) chroma planes
            const int rows = p == 1 || p == 2 ? s0 >> chromaShift : s0;
            sp[p] = src[p] ? src[p] + static_cast<std::ptrdiff_t>(rows) * srcStride[p] : nullptr;
        }
        std::vector<std::uint8_t>& buf = bandBuf_[static_cast<std::size_t>(b)];
        buf.resize(static_cast<std::size_t>(oe - os) * static_cast<std::size_t>(bufStride) + 256u); // (+ swscale's overrun)
        std::uint8_t* const d[4] = {buf.data(), nullptr, nullptr, nullptr};
        const int ds[4] = {bufStride, 0, 0, 0};
        if (f_.sws_scale(ctx, sp, srcStride, 0, s1 - s0, d, ds) <= 0) {
            ok = false;
            return;
        }
        copyRows(buf.data() + static_cast<std::size_t>(o0 - os) * static_cast<std::size_t>(bufStride), o1 - o0,
                 dst + static_cast<std::size_t>(o0) * static_cast<std::size_t>(dstStride));
    });
    return ok;
}

bool LibVideoDecoder::convert(void* frame, Image& out, const std::function<Image(int, int)>& acquire, DeepImage* deep) {
    const FfmpegAbi& a = *f_.abi;
    const int w = Ffmpeg::field<int>(frame, a.frWidth), h = Ffmpeg::field<int>(frame, a.frHeight);
    const int format = Ffmpeg::field<int>(frame, a.frFormat);
    if (w <= 0 || h <= 0 || static_cast<std::int64_t>(w) * h > Image::maxPixels)
        return false;
    // the format's alpha flag and bits per channel (its name is the descriptor's first member)
    if (format != alphaFormat_) {
        alphaFormat_ = format;
        const void* desc = f_.av_pix_fmt_desc_get(format);
        formatHasAlpha_ = desc && (Ffmpeg::field<std::uint64_t>(desc, a.pixDescFlags) & av::kPixFmtFlagAlpha) != 0;
        const char* name = desc ? Ffmpeg::field<const char*>(desc, 0) : nullptr;
        bits_ = name ? bitsOfPixelFormat(name) : 8;
    }
    const auto* src = reinterpret_cast<const std::uint8_t* const*>(static_cast<const char*>(frame) + a.frData);
    const auto* srcStride = reinterpret_cast<const int*>(static_cast<const char*>(frame) + a.frLinesize);
    const int level = outLevel_;
    const int dw = reducedLength(w, level), dh = reducedLength(h, level);
    if (deep && bits_ > 8) {
        if (pixBgra64_ == -2)
            pixBgra64_ = f_.av_get_pix_fmt("bgra64le");
        if (pixBgra64_ >= 0) { // 16-bit BGRA, then the 8-bit image from it
            deep->resize(dw, dh);
            deep->px.resize(deep->px.size() + 256); // (swscale's SIMD paths write past the last row)
            if (!scaleBanded(w, h, format, pixBgra64_, src, srcStride, reinterpret_cast<std::uint8_t*>(deep->px.data()), dw * 8, level))
                return false;
            if (formatHasAlpha_)
                premultiplyDeep(deep->px.data(), static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh));
            Image img = acquire(dw, dh);
            if (img.isNull())
                return false;
            deepTo8(*deep, img);
            out = std::move(img);
            return true;
        }
    }
    if (deep)
        *deep = DeepImage{}; // 8 bits: nothing deeper
    // the default (fast, SIMD) conversion: the accurate flags cost about 4x the CPU.
    // It writes past the last row, so acquire() returns padded buffers.
    Image img = acquire(dw, dh);
    if (img.isNull())
        return false;
    if (!scaleBanded(w, h, format, av::kPixBgra, src, srcStride, img.data(), img.stride(), level))
        return false;
    // videos with alpha: premultiply (BGRA from swscale is straight); formats without alpha come out opaque
    if (formatHasAlpha_)
        premultiplyBgra(img.data(), static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh));
    out = std::move(img);
    return true;
}

int LibVideoDecoder::decodeNext(Image& image, double& pts, double dropBefore, const std::function<Image(int, int)>& acquire, DeepImage* deep) {
    const FfmpegAbi& a = *f_.abi;
    for (int guard = 0; guard < 1 << 20; ++guard) {
        int r = f_.avcodec_receive_frame(codec_, frame_);
        if (r == 0 && fakeFailAfter_ > 0 && --fakeFailAfter_ == 0) {
            f_.av_frame_unref(frame_);
            r = -1; // tests: the pretended GPU fails
        }
        if (r == 0) {
            std::int64_t ts = Ffmpeg::field<std::int64_t>(frame_, a.frBestEffortTimestamp);
            if (ts == av::kNoPts)
                ts = Ffmpeg::field<std::int64_t>(frame_, a.frPts);
            const double p = ts == av::kNoPts ? lastPts_ + frameDuration_ : static_cast<double>(ts - startTs_) * timeBase_.num / timeBase_.den;
            const bool delivered = p <= resumeAfter_ + frameDuration_ * 0.01; // before a fallback
            if (!delivered)
                lastPts_ = p;
            if (delivered || p < dropBefore) { // before the seek target: decoded, but not converted
                f_.av_frame_unref(frame_);
                continue;
            }
            resumeAfter_ = -1e300;
            void* src = frame_;
            if (hwPixFmt_ >= 0 && Ffmpeg::field<int>(frame_, a.frFormat) == hwPixFmt_) {
                // a GPU frame: download it (NV12, P010, ...) for the conversion
                if (f_.av_hwframe_transfer_data(swFrame_, frame_, 0) < 0) {
                    f_.av_frame_unref(frame_);
                    lastPts_ = p - frameDuration_; // not delivered: decode it again in software
                    if (fallBackToSoftware())
                        continue;
                    return -1;
                }
                src = swFrame_;
            }
            const bool ok = convert(src, image, acquire, deep);
            if (ok && outLevel_ > 0) { // reduced: keep the source while a queue may hold the frame
                if (void* k = f_.av_frame_clone(src)) {
                    kept_.emplace_back(p, k);
                    if (kept_.size() > kKept) {
                        f_.av_frame_free(&kept_.front().second);
                        kept_.pop_front();
                    }
                }
            } else if (ok && !kept_.empty()) {
                dropKept();
            }
            if (src == swFrame_)
                f_.av_frame_unref(swFrame_);
            f_.av_frame_unref(frame_);
            if (!ok)
                return -1;
            pts = p;
            return 1;
        }
        if (r == av::kErrorEof)
            return 0;
        if (r != av::kErrorEagain) {
            // a decoding error on the GPU (e.g. out of GPU memory): continue in software
            if (hwActive_ && fallBackToSoftware())
                continue;
            return -1;
        }
        if (draining_)
            return 0;
        // the decoder needs more data
        if (f_.av_read_frame(format_, packet_) < 0) {
            f_.avcodec_send_packet(codec_, nullptr); // end of file: flush the remaining frames
            draining_ = true;
            continue;
        }
        if (Ffmpeg::field<int>(packet_, a.pktStreamIndex) == videoStream_) {
            const int s = f_.avcodec_send_packet(codec_, packet_);
            f_.av_packet_unref(packet_);
            if (s < 0 && s != av::kErrorEagain && hwActive_) {
                if (fallBackToSoftware())
                    continue;
                return -1;
            }
            continue;
        }
        f_.av_packet_unref(packet_);
    }
    return -1;
}

void LibVideoDecoder::seekTo(double t) {
    // to the keyframe at or before t (a little earlier: some containers' indexes are coarse)
    const double target = std::max(0.0, t - frameDuration_);
    const auto ts = static_cast<std::int64_t>(target * timeBase_.den / timeBase_.num) + startTs_;
    f_.av_seek_frame(format_, videoStream_, ts, av::kSeekBackward);
    f_.avcodec_flush_buffers(codec_);
    dropKept();
    draining_ = false;
    lastPts_ = -1;
    resumeAfter_ = -1e300;
}

void LibVideoDecoder::seekToKeyframe(double t) {
    const auto ts = static_cast<std::int64_t>(std::max(0.0, t + 1e-4) * timeBase_.den / timeBase_.num) + startTs_; // (rounding: a keyframe at t counts)
    f_.av_seek_frame(format_, videoStream_, ts, av::kSeekBackward);
    f_.avcodec_flush_buffers(codec_);
    draining_ = false;
    lastPts_ = -1;
    resumeAfter_ = -1e300;
}

// ---- audio ----------------------------------------------------------------------

class LibAudioDecoder : public AudioDecoder {
public:
    explicit LibAudioDecoder(const Ffmpeg& f) : f_(f) {}
    ~LibAudioDecoder() override {
        if (swr_)
            f_.swr_free(&swr_);
        if (frame_)
            f_.av_frame_free(&frame_);
        if (packet_)
            f_.av_packet_free(&packet_);
        if (codec_)
            f_.avcodec_free_context(&codec_);
        if (format_)
            f_.avformat_close_input(&format_);
    }
    bool open(const std::string& path);
    int decodeSome(std::vector<float>& out, double& firstPts) override;
    void seekTo(double t) override;
    double duration() const override { return duration_; }

private:
    const Ffmpeg& f_;
    void* format_ = nullptr;
    void* codec_ = nullptr;
    void* packet_ = nullptr;
    void* frame_ = nullptr;
    void* swr_ = nullptr;
    int stream_ = -1;
    av::Rational timeBase_{1, 1};
    std::int64_t startTs_ = 0;
    double duration_ = 0;
    bool draining_ = false;
};

bool LibAudioDecoder::open(const std::string& path) {
    const FfmpegAbi& a = *f_.abi;
    if (f_.avformat_open_input(&format_, path.c_str(), nullptr, nullptr) < 0 || !format_) {
        format_ = nullptr;
        return false;
    }
    if (f_.avformat_find_stream_info(format_, nullptr) < 0)
        return false;
    const void* decoder = nullptr;
    stream_ = f_.av_find_best_stream(format_, av::kMediaAudio, -1, -1, &decoder, 0);
    if (stream_ < 0 || !decoder)
        return false;
    void* st = Ffmpeg::field<void**>(format_, a.fmtStreams)[stream_];
    timeBase_ = Ffmpeg::field<av::Rational>(st, a.stTimeBase);
    if (timeBase_.num <= 0 || timeBase_.den <= 0)
        timeBase_ = {1, av::kTimeBase};
    const auto start = Ffmpeg::field<std::int64_t>(st, a.stStartTime);
    startTs_ = start == av::kNoPts ? 0 : start;
    const auto d = Ffmpeg::field<std::int64_t>(st, a.stDuration);
    duration_ = d > 0 && d != av::kNoPts ? static_cast<double>(d) * timeBase_.num / timeBase_.den : 0.0;
    if (duration_ <= 0) {
        const auto fd = Ffmpeg::field<std::int64_t>(format_, a.fmtDuration);
        duration_ = fd > 0 && fd != av::kNoPts ? static_cast<double>(fd) / av::kTimeBase : 0.0;
    }
    codec_ = f_.avcodec_alloc_context3(decoder);
    if (!codec_ || f_.avcodec_parameters_to_context(codec_, Ffmpeg::field<void*>(st, a.stCodecpar)) < 0 ||
        f_.avcodec_open2(codec_, decoder, nullptr) < 0)
        return false;
    packet_ = f_.av_packet_alloc();
    frame_ = f_.av_frame_alloc();
    return packet_ && frame_;
}

int LibAudioDecoder::decodeSome(std::vector<float>& out, double& firstPts) {
    const FfmpegAbi& a = *f_.abi;
    for (int guard = 0; guard < 1 << 20; ++guard) {
        const int r = f_.avcodec_receive_frame(codec_, frame_);
        if (r == 0) {
            const std::int64_t ts = Ffmpeg::field<std::int64_t>(frame_, a.frBestEffortTimestamp);
            firstPts = ts == av::kNoPts ? -1.0 : static_cast<double>(ts - startTs_) * timeBase_.num / timeBase_.den;
            const int inRate = Ffmpeg::field<int>(frame_, a.frSampleRate);
            const int inCount = Ffmpeg::field<int>(frame_, a.frNbSamples);
            if (!swr_) {
                alignas(8) std::array<unsigned char, 64> stereo{};
                f_.av_channel_layout_default(stereo.data(), kAudioChannels);
                const void* inLayout = static_cast<const char*>(frame_) + a.frChLayout;
                if (f_.swr_alloc_set_opts2(&swr_, stereo.data(), av::kSampleFlt, kAudioRate, inLayout, Ffmpeg::field<int>(frame_, a.frFormat),
                                           inRate, 0, nullptr) < 0 ||
                    f_.swr_init(swr_) < 0) {
                    f_.av_frame_unref(frame_);
                    return -1;
                }
                f_.av_channel_layout_uninit(stereo.data());
            }
            const int maxOut = static_cast<int>(static_cast<std::int64_t>(inCount) * kAudioRate / std::max(1, inRate)) + 256;
            out.resize(static_cast<std::size_t>(maxOut) * kAudioChannels);
            std::uint8_t* dst[1] = {reinterpret_cast<std::uint8_t*>(out.data())};
            const auto* src = reinterpret_cast<const std::uint8_t* const*>(static_cast<const char*>(frame_) + a.frData);
            const int n = f_.swr_convert(swr_, dst, maxOut, src, inCount);
            f_.av_frame_unref(frame_);
            if (n < 0)
                return -1;
            out.resize(static_cast<std::size_t>(n) * kAudioChannels);
            if (n > 0)
                return n;
            continue;
        }
        if (r == av::kErrorEof)
            return 0;
        if (r != av::kErrorEagain)
            return -1;
        if (draining_)
            return 0;
        if (f_.av_read_frame(format_, packet_) < 0) {
            f_.avcodec_send_packet(codec_, nullptr);
            draining_ = true;
            continue;
        }
        if (Ffmpeg::field<int>(packet_, a.pktStreamIndex) == stream_)
            f_.avcodec_send_packet(codec_, packet_);
        f_.av_packet_unref(packet_);
    }
    return -1;
}

void LibAudioDecoder::seekTo(double t) {
    // a little before t: the stream trims to the exact sample
    const auto ts = static_cast<std::int64_t>(std::max(0.0, t - 0.1) * timeBase_.den / timeBase_.num) + startTs_;
    f_.av_seek_frame(format_, stream_, ts, av::kSeekBackward);
    f_.avcodec_flush_buffers(codec_);
    if (swr_)
        f_.swr_free(&swr_); // no samples from before the seek
    draining_ = false;
}

} // namespace

// ---- factories ------------------------------------------------------------------

std::unique_ptr<VideoDecoder> openLibraryVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error, HardwareDecoding hw) {
    const Ffmpeg* f = ffmpeg();
    if (!f) {
        error = "ffmpeg not found";
        return nullptr;
    }
    auto d = std::make_unique<LibVideoDecoder>(*f);
    if (!d->open(pathUtf8, info, error, hw))
        return nullptr;
    return d;
}

std::vector<double> indexLibraryVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop) {
    std::vector<double> times;
    const Ffmpeg* f = ffmpeg();
    if (!f)
        return times;
    const FfmpegAbi& a = *f->abi;
    void* format = nullptr;
    if (f->avformat_open_input(&format, pathUtf8.c_str(), nullptr, nullptr) < 0 || !format)
        return times;
    void* packet = f->av_packet_alloc();
    const int stream = f->avformat_find_stream_info(format, nullptr) >= 0 && packet
                           ? f->av_find_best_stream(format, av::kMediaVideo, -1, -1, nullptr, 0)
                           : -1;
    if (stream >= 0 && static_cast<unsigned>(stream) < Ffmpeg::field<unsigned>(format, a.fmtNbStreams)) {
        // the same time base and start as LibVideoDecoder, so the times match its frames' pts
        void* st = Ffmpeg::field<void**>(format, a.fmtStreams)[stream];
        av::Rational tb = Ffmpeg::field<av::Rational>(st, a.stTimeBase);
        if (tb.num <= 0 || tb.den <= 0)
            tb = {1, av::kTimeBase};
        const auto start = Ffmpeg::field<std::int64_t>(st, a.stStartTime);
        const std::int64_t startTs = start == av::kNoPts ? 0 : start;
        bool ok = true;
        while (!stop && f->av_read_frame(format, packet) >= 0) {
            if (Ffmpeg::field<int>(packet, a.pktStreamIndex) == stream && !(Ffmpeg::field<int>(packet, a.pktFlags) & av::kPktFlagDiscard)) {
                std::int64_t ts = Ffmpeg::field<std::int64_t>(packet, a.pktPts);
                if (ts == av::kNoPts)
                    ts = Ffmpeg::field<std::int64_t>(packet, a.pktDts);
                if (ts == av::kNoPts)
                    ok = false; // no timestamps: no index (the frame grid is used)
                else
                    times.push_back(static_cast<double>(ts - startTs) * tb.num / tb.den);
            }
            f->av_packet_unref(packet);
        }
        if (stop || !ok)
            times.clear();
        finishFrameIndex(times);
    }
    if (packet)
        f->av_packet_free(&packet);
    f->avformat_close_input(&format);
    return times;
}

std::unique_ptr<AudioDecoder> openLibraryAudioDecoder(const std::string& pathUtf8) {
    const Ffmpeg* f = ffmpeg();
    if (!f)
        return nullptr;
    auto d = std::make_unique<LibAudioDecoder>(*f);
    if (!d->open(pathUtf8))
        return nullptr;
    return d;
}

} // namespace lmb::detail
