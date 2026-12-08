// The multi-frame still enhancement (media/still_enhance.cpp) on synthetic
// frames: a known picture, moved per frame (sub-pixel), plus fresh noise.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "lmbtest.h"
#include "lmb/lmb.h"
#include "media/still_enhance.h"

using namespace lmb;

namespace {

// a picture with smooth parts, hard edges and fine texture, defined everywhere (for sub-pixel moves)
double picture(double x, double y, int variant) {
    const double v = variant == 0 ? 1.0 : -1.0;
    double p = 128 + 50 * std::sin(x * 0.11 * v) * std::cos(y * 0.09);
    p += (static_cast<int>(std::floor(x / 13.0) + std::floor(y / 11.0)) % 2 == 0) ? 35 : -35;
    p += 12 * std::sin(x * 0.9 + y * 0.7);
    return p;
}

struct Rng {
    std::uint32_t s;
    double uniform() {
        s = s * 1664525u + 1013904223u;
        return (s >> 8) / static_cast<double>(1u << 24);
    }
    double gauss() { // sum of uniforms
        double g = 0;
        for (int i = 0; i < 6; ++i)
            g += uniform();
        return (g - 3.0) * std::sqrt(2.0);
    }
};

Image frame(int w, int h, double dx, double dy, double noise, std::uint32_t seed, int variant = 0) {
    Image img(w, h);
    Rng rng{seed};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double base = picture(x - dx, y - dy, variant);
            std::uint8_t c[3];
            for (int ch = 0; ch < 3; ++ch) // slightly different channels, own noise each
                c[ch] = static_cast<std::uint8_t>(std::clamp(base + ch * 6 - 6 + rng.gauss() * noise, 0.0, 255.0) + 0.5);
            img.setPixelColor(x, y, Color::fromRgb(c[2], c[1], c[0]));
        }
    return img;
}

// mean squared error against the clean picture, away from the borders
double mse(const Image& img, double dx, double dy, int variant = 0) {
    double s = 0;
    int n = 0;
    for (int y = 24; y < img.height() - 24; ++y)
        for (int x = 24; x < img.width() - 24; ++x) {
            const Color c = img.pixelColor(x, y);
            const double base = picture(x - dx, y - dy, variant);
            const double e[3] = {c.b - std::clamp(base - 6, 0.0, 255.0), c.g - std::clamp(base, 0.0, 255.0), c.r - std::clamp(base + 6, 0.0, 255.0)};
            s += (e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) / 3;
            ++n;
        }
    return s / n;
}

Image run(const std::vector<Image>& frames, std::size_t center, detail::StillEnhanceStats* stats = nullptr) {
    std::vector<const Image*> p;
    for (const Image& f : frames)
        p.push_back(&f);
    std::atomic<bool> stop{false};
    return detail::enhanceStill(p, center, stop, stats);
}
} // namespace

TEST_CASE("still enhance: a static scene loses most of its noise") {
    std::vector<Image> frames;
    for (int i = 0; i < 7; ++i)
        frames.push_back(frame(160, 120, 0, 0, 8.0, 100 + i));
    detail::StillEnhanceStats st;
    const Image out = run(frames, 3, &st);
    REQUIRE(!out.isNull());
    const double before = mse(frames[3], 0, 0), after = mse(out, 0, 0);
    std::printf("    static: MSE %.1f -> %.1f, sigma %.1f, weight share %.2f\n", before, after, st.noiseSigma, st.weightShare);
    CHECK(after < before * 0.4);
    CHECK_EQ(st.neighborsUsed, 6);
    CHECK(std::abs(st.noiseSigma - 8.0) < 3.0);
}

TEST_CASE("still enhance: moving content is aligned (sub-pixel), no ghosts") {
    const double vx = 1.35, vy = -0.6; // per frame
    std::vector<Image> frames;
    for (int i = 0; i < 7; ++i)
        frames.push_back(frame(160, 120, (i - 3) * vx, (i - 3) * vy, 8.0, 200 + i));
    const Image out = run(frames, 3);
    REQUIRE(!out.isNull());
    const double before = mse(frames[3], 0, 0), after = mse(out, 0, 0);
    std::printf("    moving: MSE %.1f -> %.1f\n", before, after);
    CHECK(after < before * 0.55);
    // a fast move (beyond the coarse search per frame step) also works
    std::vector<Image> fast;
    for (int i = 0; i < 5; ++i)
        fast.push_back(frame(192, 144, (i - 2) * 9.5, (i - 2) * 4.25, 8.0, 300 + i));
    const Image outFast = run(fast, 2);
    const double b2 = mse(fast[2], 0, 0), a2 = mse(outFast, 0, 0);
    std::printf("    fast:   MSE %.1f -> %.1f\n", b2, a2);
    CHECK(a2 < b2 * 0.6);
}

