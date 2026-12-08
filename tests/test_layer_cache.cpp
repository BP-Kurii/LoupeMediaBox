// The layer cache: parts of the stack below and above the changing
// ("active") layers are rendered once per view into buffers.

#include <algorithm>
#include <cstdlib>

#include "box_impl.h"
#include "lmbtest.h"
#include "lmb/lmb.h"

using namespace lmb;

namespace {
Image pattern(int w, int h, int seed, std::uint8_t alpha = 255) {
    Image img(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, Color::fromRgba(static_cast<std::uint8_t>((x * 7 + seed * 31) & 255), static_cast<std::uint8_t>((y * 5 + seed * 17) & 255),
                                                    static_cast<std::uint8_t>((x * y + seed) & 255), alpha));
    return img;
}

struct Scene {
    LoupeMediaBox box;
    detail::BoxImpl::RenderCache& cache() { return detail::BoxAccess::impl(box).renderCache; }
    Image render() { return box.renderToImage(); }
    Image reference() { // the same view without the cache
        cache().enabled = false;
        Image img = box.renderToImage();
        cache().enabled = true;
        return img;
    }
    Scene() {
        box.setViewportSize({160, 120});
        box.partialRendering = false; // (the layer cache alone)
    }
};

int maxDiff(const Image& a, const Image& b) {
    int d = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int i = 0; i < a.width() * 4; ++i)
            d = std::max(d, std::abs(int{a.scanLine(y)[i]} - int{b.scanLine(y)[i]}));
    return d;
}
} // namespace

TEST_CASE("layer cache: below and above the active layer come from buffers, same picture") {
    Scene s;
    Layer& bottom = s.box.layers.add();
    bottom.setImage(pattern(80, 60, 1));
    Layer& active = s.box.layers.add();
    active.setImage(pattern(80, 60, 2, 160));
    Layer& top = s.box.layers.add();
    top.setImage(pattern(80, 60, 3, 120));
    top.opacity = 0.7;
    Layer& multiply = s.box.layers.add(); // not Normal: renders live
    multiply.setImage(pattern(80, 60, 4, 200));
    multiply.blendMode = BlendMode::Multiply;
    s.box.zoom.zoomFit();
    for (int frame = 0; frame < 8; ++frame) { // the active layer changes every frame (painting, video)
        active.setImage(pattern(80, 60, 10 + frame, 160));
        const Image cached = s.render();
        CHECK(maxDiff(cached, s.reference()) <= 1); // "over" a buffer vs one by one: rounding only
    }
    CHECK_EQ(s.cache().belowBuilds, 1);
    CHECK_EQ(s.cache().aboveBuilds, 1);
    CHECK_EQ(s.cache().lastCached, 2); // bottom and top; multiply stays live
}

TEST_CASE("layer cache: nothing changing -> the whole scene from one buffer, exactly") {
    Scene s;
    for (int i = 0; i < 3; ++i) {
        Layer& l = s.box.layers.add();
        l.setImage(pattern(80, 60, i, i == 0 ? 255 : 140));
        if (i == 1)
            l.blendMode = BlendMode::Screen;
    }
    s.box.zoom.zoomFit();
    Image last;
    for (int i = 0; i < 6; ++i)
        last = s.render(); // e.g. repaints for the panel while audio plays
    CHECK_EQ(s.cache().lastCached, 3);
    CHECK_EQ(maxDiff(last, s.reference()), 0); // below the active part is exact
    CHECK_EQ(s.cache().belowBuilds, 1);
}

TEST_CASE("layer cache: no buffers while the view changes; blend modes below stay exact") {
    Scene s;
    Layer& a = s.box.layers.add();
    a.setImage(pattern(80, 60, 1));
    Layer& b = s.box.layers.add();
    b.setImage(pattern(80, 60, 2, 180));
    b.blendMode = BlendMode::Overlay;
    Layer& active = s.box.layers.add();
    s.box.zoom.zoomFit();
    for (int i = 0; i < 5; ++i) { // panning: every render has another view
        active.setImage(pattern(80, 60, 20 + i, 150));
        s.box.zoom.offsetX = s.box.zoom.offsetX + 3;
        s.render();
    }
    CHECK_EQ(s.cache().belowBuilds, 0);
    for (int i = 0; i < 4; ++i) {
        active.setImage(pattern(80, 60, 30 + i, 150));
        CHECK_EQ(maxDiff(s.render(), s.reference()), 0); // only "below": exact
    }
    CHECK_EQ(s.cache().belowBuilds, 1);
    // a change below rebuilds it
    a.opacity = 0.5;
    active.setImage(pattern(80, 60, 40, 150));
    CHECK_EQ(maxDiff(s.render(), s.reference()), 0);
}

TEST_CASE("layer cache: an active layer inside an isolated group makes the group active") {
    Scene s;
    Layer& bottom = s.box.layers.add();
    bottom.setImage(pattern(80, 60, 1));
    Layer& group = s.box.layers.addGroup("g");
    group.opacity = 0.8; // isolated
    Layer& inner = group.children().add();
    inner.setImage(pattern(80, 60, 2, 200));
    Layer& still = group.children().add();
    still.setImage(pattern(80, 60, 3, 100));
    Layer& top = s.box.layers.add();
    top.setImage(pattern(80, 60, 4, 90));
    s.box.zoom.zoomFit();
    for (int i = 0; i < 6; ++i) {
        inner.setImage(pattern(80, 60, 50 + i, 200));
        CHECK(maxDiff(s.render(), s.reference()) <= 1);
    }
    CHECK_EQ(s.cache().lastCached, 2); // bottom and top; the group renders live
}
