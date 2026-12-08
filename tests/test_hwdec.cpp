// Hardware video decoding (box.hardwareDecoding).
//
// These tests never touch the GPU: the fallback paths run with simulated
// faults (setHardwareDecodingFaultForTests), where the "hardware" decoder is
// really the software one. Only the last test uses the GPU, and only when
// LMB_TEST_HWDEC=1 is set (by hand, when nothing else needs the GPU memory).

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "box_impl.h"
#include "lmbtest.h"
#include "media_backends.h"
#include "lmb/lmb.h"
#include "media/ffmpeg_source.h"

using namespace lmb;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;
const char* const kVideos[] = {"/video/frames_h264.mp4", "/video/frames_vp9.webm", "/video/frames_mpeg4.avi"};

int frameNumber(const Layer& l) {
    const Image& img = l.image();
    if (img.isNull())
        return -1;
    int n = 0;
    for (int k = 0; k < 6; ++k)
        if (img.scanLine(img.height() / 2)[(k * 10 + 5) * 4 + 1] > 127)
            n |= 1 << k;
    return n;
}

void settle(LoupeMediaBox& box) {
    const auto start = std::chrono::steady_clock::now();
    while (box.needsTick() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) {
        box.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// Shows frame k (25 fps clips) and checks it.
bool showFrame(LoupeMediaBox& box, const Layer& l, int k, const std::string& what) {
    box.controlPanel.currentTime = (k + 0.5) / 25.0;
    settle(box);
    if (frameNumber(l) == k)
        return true;
    lmbtest::fail(__FILE__, __LINE__, what + ": wanted frame " + std::to_string(k) + ", got " + std::to_string(frameNumber(l)));
    return false;
}

// Resets the simulated fault even when a check throws.
struct Fault {
    explicit Fault(int f) { detail::setHardwareDecodingFaultForTests(f); }
    ~Fault() { detail::setHardwareDecodingFaultForTests(0); }
};

void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}
} // namespace

TEST_CASE("hwdec: off by default") {
    forEachMediaBackend([&](const char*) {
        LoupeMediaBox box;
        CHECK(box.hardwareDecoding == HardwareDecoding::Off);
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kVideos[0]));
        CHECK(!l.isHardwareDecoded());
        CHECK(!box.layers.add().isHardwareDecoded()); // not a media layer
    });
}

TEST_CASE("hwdec: LMB_HWDEC overrides the setting, unknown values mean off") {
    // only the resolution is tested here: nothing is decoded with these values
    using detail::effectiveHardwareDecoding;
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Auto) == HardwareDecoding::Auto); // not set
    setEnv("LMB_HWDEC", "off");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Auto) == HardwareDecoding::Off);
    setEnv("LMB_HWDEC", "none");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Cuda) == HardwareDecoding::Off);
    setEnv("LMB_HWDEC", "cuda");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Off) == HardwareDecoding::Cuda);
    setEnv("LMB_HWDEC", "vaapi");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Off) == HardwareDecoding::Vaapi);
    setEnv("LMB_HWDEC", "auto");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Off) == HardwareDecoding::Auto);
    setEnv("LMB_HWDEC", "gpu-please");
    CHECK(effectiveHardwareDecoding(HardwareDecoding::Auto) == HardwareDecoding::Off);
    setEnv("LMB_HWDEC", nullptr);
    CHECK(detail::hardwareDeviceNames(HardwareDecoding::Off).empty());
    CHECK(detail::hardwareDeviceNames(HardwareDecoding::Auto).size() == 3);
    CHECK(std::string(detail::hardwareDeviceNames(HardwareDecoding::Vdpau).at(0)) == "vdpau");
}

TEST_CASE("hwdec: no working device: software decoding, frame-exact") {
    Fault fault(-1); // creating the device fails
    forEachMediaBackend([&](const char* backend) {
        for (const char* f : kVideos) {
            LoupeMediaBox box;
            box.hardwareDecoding = HardwareDecoding::Auto;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + f));
            CHECK(!l.isHardwareDecoded());
            for (int k : {0, 13, 37, 5, 49})
                showFrame(box, l, k, std::string(backend) + " " + f);
        }
    });
}

