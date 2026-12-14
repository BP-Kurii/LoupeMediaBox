// lmb_render: headless example of the LoupeMediaBox core.
// Loads images as layers, sets up the view like a widget would and writes
// the rendered viewport (or the plain composite) as PNG.

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "lmb/lmb.h"

namespace {

void usage() {
    std::printf(
        "lmb_render %s - render images with the LoupeMediaBox core\n\n"
        "usage: lmb_render [options] <output.png> <image> [<image> ...]\n"
        "  images are stacked bottom to top as layers\n\n"
        "options:\n"
        "  --size WxH          viewport size (default 800x600)\n"
        "  --fit | --fill | --original   initial view (default --fit)\n"
        "  --zoom F            zoom factor around the viewport center (after the initial view)\n"
        "  --zoom-at X,Y,F     zoom to F keeping widget point X,Y fixed\n"
        "  --pan DX,DY         pan by DX,DY widget pixels\n"
        "  --bg RRGGBB         background color outside the image\n"
        "  --solid RRGGBB      solid color instead of the checkerboard\n"
        "  --interp auto|nearest|bilinear\n"
        "  --opacity F         opacity of the top layer (0..1)\n"
        "  --composite         write the composed image at 100 %% (format from the extension:\n"
        "                      .png .jpg .gif .tif .webp .bmp) instead of the viewport\n",
        LMB_VERSION_STRING);
}

bool parseColor(const std::string& s, lmb::Color& c) {
    if (s.size() != 6)
        return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 16);
    if (*end != '\0')
        return false;
    c = lmb::Color::fromHex(static_cast<std::uint32_t>(v));
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty() || args[0] == "-h" || args[0] == "--help") {
        usage();
        return args.empty() ? 1 : 0;
    }

    lmb::LoupeMediaBox box;
    box.zoom.fitOnLoad = false;
    lmb::Size viewport{800, 600};
    std::string initial = "fit";
    std::vector<std::string> steps; // zoom/pan steps in order
    bool composite = false;
    double topOpacity = -1.0;
    std::vector<std::string> files;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= args.size()) {
                std::fprintf(stderr, "missing value for %s\n", a.c_str());
                std::exit(1);
            }
            return args[++i];
        };
        if (a == "--size") {
            const std::string v = next();
            if (std::sscanf(v.c_str(), "%dx%d", &viewport.width, &viewport.height) != 2 || viewport.isEmpty()) {
                std::fprintf(stderr, "invalid --size %s\n", v.c_str());
                return 1;
            }
        } else if (a == "--fit" || a == "--fill" || a == "--original") {
            initial = a.substr(2);
        } else if (a == "--zoom" || a == "--zoom-at" || a == "--pan") {
            steps.push_back(a + "=" + next());
        } else if (a == "--bg" || a == "--solid") {
            lmb::Color c;
            const std::string v = next();
            if (!parseColor(v, c)) {
                std::fprintf(stderr, "invalid color %s\n", v.c_str());
                return 1;
            }
            if (a == "--bg") {
                box.backgroundColor = c;
            } else {
                box.transparencyBackground = lmb::TransparencyBackground::SolidColor;
                box.transparencyColor = c;
            }
        } else if (a == "--interp") {
            const std::string v = next();
            if (v == "auto") box.zoom.interpolation = lmb::Interpolation::Auto;
            else if (v == "nearest") box.zoom.interpolation = lmb::Interpolation::Nearest;
            else if (v == "bilinear") box.zoom.interpolation = lmb::Interpolation::Bilinear;
            else {
                std::fprintf(stderr, "invalid --interp %s\n", v.c_str());
                return 1;
            }
        } else if (a == "--opacity") {
            topOpacity = std::atof(next().c_str());
        } else if (a == "--composite") {
            composite = true;
        } else if (a.size() > 1 && a[0] == '-') {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return 1;
        } else {
            files.push_back(a);
        }
    }
    if (files.size() < 2) {
        usage();
        return 1;
    }
    const std::string output = files.front();
    files.erase(files.begin());

    box.onMediaError.connect([](lmb::Layer& l, const std::string& msg) {
        std::fprintf(stderr, "layer '%s': %s\n", l.name.get().c_str(), msg.c_str());
    });
    box.onZoomChange.connect([](double f) { std::printf("  zoom   %.4f\n", f); });

    for (const std::string& f : files) {
        lmb::Layer& layer = box.layers.add();
        layer.name = f;
        if (!layer.load(f))
            return 2;
        std::printf("layer %zu: %s (%dx%d)\n", box.layers.count() - 1, f.c_str(), layer.size().width, layer.size().height);
    }
    if (topOpacity >= 0.0)
        box.layers[box.layers.count() - 1].opacity = topOpacity;

    std::string error;
    if (composite) {
        if (!box.save(output, &error) /* format from the extension */) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 3;
        }
        std::printf("composite written to %s\n", output.c_str());
        return 0;
    }

    box.setViewportSize(viewport);
    if (initial == "fit") box.zoom.zoomFit();
    else if (initial == "fill") box.zoom.zoomFill();
    else box.zoom.zoomOriginal();

    for (const std::string& s : steps) {
        const std::string key = s.substr(0, s.find('='));
        const std::string val = s.substr(s.find('=') + 1);
        double x = 0, y = 0, f = 0;
        if (key == "--zoom" && std::sscanf(val.c_str(), "%lf", &f) == 1) {
            box.zoom.factor = f;
        } else if (key == "--zoom-at" && std::sscanf(val.c_str(), "%lf,%lf,%lf", &x, &y, &f) == 3) {
            box.zoom.zoomAt({x, y}, f);
        } else if (key == "--pan" && std::sscanf(val.c_str(), "%lf,%lf", &x, &y) == 2) {
            box.zoom.panBy(x, y);
        } else {
            std::fprintf(stderr, "invalid value for %s: %s\n", key.c_str(), val.c_str());
            return 1;
        }
    }

    std::printf("view: factor %.4f, offset %.2f,%.2f, viewport %dx%d\n", box.zoom.factor.get(), box.zoom.offsetX.get(),
                box.zoom.offsetY.get(), viewport.width, viewport.height);
    if (!lmb::PngSaveOptions().save(box.renderToImage(), output, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 3;
    }
    std::printf("view written to %s\n", output.c_str());
    return 0;
}
