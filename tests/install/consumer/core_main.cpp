// Renders a red layer through the installed C++ API.
#include <cstdio>
#include <cstring>

#include "lmb/lmb.h"
#include "lmb/version.h"

int main() {
    if (std::strcmp(LMB_VERSION_STRING, EXPECTED_VERSION) != 0) {
        std::printf("header version %s, expected %s\n", LMB_VERSION_STRING, EXPECTED_VERSION);
        return 1;
    }
    lmb::LoupeMediaBox box;
    box.setViewportSize(lmb::Size(8, 8));
    lmb::Image red(8, 8);
    red.fill(lmb::Color::fromRgb(255, 0, 0));
    box.layers.add().setImage(red);
    box.zoom.zoomFit();
    const lmb::Image out = box.renderToImage();
    const std::uint8_t* px = out.scanLine(4) + 4 * 4; // BGRA
    if (px[2] != 255 || px[1] != 0 || px[0] != 0) {
        std::printf("unexpected pixel %d %d %d\n", px[2], px[1], px[0]);
        return 1;
    }
    std::printf("core ok\n");
    return 0;
}