TEST_CASE("still enhance: frames of another scene are not mixed in") {
    // a scene cut after the reference: the later frames show something else
    std::vector<Image> frames;
    for (int i = 0; i < 7; ++i)
        frames.push_back(frame(160, 120, 0, 0, 8.0, 400 + i, i > 3 ? 1 : 0));
    detail::StillEnhanceStats st;
    const Image out = run(frames, 3, &st);
    REQUIRE(!out.isNull());
    const double before = mse(frames[3], 0, 0), after = mse(out, 0, 0);
    std::printf("    cut:    MSE %.1f -> %.1f (other scene vs ours: %.0f)\n", before, after, mse(frames[5], 0, 0));
    CHECK(after < before * 0.6); // the three frames before the cut still help
    // only other-scene neighbors: about the reference itself, never worse
    std::vector<Image> alone = {frames[3], frames[4], frames[5], frames[6]};
    const Image out2 = run(alone, 0);
    const double a2 = mse(out2, 0, 0);
    std::printf("    alone:  MSE %.1f -> %.1f\n", before, a2);
    CHECK(a2 < before * 1.05);
}

TEST_CASE("still enhance: a clean picture stays sharp; invalid input and stop") {
    std::vector<Image> frames;
    for (int i = 0; i < 5; ++i)
        frames.push_back(frame(128, 96, (i - 2) * 0.5, 0, 0.0, 1));
    const Image out = run(frames, 2);
    REQUIRE(!out.isNull());
    CHECK(mse(out, 0, 0) < 2.0); // no blur from the alignment
    // invalid
    std::atomic<bool> stop{false};
    CHECK(detail::enhanceStill({&frames[0]}, 0, stop).isNull()); // no neighbors
    CHECK(detail::enhanceStill({&frames[0], &frames[1]}, 5, stop).isNull());
    const Image other(64, 64);
    CHECK(detail::enhanceStill({&frames[0], &other}, 0, stop).isNull()); // a different size is no neighbor
    stop = true;
    CHECK(detail::enhanceStill({&frames[0], &frames[1]}, 0, stop).isNull());
}

TEST_CASE("still enhance: a fade (brightness changing per frame) is not mixed in") {
    // the neighbors get brighter frame by frame (a fade to white): mixing them in would brighten the still
    std::vector<Image> frames;
    for (int i = 0; i < 7; ++i) {
        Image f = frame(160, 120, 0, 0, 10.0, 500 + i);
        const int add = i > 3 ? (i - 3) * 6 : 0; // only after the reference: one-sided
        for (int y = 0; y < f.height(); ++y)
            for (int x = 0; x < f.width(); ++x) {
                const Color c = f.pixelColor(x, y);
                auto up = [&](std::uint8_t v) { return static_cast<std::uint8_t>(std::min(255, v + add)); };
                f.setPixelColor(x, y, Color::fromRgb(up(c.r), up(c.g), up(c.b)));
            }
        frames.push_back(std::move(f));
    }
    const Image out = run(frames, 3);
    REQUIRE(!out.isNull());
    double shift = 0;
    int n = 0;
    for (int y = 10; y < 110; ++y)
        for (int x = 10; x < 150; ++x) {
            shift += out.pixelColor(x, y).g - frames[3].pixelColor(x, y).g;
            ++n;
        }
    shift /= n;
    const double before = mse(frames[3], 0, 0), after = mse(out, 0, 0);
    std::printf("    fade:   brightness shift %.2f, MSE %.1f -> %.1f\n", shift, before, after);
    CHECK(std::abs(shift) < 1.0);
    CHECK(after < before * 0.7); // the frames before still help
}

namespace {
// a 16x16 tile of garbage (a transmission error) at tile (tx, ty)
void breakTile(Image& img, int tx, int ty) {
    Rng rng{777};
    for (int y = ty * 16; y < ty * 16 + 16; ++y)
        for (int x = tx * 16; x < tx * 16 + 16; ++x)
            img.setPixelColor(x, y, Color::fromRgb(static_cast<std::uint8_t>(rng.uniform() * 255), 20, static_cast<std::uint8_t>(rng.uniform() * 255)));
}
double tileMse(const Image& img, int tx, int ty, double dx, double dy) {
    double s = 0;
    for (int y = ty * 16; y < ty * 16 + 16; ++y)
        for (int x = tx * 16; x < tx * 16 + 16; ++x) {
            const double e = img.pixelColor(x, y).g - std::clamp(picture(x - dx, y - dy, 0), 0.0, 255.0);
            s += e * e;
        }
    return s / 256.0;
}
Image runRepair(const std::vector<Image>& frames, std::size_t center, bool repair, detail::StillEnhanceStats* stats) {
    std::vector<const Image*> p;
    for (const Image& f : frames)
        p.push_back(&f);
    std::atomic<bool> stop{false};
    detail::StillEnhanceOptions o;
    o.repairBlocks = repair;
    return detail::enhanceStill(p, center, stop, stats, o);
}
} // namespace

