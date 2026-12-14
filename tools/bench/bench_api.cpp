// Times the public API the way a host uses it, through the shared library: property reads and
// writes, layer creation, events, and whole frames rendered into a buffer. It shows what the
// library's call boundary costs next to the work behind it. Run on a quiet machine:
// lmb_bench_api [--runs N].

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lmb/lmb.h"

using namespace lmb;

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

// A photo-like 1080p picture: gradients, hard edges and noise.
Image picture(int w, int h) {
    Image img(w, h);
    unsigned seed = 1;
    for (int y = 0; y < h; ++y) {
        std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < w; ++x, p += 4) {
            seed = seed * 1103515245u + 12345u;
            const int noise = static_cast<int>(seed >> 28) - 8;
            const int edge = ((x / 97 + y / 61) & 1) * 60;
            p[0] = static_cast<std::uint8_t>(std::clamp(x * 255 / w + noise, 0, 255));
            p[1] = static_cast<std::uint8_t>(std::clamp(y * 200 / h + edge + noise, 0, 255));
            p[2] = static_cast<std::uint8_t>(std::clamp(128 + static_cast<int>(60.0 * std::sin(x * 0.02)) + noise, 0, 255));
            p[3] = 255;
        }
    }
    return img;
}

// Nanoseconds per call of fn, the median of `runs` rounds of n calls.
template <typename Fn>
double nsPerCall(int runs, int n, Fn&& fn) {
    std::vector<double> t;
    for (int r = 0; r < runs; ++r) {
        const auto t0 = Clock::now();
        for (int i = 0; i < n; ++i)
            fn(i);
        t.push_back(msSince(t0) * 1e6 / n);
    }
    return median(t);
}

volatile double sink = 0.0;

} // namespace

int main(int argc, char** argv) {
    int runs = 7;
    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--runs") == 0 && i + 1 < argc)
            runs = std::max(1, std::atoi(argv[++i]));

    LoupeMediaBox box;
    box.setViewportSize({1600, 900});
    Layer& layer = box.layers.add();
    layer.setImage(picture(1920, 1080));
    box.zoom.zoomFit();

    std::printf("%-44s %10s\n", "call", "ns/call");
    std::printf("%-44s %10.2f\n", "box.zoom.factor (read)",
                nsPerCall(runs, 2'000'000, [&](int) { sink = sink + box.zoom.factor; }));
    std::printf("%-44s %10.2f\n", "layer.opacity (read)",
                nsPerCall(runs, 2'000'000, [&](int) { sink = sink + layer.opacity; }));
    std::printf("%-44s %10.2f\n", "layer.image().width()",
                nsPerCall(runs, 2'000'000, [&](int) { sink = sink + layer.image().width(); }));
    std::printf("%-44s %10.2f\n", "box.layers.count()",
                nsPerCall(runs, 2'000'000, [&](int) { sink = sink + static_cast<double>(box.layers.count()); }));
    std::printf("%-44s %10.2f\n", "layer.opacity = x (write, redraw request)",
                nsPerCall(runs, 200'000, [&](int i) { layer.opacity = (i & 1) ? 1.0 : 0.5; }));
    std::printf("%-44s %10.2f\n", "box.onZoomChange.connect + disconnect",
                nsPerCall(runs, 200'000, [&](int) { box.onZoomChange.connect([](double) {}).disconnect(); }));
    std::printf("%-44s %10.2f\n", "layers.add() + remove (empty layer)",
                nsPerCall(runs, 20'000, [&](int) { box.layers.add(); box.layers.remove(box.layers.count() - 1); }));

    // Whole frames: the view changes every frame so no cached frame is reused.
    std::vector<std::uint8_t> buffer(1600u * 900u * 4u);
    const RenderTarget target{buffer.data(), 1600, 900, 1600 * 4};
    std::printf("\n%-44s %10s\n", "frame 1600x900 from 1080p", "ms");
    const struct {
        const char* name;
        Interpolation interp;
        double factor;
    } cases[] = {{"nearest, fit", Interpolation::Nearest, 0.0},
                 {"bilinear, fit", Interpolation::Bilinear, 0.0},
                 {"nearest, 300 %", Interpolation::Nearest, 3.0}};
    for (const auto& c : cases) {
        box.zoom.interpolation = c.interp;
        if (c.factor > 0.0)
            box.zoom.zoomTo(c.factor);
        else
            box.zoom.zoomFit();
        std::vector<double> t;
        for (int r = 0; r < runs * 6; ++r) {
            box.zoom.panBy((r & 1) ? 1.0 : -1.0, 0.0);
            const auto t0 = Clock::now();
            box.render(target);
            t.push_back(msSince(t0));
        }
        std::printf("%-44s %10.2f\n", c.name, median(t));
    }
    return 0;
}
