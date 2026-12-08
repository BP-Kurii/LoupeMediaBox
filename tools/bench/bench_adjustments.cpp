// Times every layer adjustment on its own for 1080p and 4K frames (the CPU, as playback runs
// them: one frame after the other, with the temporal state carried along) and compares them with
// a frame's time at 30 and 60 fps. Run on a quiet machine: lmb_bench_adjustments [--4k-only]
// [--runs N].

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "adjust.h"
#include "lmb/adjustments.h"
#include "lmb/image.h"

using namespace lmb;

namespace {

// A video-like frame: gradients, a checker of hard edges (every 61/97 px), smooth texture and
// noise (the filters' work depends on content).
Image frame(int w, int h, unsigned seed) {
    Image img(w, h);
    for (int y = 0; y < h; ++y) {
        std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < w; ++x, p += 4) {
            seed = seed * 1103515245u + 12345u;
            const int noise = static_cast<int>(seed >> 28) - 8;
            const int edge = ((x / 97 + y / 61) & 1) * 60;
            p[0] = static_cast<std::uint8_t>(std::clamp(x * 255 / w + noise, 0, 255));
            p[1] = static_cast<std::uint8_t>(std::clamp(y * 200 / h + edge + noise, 0, 255));
            p[2] = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(60.0 * std::sin(x * 0.02) * std::cos(y * 0.015)) + noise, 0, 255));
            p[3] = 255;
        }
    }
    return img;
}

struct Effect {
    const char* name;
    std::function<void(AdjustmentSettings&)> set;
};

} // namespace

int main(int argc, char** argv) {
    bool only4k = false;
    int runs = 9;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--4k-only") == 0)
            only4k = true;
        else if (std::strcmp(argv[i], "--runs") == 0 && i + 1 < argc)
            runs = std::max(3, std::atoi(argv[++i]));
    }
    const std::vector<Effect> effects = {
        {"brightness/contrast/gamma", [](AdjustmentSettings& s) { s.brightness = 0.1; s.contrast = 1.2; s.gamma = 1.1; }},
        {"saturation/hue", [](AdjustmentSettings& s) { s.saturation = 1.3; s.hue = 20; }},
        {"sharpen (r 1)", [](AdjustmentSettings& s) { s.sharpen = 1.0; }},
        {"sharpen (r 3)", [](AdjustmentSettings& s) { s.sharpen = 1.0; s.sharpenRadius = 3.0; }},
        {"grain", [](AdjustmentSettings& s) { s.grainVariance = 25; }},
        {"threshold", [](AdjustmentSettings& s) { s.threshold = true; }},
        {"deblock", [](AdjustmentSettings& s) { s.deblock = 0.6; }},
        {"dering", [](AdjustmentSettings& s) { s.dering = 0.6; }},
        {"deband", [](AdjustmentSettings& s) { s.deband = 0.6; }},
        {"denoise luma spatial", [](AdjustmentSettings& s) { s.denoiseLumaSpatial = 4; }},
        {"denoise chroma spatial", [](AdjustmentSettings& s) { s.denoiseChromaSpatial = 3; }},
        {"denoise temporal (luma+chroma)", [](AdjustmentSettings& s) { s.denoiseLumaTemporal = 6; s.denoiseChromaTemporal = 4; }},
        {"anti-flicker", [](AdjustmentSettings& s) { s.antiFlicker = 10; }},
        {"shadows/highlights", [](AdjustmentSettings& s) { s.shadows = 0.4; s.highlights = 0.3; }},
        {"typical mix (denoise+sharpen+deband)", [](AdjustmentSettings& s) {
             s.denoiseLumaSpatial = 4; s.denoiseLumaTemporal = 6; s.sharpen = 0.8; s.deband = 0.5; }},
    };
    struct Res { const char* label; int w, h; };
    std::vector<Res> sizes;
    if (!only4k)
        sizes.push_back({"1080p", 1920, 1080});
    sizes.push_back({"4K", 3840, 2160});

    std::printf("%-38s", "effect (ms per frame, median)");
    for (const Res& r : sizes)
        std::printf(" %9s", r.label);
    std::printf("   budget: 33.3 ms (30 fps), 16.7 ms (60 fps); the decoding and drawing need their share too\n");
    std::vector<Image> sources[2];
    for (std::size_t k = 0; k < sizes.size(); ++k)
        for (unsigned f = 0; f < 3; ++f)
            sources[k].push_back(frame(sizes[k].w, sizes[k].h, 7 + f));
    for (const Effect& e : effects) {
        AdjustmentSettings s;
        e.set(s);
        std::printf("%-38s", e.name);
        for (std::size_t k = 0; k < sizes.size(); ++k) {
            detail::TemporalState a, b;
            detail::TemporalState* prev = &a;
            detail::TemporalState* next = &b;
            bool first = true;
            std::vector<double> ms;
            Image out;
            for (int i = 0; i < runs + 1; ++i) {
                const Image& src = sources[k][static_cast<std::size_t>(i) % sources[k].size()];
                const auto t0 = std::chrono::steady_clock::now();
                detail::applyAdjustments(src, out, s, static_cast<std::uint32_t>(i), first ? nullptr : prev, next);
                const auto t1 = std::chrono::steady_clock::now();
                std::swap(prev, next);
                first = false;
                if (i > 0) // (the first run warms the caches and the thread pool)
                    ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            }
            std::sort(ms.begin(), ms.end());
            const double med = ms[ms.size() / 2];
            std::printf(" %7.1f%s", med, med > 33.3 ? "!!" : med > 16.7 ? "! " : "  ");
        }
        std::printf("\n");
    }
    std::printf("(!: over the 60 fps budget, !!: over the 30 fps budget)\n");
    return 0;
}
