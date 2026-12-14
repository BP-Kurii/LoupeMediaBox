// The FFmpeg fallback through the ffmpeg/ffprobe programs: ffprobe
// describes the file, ffmpeg writes raw BGRA frames / 48 kHz stereo float
// samples to a pipe. A seek restarts ffmpeg with -ss (accurate: it decodes
// from the keyframe before and drops up to the position). Raw frames carry no
// times: once the frame index (ffprobe's packet times) is known, ffmpeg
// passes every real frame through and the times come from the index (exact
// for variable frame rates too); before that they are counted at the
// stream's average frame rate.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <sstream>

#include "c_numbers.h"
#include "io/file_io.h"
#include "io/process.h"
#include "media/audio_output.h"
#include "media/ffmpeg_api.h"
#include "media/media_decoder.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

struct Programs {
    std::string ffmpeg, ffprobe;
};

std::string inDirectory(const std::string& dir, const std::string& name) {
    std::error_code ec;
    std::filesystem::path p = pathFromUtf8(dir) / pathFromUtf8(name);
#ifdef _WIN32
    p += ".exe";
#endif
    if (!std::filesystem::is_regular_file(p, ec))
        return {};
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

const Programs& programs() {
    static Programs found;
    static std::once_flag once;
    std::call_once(once, [] {
        const char* env = std::getenv("LMB_FFMPEG");
        const std::string setting = env ? env : "";
        if (setting == "none")
            return;
        Programs p;
        if (!setting.empty() && setting != "process") { // a directory
            p.ffmpeg = inDirectory(setting, "ffmpeg");
            p.ffprobe = inDirectory(setting, "ffprobe");
        }
        if (p.ffmpeg.empty() || p.ffprobe.empty()) {
            p.ffmpeg = findExecutable({"ffmpeg"});
            p.ffprobe = findExecutable({"ffprobe"});
        }
        if (!p.ffmpeg.empty() && !p.ffprobe.empty())
            found = p;
    });
    return found;
}

std::string number(double v) {
    return formatFixed(v, 6);
}

double parseNumber(const std::string& s) {
    if (s.empty() || s == "N/A")
        return 0.0;
    const std::size_t slash = s.find('/');
    if (slash != std::string::npos) { // a rate like 30000/1001
        double num = 0.0, den = 0.0;
        detail::parseNumber(std::string_view(s).substr(0, slash), num);
        detail::parseNumber(std::string_view(s).substr(slash + 1), den);
        return den > 0 ? num / den : 0.0;
    }
    double v = 0.0; // ffprobe prints numbers with a '.', whatever this process's locale is
    detail::parseNumber(s, v);
    return v;
}

// ffprobe's description of a file: [STREAM] sections and [FORMAT] as key=value maps.
struct Probe {
    std::vector<std::map<std::string, std::string>> streams;
    std::map<std::string, std::string> format;
    const std::map<std::string, std::string>* first(const std::string& type) const {
        for (const auto& s : streams)
            if (auto it = s.find("codec_type"); it != s.end() && it->second == type)
                return &s;
        return nullptr;
    }
};

bool probe(const std::string& path, Probe& out, std::string& error) {
    const Programs& p = programs();
    std::string text;
    if (!captureOutput({p.ffprobe, "-v", "error", "-protocol_whitelist", kFfmpegProtocols, "-show_entries",
                        "format=duration:stream=codec_type,width,height,avg_frame_rate,r_frame_rate,duration,pix_fmt", "-of", "default",
                        ffmpegInput(path)},
                       30000, 1 << 20, text, error))
        return false;
    std::istringstream in(text);
    std::string line;
    std::map<std::string, std::string>* section = nullptr;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line == "[STREAM]") {
            out.streams.emplace_back();
            section = &out.streams.back();
        } else if (line == "[FORMAT]") {
            section = &out.format;
        } else if (!line.empty() && line.front() == '[') {
            section = nullptr;
        } else if (const std::size_t eq = line.find('='); section && eq != std::string::npos) {
            (*section)[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    if (out.streams.empty()) {
        error = "ffmpeg: cannot open the file";
        return false;
    }
    return true;
}

std::string get(const std::map<std::string, std::string>& m, const std::string& key) {
    const auto it = m.find(key);
    return it == m.end() ? std::string() : it->second;
}

// ffmpeg 5.1+ has -fps_mode; older ones only -vsync
bool hasFpsMode() {
    const std::string v = processFfmpegVersion(); // "6.1.1-3ubuntu5", "n7.0", "N-112345-g..." (git: new)
    std::size_t i = 0;
    while (i < v.size() && !(v[i] >= '0' && v[i] <= '9'))
        ++i;
    if (i > 0 && v[0] == 'N')
        return true;
    const int major = std::atoi(v.c_str() + i);
    const std::size_t dot = v.find('.', i);
    const int minor = dot == std::string::npos ? 0 : std::atoi(v.c_str() + dot + 1);
    return major > 5 || (major == 5 && minor >= 1) || major == 0;
}

bool pixelFormatHasAlpha(const std::string& f) {
    for (const char* a : {"yuva", "rgba", "bgra", "argb", "abgr", "gbrap", "ya8", "ya16", "pal8"})
        if (f.rfind(a, 0) == 0)
            return true;
    return false;
}

// ---- video ----------------------------------------------------------------------

class ProcessVideoDecoder : public VideoDecoder {
public:
    ProcessVideoDecoder(std::string path, int width, int height, double frameDuration, bool alpha, HardwareDecoding hw, int bits = 8)
        : path_(std::move(path)), width_(width), height_(height), frameDuration_(frameDuration), alpha_(alpha), hw_(hw), bits_(bits) {}

    int sourceBits() const override { return bits_; }

    int decodeNext(Image& image, double& pts, double dropBefore, const std::function<Image(int, int)>& acquire, DeepImage* deep) override {
        if (ended_)
            return 0;
        const bool wantDeep = deep && bits_ > 8;
        if (process_ && (wantDeep != procDeep_ || outLevel_ != procLevel_)) { // other pixels: ffmpeg again from the next frame
            startAt_ = times_ ? (nextIndex_ < times_->size() ? (*times_)[nextIndex_] : startAt_) : nextPts_;
            process_.reset();
        }
        if (!process_) {
            procDeep_ = wantDeep;
            if (!start())
                return ended_ ? 0 : -1;
        }
        const int w = reducedLength(width_, procLevel_), h = reducedLength(height_, procLevel_);
        const std::size_t pixels = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
        for (;;) {
            Image img = acquire(w, h);
            if (img.isNull())
                return -1;
            if (procDeep_) {
                deep->resize(w, h);
                if (process_->read(deep->px.data(), pixels * 8u) < pixels * 8u) {
                    process_.reset();
                    ended_ = true;
                    return 0;
                }
            } else if (process_->read(img.data(), pixels * 4u) < pixels * 4u) {
                process_.reset();
                ended_ = true;
                return 0;
            }
            double p;
            if (times_) {
                const std::vector<double>& t = *times_;
                p = nextIndex_ < t.size() ? t[nextIndex_] : (t.empty() ? 0.0 : t.back()) + static_cast<double>(nextIndex_ - t.size() + 1) * frameDuration_;
                ++nextIndex_;
            } else {
                p = nextPts_;
                nextPts_ += frameDuration_;
            }
            if (p + 1e-9 < dropBefore)
                continue;
            if (procDeep_) {
                if (alpha_)
                    premultiplyDeep(deep->px.data(), pixels);
                deepTo8(*deep, img);
            } else {
                if (deep)
                    *deep = DeepImage{}; // 8 bits: nothing deeper
                if (alpha_)
                    premultiplyBgra(img.data(), pixels);
            }
            image = std::move(img);
            pts = p;
            return 1;
        }
    }

    void seekTo(double t) override {
        process_.reset(); // a new ffmpeg starts at the frame containing t
        startAt_ = t;
        ended_ = false;
    }

    bool setOutputLevel(int level) override { // (a change restarts ffmpeg at the next frame, with -vf scale)
        outLevel_ = std::clamp(level, 0, 6);
        return true;
    }

    bool setFrameTimes(std::shared_ptr<const std::vector<double>> times) override {
        if (!times || times->empty() || times_)
            return false;
        times_ = std::move(times);
        process_.reset(); // the next start passes the real frames through
        return true;
    }

private:
    bool start() {
        std::vector<std::string> argv = {programs().ffmpeg, "-nostdin", "-v", "error", "-noautorotate"};
        double ss = 0;
        if (times_) {
            // the frame containing startAt_; -ss halfway after the frame before it:
            // ffmpeg outputs the frames from there on
            const std::vector<double>& t = *times_;
            const auto j = static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, std::upper_bound(t.begin(), t.end(), startAt_ + 1e-6) - t.begin() - 1));
            if (j >= t.size()) {
                ended_ = true;
                return false;
            }
            nextIndex_ = j;
            ss = j > 0 ? (t[j - 1] + t[j]) / 2 : 0.0;
        } else {
            // the frame containing startAt_ on the average frame grid; -ss half a frame earlier
            const double k = startAt_ > 0 ? std::floor(startAt_ / frameDuration_ + 1e-6) : 0.0;
            nextPts_ = k * frameDuration_;
            ss = k > 0 ? nextPts_ - frameDuration_ / 2 : 0.0;
        }
        if (ss > 0) {
            argv.push_back("-ss");
            argv.push_back(number(ss));
        }
        if (hw_ != HardwareDecoding::Off && hardwareDecodingFaultForTests() == 0) { // (tests with faults: never the GPU)
            // ffmpeg falls back to software by itself when the device doesn't work, and
            // downloads the frames for -pix_fmt bgra
            const std::vector<const char*> names = hardwareDeviceNames(hw_);
            argv.push_back("-hwaccel");
            argv.push_back(hw_ == HardwareDecoding::Auto || names.empty() ? "auto" : names.front());
        }
        for (const char* a : {"-protocol_whitelist", kFfmpegProtocols, "-i"})
            argv.push_back(a);
        argv.push_back(ffmpegInput(path_));
        for (const char* a : {"-map", "0:v:0", "-an", "-sn", "-dn"})
            argv.push_back(a);
        procLevel_ = outLevel_;
        if (procLevel_ > 0) { // reduced by swscale (bilinear, as the libraries do)
            argv.push_back("-vf");
            argv.push_back("scale=" + std::to_string(reducedLength(width_, procLevel_)) + ":" +
                           std::to_string(reducedLength(height_, procLevel_)) + ":flags=bilinear");
        }
        if (times_) { // every frame once, no duplicates or drops for a constant rate
            argv.push_back(hasFpsMode() ? "-fps_mode" : "-vsync");
            argv.push_back("passthrough");
        }
        for (const char* a : {"-f", "rawvideo", "-pix_fmt", procDeep_ ? "bgra64le" : "bgra", "-"})
            argv.push_back(a);
        std::string error;
        process_ = ChildProcess::start(argv, error);
        return process_ != nullptr;
    }

    std::string path_;
    int width_, height_;
    double frameDuration_;
    bool alpha_;
    HardwareDecoding hw_;
    int bits_ = 8;          // bits per channel of the source (ffprobe's pix_fmt)
    bool procDeep_ = false; // the running ffmpeg outputs 16-bit BGRA
    int outLevel_ = 0;      // the reduction wanted (setOutputLevel)
    int procLevel_ = 0;     // the running ffmpeg's
    std::unique_ptr<ChildProcess> process_;
    double startAt_ = 0;
    double nextPts_ = 0;           // without an index: counted times
    std::shared_ptr<const std::vector<double>> times_; // the frame index, once known
    std::size_t nextIndex_ = 0;
    bool ended_ = false;
};