TEST_CASE("still enhance: a broken block is replaced from the neighbors (still and moving content)") {
    for (double speed : {0.0, 1.5}) {
        std::vector<Image> frames;
        for (int i = 0; i < 5; ++i)
            frames.push_back(frame(160, 112, speed * i, speed * 0.5 * i, 4.0, 100 + static_cast<std::uint32_t>(i)));
        breakTile(frames[2], 4, 3);
        detail::StillEnhanceStats st;
        const Image plain = runRepair(frames, 2, false, &st);
        CHECK_EQ(st.blocksRepaired, 0);
        const Image fixed = runRepair(frames, 2, true, &st);
        const double before = tileMse(plain, 4, 3, speed * 2, speed);
        const double after = tileMse(fixed, 4, 3, speed * 2, speed);
        std::printf("    speed %.1f: broken tile MSE %.0f -> %.1f, %d repaired\n", speed, before, after, st.blocksRepaired);
        CHECK_EQ(st.blocksRepaired, 1);
        CHECK(before > 1000);
        CHECK(after < 40);
    }
}

TEST_CASE("still enhance: no repair without a broken block, or when the neighbors disagree") {
    std::vector<Image> frames;
    for (int i = 0; i < 5; ++i)
        frames.push_back(frame(160, 112, 1.2 * i, 0.4 * i, 4.0, 200 + static_cast<std::uint32_t>(i)));
    detail::StillEnhanceStats st;
    (void)runRepair(frames, 2, true, &st);
    CHECK_EQ(st.blocksRepaired, 0); // clean moving frames: no false alarm
    // a cut right after the reference: the neighbors disagree, the reference is what it is
    std::vector<Image> cut;
    for (int i = 0; i < 5; ++i)
        cut.push_back(frame(160, 112, 0, 0, 4.0, 300 + static_cast<std::uint32_t>(i), i > 2 ? 1 : 0));
    breakTile(cut[2], 2, 2);
    (void)runRepair(cut, 2, true, &st);
    CHECK_EQ(st.blocksRepaired, 0);
}

TEST_CASE("still enhance: dark footage (mostly exact black) is no duplicate") {
    // 8-bit decoded night video: most tiles are black in every frame (exactly equal),
    // only a lit part carries noise. That must not count as a repeated frame.
    std::vector<Image> frames;
    for (int i = 0; i < 5; ++i) {
        Image f = frame(160, 112, 0, 0, 5.0, 400 + static_cast<std::uint32_t>(i));
        for (int y = 0; y < 112; ++y)
            for (int x = 0; x < 160; ++x)
                if (x < 150 || y < 40) // ~94 % black
                    f.setPixelColor(x, y, Color::fromRgb(0, 0, 0));
        frames.push_back(std::move(f));
    }
    detail::StillEnhanceStats st;
    const Image out = run(frames, 2, &st);
    REQUIRE(!out.isNull());
    CHECK(st.neighborsUsed >= 2);
    // and a real repeat still is one
    std::vector<Image> repeated = {frames[1], frames[2], frames[2], frames[3]};
    CHECK(!run(repeated, 1).isNull()); // (frames[1] and [3] still count)
}

TEST_CASE("still enhance: the merge result in 16 bits too (finer than 8)") {
    std::vector<Image> frames;
    for (int i = 0; i < 5; ++i)
        frames.push_back(frame(96, 64, 0, 0, 4.0, 500 + static_cast<std::uint32_t>(i)));
    std::vector<const Image*> p;
    for (const Image& f : frames)
        p.push_back(&f);
    std::atomic<bool> stop{false};
    detail::DeepImage deep;
    detail::StillEnhanceOptions o;
    o.deep = &deep;
    const Image out = detail::enhanceStill(p, 2, stop, nullptr, o);
    REQUIRE(!out.isNull());
    REQUIRE(deep.size() == out.size());
    int fractions = 0, worst = 0;
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x) {
            const int d16 = deep.row(y)[x * 4 + 1], d8 = out.pixelColor(x, y).g;
            worst = std::max(worst, std::abs(d16 - d8 * 257));
            fractions += d16 % 257 != 0;
        }
    CHECK(worst <= 129); // the 8-bit result is the 16-bit one rounded
    CHECK(fractions > 96 * 64 / 2);
}
