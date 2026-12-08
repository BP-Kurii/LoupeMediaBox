// EXIF as a TIFF structure: read (either byte order) into entries, write back canonical
// (little-endian: IFD0, the Exif / GPS / interoperability sub-IFDs; no thumbnail IFD1).

#include "codecs/exif.h"

#include <algorithm>
#include <cstring>

namespace lmb::detail {

namespace {

int typeSize(std::uint16_t type) {
    switch (type) {
    case 1: case 2: case 6: case 7: return 1;  // BYTE, ASCII, SBYTE, UNDEFINED
    case 3: case 8: return 2;                  // SHORT, SSHORT
    case 4: case 9: case 11: case 13: return 4; // LONG, SLONG, FLOAT, IFD
    case 5: case 10: case 12: return 8;        // RATIONAL, SRATIONAL, DOUBLE
    default: return 0;
    }
}
int elementSize(std::uint16_t type) { return type == 5 || type == 10 ? 4 : typeSize(type); } // (rationals: two LONGs)

constexpr std::uint16_t kExifIfd = 0x8769, kGpsIfd = 0x8825, kInteropIfd = 0xA005;
constexpr std::uint16_t kOrientation = 0x0112, kMakerNote = 0x927C, kPixelX = 0xA002, kPixelY = 0xA003;

// tags of an image IFD that describe the pixels of that file, not the picture: not metadata
bool structural(std::uint16_t tag) {
    switch (tag) {
    case 254: case 255: case 256: case 257: case 258: case 259: case 262: case 263: case 266: case 273: case 277: case 278:
    case 279: case 280: case 281: case 284: case 288: case 289: case 290: case 291: case 292: case 293: case 317: case 318:
    case 319: case 320: case 322: case 323: case 324: case 325: case 330: case 332: case 338: case 339: case 340: case 341:
    case 347: case 512: case 513: case 514: case 515: case 517: case 518: case 519: case 520: case 521: case 529: case 530:
    case 531: case 532: case 34675: // (the ICC profile travels separately)
        return true;
    default:
        return false;
    }
}

struct Reader {
    const std::uint8_t* t;
    std::size_t n;
    bool le;
    std::uint32_t u16(std::size_t o) const { return le ? t[o] | (t[o + 1] << 8u) : (t[o] << 8u) | t[o + 1]; }
    std::uint32_t u32(std::size_t o) const {
        return le ? t[o] | (std::uint32_t{t[o + 1]} << 8) | (std::uint32_t{t[o + 2]} << 16) | (std::uint32_t{t[o + 3]} << 24)
                  : (std::uint32_t{t[o]} << 24) | (std::uint32_t{t[o + 1]} << 16) | (std::uint32_t{t[o + 2]} << 8) | t[o + 3];
    }

    // the entries of the IFD at `ifd`, values in little-endian; sub-IFD pointers are followed
    // into `sub` (depth-limited); `metadataOnly`: image-structure tags are left out
    bool ifd(std::size_t at, std::vector<TiffEntry>& out, bool metadataOnly, ExifData* sub, int depth) const {
        if (depth > 3 || at < 8 || at + 2 > n)
            return false;
        const std::size_t count = u16(at);
        if (count > 1000 || at + 2 + count * 12 > n)
            return false;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t e = at + 2 + i * 12;
            TiffEntry x;
            x.tag = static_cast<std::uint16_t>(u16(e));
            x.type = static_cast<std::uint16_t>(u16(e + 2));
            x.count = u32(e + 4);
            const int es = elementSize(x.type), ts = typeSize(x.type);
            if (ts == 0 || x.count > (1u << 24))
                continue;
            const std::size_t bytes = std::size_t{x.count} * static_cast<std::size_t>(ts);
            const std::size_t data = bytes <= 4 ? e + 8 : u32(e + 8);
            if (data > n || bytes > n - data)
                continue;
            if (sub && (x.tag == kExifIfd || x.tag == kGpsIfd || x.tag == kInteropIfd)) {
                std::vector<TiffEntry>& into = x.tag == kExifIfd ? sub->exif : x.tag == kGpsIfd ? sub->gps : sub->interop;
                if (x.count == 1 && into.empty())
                    ifd(x.tag == kExifIfd || x.tag == kGpsIfd || x.tag == kInteropIfd ? u32(e + 8) : 0, into, false, sub, depth + 1);
                continue;
            }
            if (x.tag == kMakerNote || (metadataOnly && structural(x.tag)))
                continue; // (maker notes hold offsets into the original file)
            x.data.resize(bytes);
            for (std::size_t k = 0; k < bytes; k += static_cast<std::size_t>(es)) // each element to little-endian
                for (int b = 0; b < es; ++b)
                    x.data[k + static_cast<std::size_t>(b)] = le ? t[data + k + static_cast<std::size_t>(b)]
                                                                 : t[data + k + static_cast<std::size_t>(es - 1 - b)];
            out.push_back(std::move(x));
        }
        return true;
    }
};

void put16(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
}
void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int i = 0; i < 4; ++i)
        v.push_back(static_cast<std::uint8_t>(x >> (8 * i)));
}
TiffEntry longEntry(std::uint16_t tag, std::uint32_t value) {
    TiffEntry e{tag, 4, 1, {}};
    put32(e.data, value);
    return e;
}
void setEntry(std::vector<TiffEntry>& v, TiffEntry e) {
    for (TiffEntry& x : v)
        if (x.tag == e.tag) {
            x = std::move(e);
            return;
        }
    v.push_back(std::move(e));
}

} // namespace