// ---- audio ----------------------------------------------------------------------

class ProcessAudioDecoder : public AudioDecoder {
public:
    ProcessAudioDecoder(std::string path, double duration) : path_(std::move(path)), duration_(duration) {}

    int decodeSome(std::vector<float>& out, double& firstPts) override {
        if (ended_)
            return 0;
        if (!process_) {
            std::vector<std::string> argv = {programs().ffmpeg, "-nostdin", "-v", "error"};
            if (startAt_ > 0) {
                argv.push_back("-ss");
                argv.push_back(number(startAt_));
            }
            for (const char* a : {"-protocol_whitelist", kFfmpegProtocols, "-i"})
                argv.push_back(a);
            argv.push_back(ffmpegInput(path_));
            for (const char* a : {"-map", "0:a:0", "-vn", "-sn", "-dn", "-ac", "2", "-ar", "48000", "-f", "f32le", "-"})
                argv.push_back(a);
            std::string error;
            process_ = ChildProcess::start(argv, error);
            if (!process_)
                return -1;
            position_ = startAt_;
        }
        constexpr int kChunk = 2048; // frames (~43 ms)
        out.resize(static_cast<std::size_t>(kChunk) * kAudioChannels);
        const std::size_t got = process_->read(out.data(), out.size() * sizeof(float));
        const int frames = static_cast<int>(got / (sizeof(float) * kAudioChannels));
        if (frames == 0) {
            process_.reset();
            ended_ = true;
            return 0;
        }
        out.resize(static_cast<std::size_t>(frames) * kAudioChannels);
        firstPts = position_;
        position_ += static_cast<double>(frames) / kAudioRate;
        return frames;
    }