TEST_CASE("hwdec: the GPU failing while decoding: continues in software without a gap") {
    Fault fault(12); // the pretended hardware decoder fails at its 12th frame
    detail::setMediaBackendForTests(detail::MediaBackend::Library);
    if (detail::mediaBackend() == detail::MediaBackend::Library) {
        for (const char* f : kVideos) {
            LoupeMediaBox box;
            box.hardwareDecoding = HardwareDecoding::Auto;
            Layer& l = box.layers.add();
            REQUIRE(l.load(kData + f));
            CHECK(l.isHardwareDecoded());
            for (int k = 0; k < 50; ++k)
                if (!showFrame(box, l, k, f))
                    break;
            CHECK(!l.isHardwareDecoded()); // fell back
            showFrame(box, l, 7, f);       // seeking still works
        }
    } else {
        std::printf("    (FFmpeg libraries not found: skipped)\n");
    }
    detail::setMediaBackendForTests(std::nullopt);
}

TEST_CASE("hwdec: switching a loaded video on and off continues at the current frame") {
    Fault fault(1 << 30); // pretended hardware that never fails
    forEachMediaBackend([&](const char* backend) {
        const bool lib = std::string(backend) == "libraries";
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + kVideos[0]));
        auto* src = dynamic_cast<detail::FfmpegSource*>(detail::LayerAccess::media(l));
        REQUIRE(src != nullptr);
        for (int k = 0; k <= 20; ++k)
            showFrame(box, l, k, backend);
        CHECK(!l.isHardwareDecoded());

        auto waitSwitch = [&](long n) {
            const auto start = std::chrono::steady_clock::now();
            while (src->decoderSwitches() < n && std::chrono::steady_clock::now() - start < std::chrono::seconds(5))
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            CHECK_EQ(src->decoderSwitches(), n);
        };
        box.hardwareDecoding = HardwareDecoding::Auto;
        waitSwitch(1);
        CHECK_EQ(l.isHardwareDecoded(), lib); // the program backend doesn't report it
        for (int k = 21; k <= 35; ++k)
            showFrame(box, l, k, std::string(backend) + " after switching on");
        box.hardwareDecoding = HardwareDecoding::Auto; // unchanged: no switch
        box.hardwareDecoding = HardwareDecoding::Off;
        waitSwitch(2);
        CHECK(!l.isHardwareDecoded());
        for (int k = 36; k < 50; ++k)
            showFrame(box, l, k, std::string(backend) + " after switching off");
        showFrame(box, l, 3, backend);
    });
}

TEST_CASE("hwdec: real GPU decoding (only with LMB_TEST_HWDEC=1)") {
    const char* env = std::getenv("LMB_TEST_HWDEC");
    if (!env || std::string(env) != "1") {
        std::printf("    (uses the GPU: set LMB_TEST_HWDEC=1 to run it)\n");
        return;
    }
    detail::setMediaBackendForTests(detail::MediaBackend::Library);
    if (detail::mediaBackend() != detail::MediaBackend::Library) {
        std::printf("    (FFmpeg libraries not found: skipped)\n");
        detail::setMediaBackendForTests(std::nullopt);
        return;
    }
    int onGpu = 0;
    for (const char* f : kVideos) {
        LoupeMediaBox box;
        box.hardwareDecoding = HardwareDecoding::Auto;
        Layer& l = box.layers.add();
        REQUIRE(l.load(kData + f));
        const bool hw = l.isHardwareDecoded();
        onGpu += hw;
        std::printf("    %s: %s\n", f, hw ? "GPU" : "software (no hardware decoder for it)");
        for (int k : {0, 1, 2, 13, 37, 49, 5, 30, 24, 25})
            showFrame(box, l, k, f);
        box.hardwareDecoding = HardwareDecoding::Off; // frees the GPU decoder
    }
    CHECK(onGpu > 0);
    detail::setMediaBackendForTests(std::nullopt);
}
