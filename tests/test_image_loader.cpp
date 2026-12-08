// The image loader registry (lmb/image_loader.h).
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "codecs/codecs.h"
#include "lmb/lmb.h"
#include "lmbtest.h"

using namespace lmb;

namespace {

const std::string kData = LMB_TEST_DATA_DIR;

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// "LMBX", width, height, then the BGRA premultiplied pixels
class LmbxLoader : public IImageLoader {
public:
    mutable int loads = 0;
    std::string name() const override { return "LMBX"; }
    std::vector<std::string> extensions() const override { return {".lmbx"}; }
    bool canLoad(const std::uint8_t* d, std::size_t n) const override { return n >= 4 && std::equal(d, d + 4, "LMBX"); }
    Image load(const std::uint8_t* d, std::size_t n, std::string& error) const override {
        ++loads;
        if (n < 6) {
            error = "lmbx: too short";
            return {};
        }
        Image img(d[4], d[5]);
        if (n < 6 + std::size_t{d[4]} * d[5] * 4u) {
            error = "lmbx: truncated";
            return {};
        }
        std::copy(d + 6, d + 6 + std::size_t{d[4]} * d[5] * 4u, img.data());
        return img;
    }
};

// claims everything (a host decoder replacing the built-ins), counts its calls
class GreedyLoader : public IImageLoader {
public:
    std::string loaderName = "GIF";
    mutable int loads = 0;
    bool throws = false;
    std::string name() const override { return loaderName; }
    bool canLoad(const std::uint8_t*, std::size_t) const override { return true; }
    Image load(const std::uint8_t*, std::size_t, std::string&) const override {
        ++loads;
        if (throws)
            throw std::runtime_error("boom");
        Image img(1, 1);
        img.fill(Color::fromRgb(1, 2, 3));
        return img;
    }
};

struct Reset {
    ~Reset() { resetImageLoaders(); } // (other tests need the built-ins)
};

std::vector<std::string> names() {
    std::vector<std::string> n;
    for (const auto& l : imageLoaders())
        n.push_back(l->name());
    return n;
}

} // namespace

TEST_CASE("image loaders: the built-ins in probe order, TGA last") {
    Reset reset;
    const auto n = names();
    CHECK(n == (std::vector<std::string>{"PNG", "JPEG", "GIF", "WebP", "TIFF", "BMP", "EPS", "PSD", "PDF", "HEIF", "QOI", "PNM", "ICO", "SVG", "TGA"}));
    CHECK(detail::isImageExtension(".TGA"));
    CHECK(detail::isImageExtension(".svgz"));
    CHECK(!detail::isImageExtension(".mp4"));
}

TEST_CASE("image loaders: a host format, used by Image and layers, first in line") {
    Reset reset;
    auto loader = std::make_shared<LmbxLoader>();
    const std::vector<std::uint8_t> file = {'L', 'M', 'B', 'X', 2, 1, 1, 2, 3, 255, 0, 0, 0, 0};
    std::string error;
    CHECK(Image::fromMemory(file.data(), file.size(), &error).isNull());
    registerImageLoader(loader);
    CHECK(names().front() == "LMBX");
    CHECK(detail::isImageExtension(".lmbx"));
    Image img = Image::fromMemory(file.data(), file.size(), &error);
    REQUIRE(!img.isNull());
    CHECK(img.width() == 2 && img.height() == 1);
    CHECK(img.pixelColor(0, 0) == Color::fromRgb(3, 2, 1));
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    CHECK(l.loadFromMemory(file.data(), file.size()));
    CHECK(l.size() == (Size{2, 1}));
    CHECK(loader->loads == 2);
    // its error message reaches the layer
    const std::vector<std::uint8_t> cut = {'L', 'M', 'B', 'X', 9, 9};
    CHECK(!l.loadFromMemory(cut.data(), cut.size()));
    CHECK(l.errorMessage() == "lmbx: truncated");
    // the same name replaces it
    registerImageLoader(std::make_shared<LmbxLoader>());
    CHECK(names().size() == 16);
    CHECK(unregisterImageLoader("LMBX"));
    CHECK(!unregisterImageLoader("LMBX"));
    CHECK(Image::fromMemory(file.data(), file.size(), &error).isNull());
    CHECK(error == "unsupported image format");
}

TEST_CASE("image loaders: replacing a built-in one; animations only through the built-in") {
    Reset reset;
    const auto gif = readAll(kData + "/gif/anim_background.gif");
    REQUIRE(!gif.empty());
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    CHECK(l.loadFromMemory(gif.data(), gif.size()));
    CHECK(l.isMedia()); // the built-in GIF loader keeps the frames
    auto host = std::make_shared<GreedyLoader>();
    registerImageLoader(host);
    CHECK(names().size() == 15); // (replaced "GIF")
    CHECK(l.loadFromMemory(gif.data(), gif.size()));
    CHECK(!l.isMedia());
    CHECK(l.size() == (Size{1, 1}));
    CHECK(host->loads == 1);
    // a throwing loader gives an error, no exception
    host->throws = true;
    CHECK(!l.loadFromMemory(gif.data(), gif.size()));
    CHECK(l.errorMessage() == "GIF: boom");
    // a built-in format can be turned off
    resetImageLoaders();
    CHECK(unregisterImageLoader("GIF"));
    std::string error;
    CHECK(Image::fromMemory(gif.data(), gif.size(), &error).isNull());
}