    void seekTo(double t) override {
        process_.reset();
        startAt_ = std::max(0.0, t);
        ended_ = false;
    }

    double duration() const override { return duration_; }

private:
    std::string path_;
    double duration_;
    std::unique_ptr<ChildProcess> process_;
    double startAt_ = 0;
    double position_ = 0;
    bool ended_ = false;
};

} // namespace

bool processBackendAvailable() { return !programs().ffmpeg.empty(); }

std::string processFfmpegVersion() {
    if (!processBackendAvailable())
        return {};
    static const std::string version = [] {
        std::string out, error;
        if (!captureOutput({programs().ffmpeg, "-version"}, 10000, 4096, out, error))
            return std::string("unknown");
        std::istringstream in(out); // "ffmpeg version 6.1.1-3ubuntu5 Copyright ..."
        std::string a, b, v;
        in >> a >> b >> v;
        return a == "ffmpeg" && b == "version" && !v.empty() ? v : std::string("unknown");
    }();
    return version;
}

std::unique_ptr<VideoDecoder> openProcessVideoDecoder(const std::string& pathUtf8, VideoInfo& info, std::string& error, HardwareDecoding hw) {
    if (!processBackendAvailable()) {
        error = "ffmpeg not found";
        return nullptr;
    }
    Probe pr;
    if (!probe(pathUtf8, pr, error))
        return nullptr;
    info.duration = parseNumber(get(pr.format, "duration"));
    const auto* v = pr.first("video");
    if (!v) {
        const auto* a = pr.first("audio");
        if (!a) {
            error = "ffmpeg: no video or audio stream";
            return nullptr;
        }
        info.hasVideo = false;
        info.duration = std::max(info.duration, parseNumber(get(*a, "duration")));
        return std::make_unique<ProcessVideoDecoder>(pathUtf8, 0, 0, 1.0, false, HardwareDecoding::Off); // unused, but a valid decoder
    }
    const int w = static_cast<int>(parseNumber(get(*v, "width"))), h = static_cast<int>(parseNumber(get(*v, "height")));
    if (w <= 0 || h <= 0 || static_cast<std::int64_t>(w) * h > decodeLimits().maxPixels) {
        error = "ffmpeg: unsupported video size";
        return nullptr;
    }
    double rate = parseNumber(get(*v, "avg_frame_rate"));
    if (!(rate > 0 && rate < 1000))
        rate = parseNumber(get(*v, "r_frame_rate"));
    info.frameDuration = rate > 0 && rate < 1000 ? 1.0 / rate : 1.0 / 25.0;
    if (const double d = parseNumber(get(*v, "duration")); d > 0)
        info.duration = d;
    info.hasVideo = true;
    const std::string pixFmt = get(*v, "pix_fmt");
    return std::make_unique<ProcessVideoDecoder>(pathUtf8, w, h, info.frameDuration, pixelFormatHasAlpha(pixFmt), hw, bitsOfPixelFormat(pixFmt));
}

