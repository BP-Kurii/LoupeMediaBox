// Own ZIP reader/writer (io/zip.h).

#include <string>
#include <vector>

#include "io/file_io.h"
#include "io/zip.h"
#include "lmbtest.h"

using namespace lmb::detail;

namespace {
std::vector<std::uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }
std::string text() {
    std::string t;
    for (int i = 0; i < 200; ++i)
        t += "LoupeMediaBox ";
    return t;
}
std::vector<std::uint8_t> blob() {
    std::vector<std::uint8_t> b(5000);
    for (int i = 0; i < 5000; ++i)
        b[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((i * 37 + 11) % 256);
    return b;
}
std::vector<std::uint8_t> load(const char* path) {
    std::vector<std::uint8_t> d;
    std::string error;
    REQUIRE(readFile(path, d, error));
    return d;
}
} // namespace

TEST_CASE("zip: reads archives written by Python's zipfile (stored, deflate, UTF-8, comment, empty)") {
    const std::vector<std::uint8_t> a = load(LMB_TEST_DATA_DIR "/zip/python.zip");
    ZipReader z;
    std::string error;
    REQUIRE(z.open(a, error));
    REQUIRE(z.entries().size() == 4u);
    std::vector<std::uint8_t> out;
    REQUIRE(z.read("stored.bin", out, error));
    CHECK(out == blob());
    REQUIRE(z.read("dir/deflated.txt", out, error));
    CHECK(out == bytes(text()));
    CHECK_EQ(z.find("dir/deflated.txt")->method, 8);
    REQUIRE(z.read("Größe ü.txt", out, error));
    CHECK(out == bytes("äöü"));
    REQUIRE(z.read("empty", out, error));
    CHECK(out.empty());
    CHECK(!z.read("missing", out, error));
}

TEST_CASE("zip: reads zip64 records") {
    const std::vector<std::uint8_t> a = load(LMB_TEST_DATA_DIR "/zip/python_zip64.zip");
    ZipReader z;
    std::string error;
    REQUIRE(z.open(a, error));
    std::vector<std::uint8_t> out;
    REQUIRE(z.read("dir/deflated.txt", out, error));
    CHECK(out == bytes(text()));
}

TEST_CASE("zip: round trip, stored when deflate doesn't help, CRC and damage detected") {
    ZipWriter w;
    w.add("manifest.json", bytes("{\"a\": 1}"), 6);
    w.add("text.txt", bytes(text()), 6);
    w.add("noise.bin", blob(), 9);     // (deflate may not shrink it: then stored)
    w.add("raw.bin", blob(), 0);
    w.add("empty", nullptr, 0, 6);
    std::vector<std::uint8_t> a = w.finish();
    ZipReader z;
    std::string error;
    REQUIRE(z.open(a, error));
    REQUIRE(z.entries().size() == 5u);
    CHECK(z.entries()[0].name == "manifest.json");
    CHECK_EQ(z.find("text.txt")->method, 8);
    CHECK_EQ(z.find("raw.bin")->method, 0);
    std::vector<std::uint8_t> out;
    REQUIRE(z.read("text.txt", out, error));
    CHECK(out == bytes(text()));
    REQUIRE(z.read("noise.bin", out, error));
    CHECK(out == blob());
    REQUIRE(z.read("raw.bin", out, error));
    CHECK(out == blob());
    REQUIRE(z.read("empty", out, error));
    CHECK(out.empty());
    CHECK(!z.read("raw.bin", out, error, 100)); // size limit
    // a flipped byte in a stored entry: the CRC catches it
    const ZipReader::Entry raw = *z.find("raw.bin");
    std::vector<std::uint8_t> bad = a;
    bad[static_cast<std::size_t>(raw.offset) + 30 + 7 + 100] ^= 0x55;
    ZipReader zb;
    REQUIRE(zb.open(bad, error));
    CHECK(!zb.read("raw.bin", out, error));
    CHECK(error.find("checksum") != std::string::npos);
}

TEST_CASE("zip: broken and truncated archives fail cleanly") {
    std::string error;
    ZipReader z;
    std::vector<std::uint8_t> junk = bytes("definitely not a zip archive, just some text");
    CHECK(!z.open(junk, error));
    ZipWriter w;
    w.add("a", bytes(text()), 6);
    const std::vector<std::uint8_t> a = w.finish();
    for (std::size_t cut = 0; cut < a.size(); cut += 7) { // every truncation: no crash
        std::vector<std::uint8_t> t(a.begin(), a.begin() + static_cast<std::ptrdiff_t>(cut));
        ZipReader r;
        std::vector<std::uint8_t> out;
        if (r.open(t, error))
            for (const auto& e : r.entries())
                r.read(e, out, error);
    }
    // corrupted central directory offsets
    std::vector<std::uint8_t> b = a;
    b[b.size() - 6] = 0xff;
    b[b.size() - 5] = 0xff;
    CHECK(!z.open(b, error));
}

TEST_CASE("zip: more than 65535 entries go through the zip64 end record") {
    ZipWriter w;
    const std::vector<std::uint8_t> one = bytes("x");
    for (int i = 0; i < 70000; ++i)
        w.add("e" + std::to_string(i), one, 0);
    const std::vector<std::uint8_t> a = w.finish();
    ZipReader z;
    std::string error;
    REQUIRE(z.open(a, error));
    CHECK_EQ(z.entries().size(), 70000u);
    std::vector<std::uint8_t> out;
    REQUIRE(z.read(z.entries().back(), out, error));
    CHECK(z.entries().back().name == "e69999" && out == one);
}