namespace {
// "ANIM", n, then n frames of 2x2 in one gray value each (the value = 40 * index)
class AnimLoader : public IImageLoader {
public:
    bool mismatched = false;
    std::string name() const override { return "ANIM"; }
    bool canLoad(const std::uint8_t* d, std::size_t n) const override { return n >= 5 && std::equal(d, d + 4, "ANIM"); }
    Image load(const std::uint8_t*, std::size_t, std::string&) const override { return {}; } // (never asked by layers)
    std::vector<ImageFrame> loadFrames(const std::uint8_t* d, std::size_t, std::string&) const override {
        std::vector<ImageFrame> out;
        for (int i = 0; i < d[4]; ++i) {
            Image img(mismatched && i == 1 ? 3 : 2, 2);
            const auto v = static_cast<std::uint8_t>(40 * i);
            img.fill(Color::fromRgb(v, v, v));
            out.push_back({std::move(img), 250});
        }
        return out;
    }
};
} // namespace

TEST_CASE("image loaders: a host loader delivers an animation (frames and durations)") {
    Reset reset;
    auto loader = std::make_shared<AnimLoader>();
    registerImageLoader(loader);
    const std::vector<std::uint8_t> file = {'A', 'N', 'I', 'M', 3};
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.loadFromMemory(file.data(), file.size()));
    CHECK(l.isMedia());
    CHECK_NEAR(l.mediaDuration(), 0.75, 1e-9);
    CHECK_NEAR(box.controlPanel.duration(), 0.75, 1e-9);
    box.controlPanel.currentTime = 0.3; // the second frame
    box.tick();
    CHECK(l.image().pixelColor(0, 0) == Color::fromRgb(40, 40, 40));
    // one frame: a still image
    const std::vector<std::uint8_t> one = {'A', 'N', 'I', 'M', 1};
    REQUIRE(l.loadFromMemory(one.data(), one.size()));
    CHECK(!l.isMedia());
    // frames of different sizes: an error
    loader->mismatched = true;
    CHECK(!l.loadFromMemory(file.data(), file.size()));
    CHECK(l.errorMessage().find("same size") != std::string::npos);
}

namespace {
// "PAGE" + count: page n is a 1 x 1 picture of gray level n * 10
class PagedLoader : public IImageLoader {
public:
    std::string name() const override { return "PAGED"; }
    bool canLoad(const std::uint8_t* data, std::size_t size) const override { return size >= 5 && std::memcmp(data, "PAGE", 4) == 0; }
    Image load(const std::uint8_t* data, std::size_t size, std::string& error) const override { return loadPage(data, size, 0, error); }
    int pageCount(const std::uint8_t* data, std::size_t) const override { return data[4]; }
    Image loadPage(const std::uint8_t* data, std::size_t, int page, std::string& error) const override {
        if (page < 0 || page >= data[4]) {
            error = "paged: no such page";
            return {};
        }
        Image img(1, 1);
        const auto v = static_cast<std::uint8_t>(page * 10);
        img.setPixelColor(0, 0, Color::fromRgb(v, v, v));
        return img;
    }
};
} // namespace

TEST_CASE("image loaders: documents with pages (a host's loader, icon entries); other formats have one page") {
    Reset reset;
    registerImageLoader(std::make_shared<PagedLoader>());
    const auto dir = std::filesystem::temp_directory_path() / "lmb_paged";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "doc.page").string();
    {
        std::ofstream f(path, std::ios::binary);
        f.write("PAGE\x05", 5);
    }
    CHECK_EQ(Layer::pageCount(path), 5);
    LoupeMediaBox box;
    Layer& l = box.layers.add();
    REQUIRE(l.loadPage(path, 3));
    CHECK_EQ(l.page(), 3);
    CHECK(l.image().pixelColor(0, 0) == Color::fromRgb(30, 30, 30));
    CHECK(!l.loadPage(path, 7));
    CHECK_EQ(l.errorMessage(), std::string("paged: no such page"));
    // an icon: its entries, the largest first
    Image src(64, 40);
    src.fill(Color::fromRgb(10, 200, 30));
    IcoSaveOptions o;
    o.sizes = {16, 48, 32};
    const std::string ico = (dir / "i.ico").string();
    REQUIRE(o.save(src, ico));
    CHECK_EQ(Layer::pageCount(ico), 3);
    const int sizes[3] = {48, 32, 16};
    for (int p = 0; p < 3; ++p) {
        REQUIRE(l.loadPage(ico, p));
        CHECK(l.image().size() == (Size{sizes[p], sizes[p]}));
    }
    // a PNG: one page
    REQUIRE(PngSaveOptions{}.save(src, (dir / "one.png").string()));
    CHECK_EQ(Layer::pageCount((dir / "one.png").string()), 1);
    CHECK(!l.loadPage((dir / "one.png").string(), 1));
    std::filesystem::remove_all(dir);
}