bool parseExif(const std::uint8_t* t, std::size_t n, ExifData& out) {
    if (n < 8 || !((t[0] == 'I' && t[1] == 'I') || (t[0] == 'M' && t[1] == 'M')))
        return false;
    const Reader r{t, n, t[0] == 'I'};
    if (r.u16(2) != 42)
        return false;
    out = {};
    return r.ifd(r.u32(4), out.ifd0, true, &out, 0);
}

std::uint32_t writeIfd(std::vector<std::uint8_t>& out, std::vector<TiffEntry> entries) {
    std::sort(entries.begin(), entries.end(), [](const TiffEntry& a, const TiffEntry& b) { return a.tag < b.tag; });
    if (out.size() & 1)
        out.push_back(0);
    // out-of-line values first, then the IFD
    std::vector<std::uint32_t> at(entries.size(), 0);
    for (std::size_t i = 0; i < entries.size(); ++i)
        if (entries[i].data.size() > 4) {
            at[i] = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), entries[i].data.begin(), entries[i].data.end());
            if (out.size() & 1)
                out.push_back(0);
        }
    const auto ifd = static_cast<std::uint32_t>(out.size());
    put16(out, static_cast<std::uint32_t>(entries.size()));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const TiffEntry& e = entries[i];
        put16(out, e.tag);
        put16(out, e.type);
        put32(out, e.count);
        if (e.data.size() > 4) {
            put32(out, at[i]);
        } else {
            for (std::size_t k = 0; k < 4; ++k)
                out.push_back(k < e.data.size() ? e.data[k] : 0);
        }
    }
    put32(out, 0); // no next IFD (the thumbnail IFD1 is not kept)
    return ifd;
}

std::vector<TiffEntry> writeExifSubIfds(std::vector<std::uint8_t>& out, const ExifData& d) {
    std::vector<TiffEntry> ifd0 = d.ifd0;
    if (!d.exif.empty()) {
        std::vector<TiffEntry> exif = d.exif;
        if (!d.interop.empty())
            setEntry(exif, longEntry(kInteropIfd, writeIfd(out, d.interop)));
        setEntry(ifd0, longEntry(kExifIfd, writeIfd(out, exif)));
    }
    if (!d.gps.empty())
        setEntry(ifd0, longEntry(kGpsIfd, writeIfd(out, d.gps)));
    return ifd0;
}

std::vector<std::uint8_t> buildExif(const ExifData& d) {
    std::vector<std::uint8_t> out = {'I', 'I', 42, 0, 0, 0, 0, 0};
    const std::vector<TiffEntry> ifd0 = writeExifSubIfds(out, d);
    const std::uint32_t at = writeIfd(out, ifd0);
    for (int i = 0; i < 4; ++i)
        out[4 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(at >> (8 * i));
    return out;
}

void normalizeExif(ExifData& d, Size size) {
    // the pixels are what is shown: orientation 1; the size of the saved picture
    for (TiffEntry& e : d.ifd0)
        if (e.tag == kOrientation) {
            e = TiffEntry{kOrientation, 3, 1, {1, 0}};
        }
    if (size.width > 0 && size.height > 0 && !d.exif.empty()) {
        setEntry(d.exif, longEntry(kPixelX, static_cast<std::uint32_t>(size.width)));
        setEntry(d.exif, longEntry(kPixelY, static_cast<std::uint32_t>(size.height)));
    }
}

std::vector<std::uint8_t> exifForSave(const std::vector<std::uint8_t>& exif, Size size) {
    ExifData d;
    if (exif.empty() || !parseExif(exif.data(), exif.size(), d))
        return {};
    normalizeExif(d, size);
    if (d.ifd0.empty() && d.exif.empty() && d.gps.empty())
        return {};
    return buildExif(d);
}

std::vector<std::uint8_t> exifFromTiffFile(const std::uint8_t* data, std::size_t size) {
    ExifData d;
    if (!parseExif(data, size, d))
        return {};
    for (const TiffEntry& e : d.ifd0) // (the file's resolution and software alone are no EXIF)
        if (e.tag != 282 && e.tag != 283 && e.tag != 296 && e.tag != 305) {
            normalizeExif(d, {});
            return buildExif(d);
        }
    if (!d.exif.empty() || !d.gps.empty())
        return buildExif(d);
    return {};
}

} // namespace lmb::detail
