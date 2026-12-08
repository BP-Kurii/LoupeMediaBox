// The renderer's SIMD row operations against their scalar reference (bit for bit).
#include <random>
#include <vector>

#include "compose_rows.h"
#include "lmbtest.h"

using namespace lmb::detail;

namespace {

std::uint32_t randomPixel(std::mt19937& rng, bool validPremul) {
    std::uniform_int_distribution<int> byte(0, 255), kind(0, 9);
    const int k = kind(rng);
    std::uint32_t a = k == 0 ? 0u : k == 1 ? 255u : static_cast<std::uint32_t>(byte(rng));
    std::uint32_t c[3];
    for (std::uint32_t& v : c)
        v = static_cast<std::uint32_t>(byte(rng)) % (validPremul ? a + 1 : 256u);
    return c[0] | (c[1] << 8) | (c[2] << 16) | (a << 24);
}

} // namespace

TEST_CASE("compose rows: over, background and opacity: SIMD equals the scalar reference") {
    std::mt19937 rng(7);
    for (bool valid : {true, false}) // (also invalid premultiplied input: the same result)
        for (int round = 0; round < 200; ++round) {
            const int n = 1 + static_cast<int>(rng() % 37);
            std::vector<std::uint32_t> src(n), acc(n), bg(n);
            for (int i = 0; i < n; ++i) {
                src[i] = randomPixel(rng, valid);
                acc[i] = randomPixel(rng, valid);
                bg[i] = randomPixel(rng, valid);
            }
            for (std::uint32_t opacity : {255u, 0u, 1u, 128u, 254u, static_cast<std::uint32_t>(rng() % 256)}) {
                std::vector<std::uint32_t> a = acc, b = acc;
                rows::overRow(a.data(), src.data(), n, opacity);
                rows::overRowScalar(b.data(), src.data(), n, opacity);
                REQUIRE(a == b);
            }
            std::vector<std::uint32_t> o1(n), o2(n);
            rows::overBackground(o1.data(), acc.data(), bg.data(), n);
            rows::overBackgroundScalar(o2.data(), acc.data(), bg.data(), n);
            REQUIRE(o1 == o2);
        }
}

TEST_CASE("compose rows: bilinear sampling: SIMD equals the scalar reference") {
    std::mt19937 rng(11);
    for (int round = 0; round < 300; ++round) {
        const int w = 1 + static_cast<int>(rng() % 23), n = 1 + static_cast<int>(rng() % 41);
        std::vector<std::uint32_t> r0(w), r1(w);
        for (int i = 0; i < w; ++i) {
            r0[i] = randomPixel(rng, round % 2 == 0);
            r1[i] = randomPixel(rng, round % 2 == 0);
        }
        std::vector<AxisSample> cols(n);
        for (AxisSample& c : cols) {
            c.valid = rng() % 7 != 0;
            c.i0 = static_cast<int>(rng() % w);
            c.i1 = std::min(w - 1, c.i0 + static_cast<int>(rng() % 2));
            c.w1 = static_cast<std::uint32_t>(rng() % 257);
        }
        const std::uint32_t wy1 = static_cast<std::uint32_t>(rng() % 257);
        std::vector<std::uint32_t> a(n), b(n);
        const auto* p0 = reinterpret_cast<const std::uint8_t*>(r0.data());
        const auto* p1 = reinterpret_cast<const std::uint8_t*>(r1.data());
        rows::bilinearRow(a.data(), p0, p1, cols.data(), n, wy1);
        rows::bilinearRowScalar(b.data(), p0, p1, cols.data(), n, wy1);
        REQUIRE(a == b);
    }
}
