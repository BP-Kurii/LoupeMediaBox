// Files from elsewhere must not make the library open other files, devices or network
// paths, nor make FFmpeg read a file name as a protocol or an option.

#include <cstdio>
#include <filesystem>
#include <fstream>

#include "codecs/codecs.h"
#include "io/file_io.h"
#include "io/process.h"
#include "lmbtest.h"
#include "media/ffmpeg_api.h"
#include "media_backends.h"
#include "lmb/lmb.h"

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace lmb;
namespace fs = std::filesystem;

namespace {
const std::string kData = LMB_TEST_DATA_DIR;

fs::path freshDirectory(const char* name) {
    const fs::path dir = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void writeText(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
}
} // namespace

TEST_CASE("security: decode limits bound a picture and a file's frames") {
    const DecodeLimits before = decodeLimits();
    CHECK(before.maxPixels == Image::maxPixels);
    std::string error;
    std::vector<std::uint8_t> png, gif;
    REQUIRE(detail::readFile(kData + "/png/gray1_37x5.png", png, error));
    REQUIRE(detail::readFile(kData + "/gif/anim_keep.gif", gif, error));
    const std::size_t frames = detail::decodeGifFrames(gif.data(), gif.size(), error).size();
    REQUIRE(frames == 3);
    const Image first = detail::decodeImage(gif.data(), gif.size(), error);
    const std::int64_t framePixels = std::int64_t{first.width()} * first.height();

    setDecodeLimits({37 * 5 - 1, 0});
    CHECK(detail::decodeImage(png.data(), png.size(), error).isNull()); // one pixel too many
    CHECK(decodeLimits().maxTotalPixels == 37 * 5 - 1);                // raised to maxPixels
    setDecodeLimits({37 * 5, 37 * 5});
    CHECK(!detail::decodeImage(png.data(), png.size(), error).isNull());
    CHECK(detail::decodeGifFrames(gif.data(), gif.size(), error).empty()); // 24 x 16 canvas
    setDecodeLimits({framePixels, framePixels * 2});
    CHECK(detail::decodeGifFrames(gif.data(), gif.size(), error).size() == 2); // stops at the total
    setDecodeLimits({std::int64_t{1} << 40, 0});
    CHECK(decodeLimits().maxPixels == Image::maxPixels); // never above the hard limit
    setDecodeLimits(before);
    CHECK(detail::decodeGifFrames(gif.data(), gif.size(), error).size() == frames);
}

TEST_CASE("security: network and device paths are recognized") {
    using detail::isRemoteOrDevicePath;
    for (const char* p : {"\\\\server\\share\\a.png", "//server/share/a.png", "\\\\?\\C:\\a.png", "\\\\.\\PhysicalDrive0", "\\??\\C:\\a.png",
                          "/\\server\\a.png", "file://server/a.png", "FILE:a.png", "http://example.com/a.png", "smb://server/a.png",
                          "a+b-c.d://x"})
        CHECK(isRemoteOrDevicePath(p));
    for (const char* p : {"a.png", "sub/a.png", "../a.png", "/home/u/a.png", "C:\\photos\\a.png", "C:/photos/a.png", "c:a.png",
                          "\\photos\\a.png", "my:picture.png", "1http://x", ""})
        CHECK(!isRemoteOrDevicePath(p));
}

#ifndef _WIN32
TEST_CASE("security: only regular files are read (a named pipe would block)") {
    const fs::path dir = freshDirectory("lmb_test_security_fifo");
    const fs::path fifo = dir / "picture.png";
    REQUIRE(mkfifo(fifo.c_str(), 0600) == 0);
    std::vector<std::uint8_t> bytes;
    std::string error;
    CHECK(!detail::readFile(fifo.string(), bytes, error));
    CHECK(!detail::readFileHead(fifo.string(), 64, bytes, error));
    LoupeMediaBox box;
    CHECK(!box.layers.add().load(fifo.string())); // returns at once instead of waiting for a writer
    std::error_code ec;
    fs::remove_all(dir, ec);
}
#endif

TEST_CASE("security: an SVG's <image> only reaches files in its own folder") {
    const fs::path dir = freshDirectory("lmb_test_security_svg");
    fs::create_directories(dir / "doc" / "sub");
    Image red(2, 2);
    red.fill(Color::fromRgb(255, 0, 0));
    REQUIRE(PngSaveOptions().save(red, (dir / "doc" / "sub" / "red.png").string()));
    REQUIRE(PngSaveOptions().save(red, (dir / "doc" / "red.png").string()));
    REQUIRE(PngSaveOptions().save(red, (dir / "outside.png").string()));
    const std::string absolute = (dir / "outside.png").generic_string();
    struct Case {
        std::string href;
        bool drawn;
    };
    const Case cases[] = {{"red.png", true},
                          {"sub/red.png", true},
#ifdef _WIN32
                          {"sub\\red.png", true}, // (elsewhere '\\' belongs to the file name)
#endif
                          {"./sub/red.png", true},
                          {"../outside.png", false},
                          {"sub/../../outside.png", false},
                          {"sub\\..\\..\\outside.png", false},
                          {absolute, false},
                          {"file://" + absolute, false},
                          {"file:" + absolute, false},
                          {"//server/share/red.png", false},
                          {"\\\\server\\share\\red.png", false},
                          {"C:/red.png", false}};
    for (const Case& c : cases) {
        writeText(dir / "doc" / "picture.svg",
                  "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='4' height='4'>"
                  "<image xlink:href='" + c.href + "' x='0' y='0' width='4' height='4'/></svg>");
        LoupeMediaBox box;
        Layer& l = box.layers.add();
        REQUIRE(l.load((dir / "doc" / "picture.svg").string()));
        const std::uint8_t* px = l.image().scanLine(2) + 2 * 4;
        const bool drawn = px[3] == 255 && px[2] == 255;
        if (drawn != c.drawn)
            lmbtest::fail(__FILE__, __LINE__, "href " + c.href + (c.drawn ? " was not drawn" : " was followed"));
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_CASE("security: FFmpeg reads names starting with '-' or a protocol as files") {
    CHECK_EQ(detail::ffmpegInput("-i.mp4"), std::string("file:-i.mp4"));
    CHECK_EQ(detail::ffmpegInput("concat:a.mp4|b.mp4"), std::string("file:concat:a.mp4|b.mp4"));
#ifndef _WIN32 // (':' and '|' in file names; the video tests don't run under Wine anyway)
    forEachMediaBackend([&](const char* backend) {
        const fs::path dir = freshDirectory("lmb_test_security_names");
        std::error_code ec;
        for (const char* name : {"-clip.mp4", "concat:clip.mp4|x.mp4", "subfile,,start,0,end,0,,:clip.mp4"})
            fs::copy_file(kData + "/video/frames_h264.mp4", dir / name, ec);
        const fs::path before = fs::current_path();
        fs::current_path(dir); // relative names: only then could FFmpeg take them for an option or a protocol
        for (const char* name : {"-clip.mp4", "concat:clip.mp4|x.mp4", "subfile,,start,0,end,0,,:clip.mp4"}) {
            LoupeMediaBox box;
            Layer& l = box.layers.add();
            if (!l.load(name) || !l.isMedia() || l.size() != Size(64, 48))
                lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": " + name + ": " + l.errorMessage());
        }
        fs::current_path(before);
        fs::remove_all(dir, ec);
    });
#endif
}

#ifndef _WIN32
TEST_CASE("security: a media playlist cannot make FFmpeg contact a server") {
    // a local listener stands in for the server: an HLS playlist naming it as its segment
    const int server = socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(server >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    REQUIRE(bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0 && listen(server, 4) == 0 &&
            getsockname(server, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
    const std::string url = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port)) + "/segment.ts";
    const fs::path dir = freshDirectory("lmb_test_security_hls");
    writeText(dir / "list.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:2.0,\n" + url + "\n#EXT-X-ENDLIST\n");
    writeText(dir / "list.ffconcat", "ffconcat version 1.0\nfile '" + url + "'\n");
    forEachMediaBackend([&](const char* backend) {
        for (const char* name : {"list.m3u8", "list.ffconcat"}) {
            LoupeMediaBox box;
            box.layers.add().load((dir / name).string());
            pollfd p{server, POLLIN, 0};
            if (poll(&p, 1, 200) > 0) {
                lmbtest::fail(__FILE__, __LINE__, std::string(backend) + ": " + name + " connected to the server");
                const int c = accept(server, nullptr, nullptr);
                if (c >= 0)
                    close(c);
            }
        }
    });
    close(server);
    std::error_code ec;
    fs::remove_all(dir, ec);
}
#endif

TEST_CASE("security: temporary files are new, private and removed") {
    std::string first;
    {
        const detail::TemporaryFile a(".bin"), b(".bin");
        first = a.path;
        CHECK(a.path != b.path);
        CHECK(std::filesystem::is_regular_file(detail::pathFromUtf8(a.path)));
        CHECK(std::filesystem::file_size(detail::pathFromUtf8(a.path)) == 0);
#ifndef _WIN32
        struct stat st {};
        REQUIRE(::lstat(a.path.c_str(), &st) == 0);
        CHECK((st.st_mode & 0777) == 0600); // nobody else can read what is written to it
#endif
        std::string error;
        CHECK(detail::writeFile(a.path, std::vector<std::uint8_t>{1, 2, 3}, error));
        CHECK(std::filesystem::file_size(detail::pathFromUtf8(a.path)) == 3);
    }
    CHECK(!std::filesystem::exists(detail::pathFromUtf8(first)));
}