std::vector<double> indexProcessVideoFrames(const std::string& pathUtf8, const std::atomic<bool>& stop) {
    std::vector<double> times;
    if (!processBackendAvailable())
        return times;
    std::string error;
    auto proc = ChildProcess::start({programs().ffprobe, "-v", "error", "-protocol_whitelist", kFfmpegProtocols, "-select_streams", "v:0",
                                     "-show_entries", "stream=start_time:packet=pts_time,dts_time,flags", "-of", "csv", ffmpegInput(pathUtf8)},
                                    error);
    if (!proc)
        return times;
    double start = 0;
    bool ok = true;
    std::string pending;
    char buf[4096];
    auto line = [&](const std::string& l) { // "packet,<pts>,<dts>,<flags>" / "stream,<start>"
        std::vector<std::string> f;
        std::size_t a = 0;
        for (std::size_t b; (b = l.find(',', a)) != std::string::npos; a = b + 1)
            f.push_back(l.substr(a, b - a));
        f.push_back(l.substr(a));
        if (f[0] == "stream" && f.size() >= 2) {
            start = parseNumber(f[1]);
        } else if (f[0] == "packet" && f.size() >= 4) {
            if (f[3].find('D') != std::string::npos)
                return; // discarded (edit list)
            const std::string& t = f[1].empty() || f[1] == "N/A" ? f[2] : f[1];
            if (t.empty() || t == "N/A")
                ok = false;
            else
                times.push_back(parseNumber(t));
        }
    };
    for (;;) {
        if (stop) {
            proc->kill();
            return {};
        }
        const std::size_t n = proc->read(buf, sizeof buf);
        pending.append(buf, n);
        for (std::size_t nl; (nl = pending.find('\n')) != std::string::npos; pending.erase(0, nl + 1)) {
            std::string l = pending.substr(0, nl);
            if (!l.empty() && l.back() == '\r')
                l.pop_back();
            if (!l.empty())
                line(l);
        }
        if (n < sizeof buf)
            break;
    }
    if (!pending.empty())
        line(pending);
    if (!ok)
        return {};
    for (double& t : times)
        t -= start;
    finishFrameIndex(times);
    return times;
}

std::unique_ptr<AudioDecoder> openProcessAudioDecoder(const std::string& pathUtf8) {
    if (!processBackendAvailable())
        return nullptr;
    Probe pr;
    std::string error;
    if (!probe(pathUtf8, pr, error))
        return nullptr;
    const auto* a = pr.first("audio");
    if (!a)
        return nullptr;
    double duration = parseNumber(get(*a, "duration"));
    if (duration <= 0)
        duration = parseNumber(get(pr.format, "duration"));
    return std::make_unique<ProcessAudioDecoder>(pathUtf8, duration);
}

} // namespace lmb::detail
