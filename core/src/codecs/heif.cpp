// HEIF images (HEIC with HEVC, AVIF with AV1): the container (ISO BMFF: meta, iinf, iloc,
// iref, iprp/ipco/ipma, idat) is read here; the coded images go to FFmpeg's decoder as a raw
// stream (HEVC Annex B, AV1 OBUs), so only the codec depends on FFmpeg, not its HEIF support
// (FFmpeg 6 has none for HEIC). Grids, rotation/mirroring, a clean-aperture crop, the alpha
// auxiliary image, the ICC profile and the EXIF item are applied here. Without FFmpeg: an error
// that says so.

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "adjust.h"
#include "codecs/codecs.h"
#include "codecs/exif.h"
#include "io/file_io.h"
#include "io/process.h"
#include "media/media_decoder.h"
#include "pixel_ops.h"

namespace lmb::detail {

namespace {

std::uint32_t be16(const std::uint8_t* p) { return (std::uint32_t{p[0]} << 8) | p[1]; }
std::uint32_t be32(const std::uint8_t* p) { return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3]; }

struct Box {
    std::string type;
    const std::uint8_t* data = nullptr; // the payload
    std::size_t size = 0;
};

// The boxes in [d, d + n).
std::vector<Box> boxes(const std::uint8_t* d, std::size_t n) {
    std::vector<Box> out;
    std::size_t at = 0;
    while (at + 8 <= n && out.size() < 4096) {
        std::uint64_t size = be32(d + at);
        std::size_t head = 8;
        if (size == 1 && at + 16 <= n) {
            size = (std::uint64_t{be32(d + at + 8)} << 32) | be32(d + at + 12);
            head = 16;
        } else if (size == 0) {
            size = n - at;
        }
        if (size < head || size > n - at)
            break;
        out.push_back({std::string(reinterpret_cast<const char*>(d + at + 4), 4), d + at + head, static_cast<std::size_t>(size) - head});
        at += static_cast<std::size_t>(size);
    }
    return out;
}

const Box* find(const std::vector<Box>& v, const char* type) {
    for (const Box& b : v)
        if (b.type == type)
            return &b;
    return nullptr;
}

struct Extent {
    std::uint64_t offset = 0, length = 0;
};
struct Item {
    std::uint32_t id = 0;
    std::string type;
    int construction = 0; // 0 file offset, 1 idat
    std::vector<Extent> extents;
    std::vector<int> props; // indexes into the property list (1-based in the file, 0-based here)
};

struct Heif {
    std::uint32_t primary = 0;
    std::map<std::uint32_t, Item> items;
    std::vector<Box> props;
    std::multimap<std::string, std::pair<std::uint32_t, std::vector<std::uint32_t>>> refs; // type -> (from, to...)
    const std::uint8_t* idat = nullptr;
    std::size_t idatSize = 0;
};

// reads a big-endian number of `bytes` (0, 4 or 8)
bool readN(const std::uint8_t*& p, const std::uint8_t* end, int bytes, std::uint64_t& v) {
    v = 0;
    if (bytes == 0)
        return true;
    if (end - p < bytes)
        return false;
    for (int i = 0; i < bytes; ++i)
        v = (v << 8) | *p++;
    return true;
}

bool parse(const std::uint8_t* data, std::size_t size, Heif& h, std::string& error) {
    const std::vector<Box> top = boxes(data, size);
    const Box* meta = find(top, "meta");
    if (!meta || meta->size < 4) {
        error = "heif: no meta box";
        return false;
    }
    const std::vector<Box> m = boxes(meta->data + 4, meta->size - 4); // (FullBox)
    if (const Box* pitm = find(m, "pitm"); pitm && pitm->size >= 6)
        h.primary = pitm->data[0] == 0 ? be16(pitm->data + 4) : (pitm->size >= 8 ? be32(pitm->data + 4) : 0);
    if (const Box* idat = find(m, "idat")) {
        h.idat = idat->data;
        h.idatSize = idat->size;
    }
    // items
    if (const Box* iinf = find(m, "iinf"); iinf && iinf->size >= 6) {
        const int v = iinf->data[0];
        const std::size_t head = v == 0 ? 6 : 8;
        if (iinf->size >= head)
            for (const Box& infe : boxes(iinf->data + head, iinf->size - head)) {
                if (infe.type != "infe" || infe.size < 4)
                    continue;
                const int iv = infe.data[0];
                if (iv < 2)
                    continue;
                const std::uint8_t* p = infe.data + 4;
                const std::uint8_t* end = infe.data + infe.size;
                Item it;
                std::uint64_t id = 0, protection = 0;
                if (!readN(p, end, iv == 2 ? 2 : 4, id) || !readN(p, end, 2, protection) || end - p < 4)
                    continue;
                it.id = static_cast<std::uint32_t>(id);
                it.type.assign(reinterpret_cast<const char*>(p), 4);
                h.items[it.id] = it;
            }
    }
    // locations
    if (const Box* iloc = find(m, "iloc"); iloc && iloc->size >= 6) {
        const std::uint8_t* p = iloc->data;
        const std::uint8_t* end = iloc->data + iloc->size;
        const int v = p[0];
        p += 4;
        const int offsetSize = p[0] >> 4, lengthSize = p[0] & 15, baseSize = p[1] >> 4, indexSize = v >= 1 ? p[1] & 15 : 0;
        p += 2;
        std::uint64_t count = 0;
        if (!readN(p, end, v < 2 ? 2 : 4, count))
            return false;
        for (std::uint64_t i = 0; i < count && i < 65536; ++i) {
            std::uint64_t id = 0, method = 0, dataRef = 0, base = 0, extents = 0;
            if (!readN(p, end, v < 2 ? 2 : 4, id))
                break;
            if (v >= 1) {
                if (!readN(p, end, 2, method))
                    break;
                method &= 15;
            }
            if (!readN(p, end, 2, dataRef) || !readN(p, end, baseSize, base) || !readN(p, end, 2, extents))
                break;
            Item& it = h.items[static_cast<std::uint32_t>(id)];
            it.id = static_cast<std::uint32_t>(id);
            it.construction = static_cast<int>(method);
            for (std::uint64_t e = 0; e < extents && e < 4096; ++e) {
                std::uint64_t index = 0, off = 0, len = 0;
                if (!readN(p, end, indexSize, index) || !readN(p, end, offsetSize, off) || !readN(p, end, lengthSize, len))
                    return false;
                it.extents.push_back({base + off, len});
            }
        }
    }
    // references (dimg: grid -> tiles, auxl: alpha -> master, thmb, cdsc)
    if (const Box* iref = find(m, "iref"); iref && iref->size >= 4) {
        const int v = iref->data[0];
        for (const Box& r : boxes(iref->data + 4, iref->size - 4)) {
            const std::uint8_t* p = r.data;
            const std::uint8_t* end = r.data + r.size;
            std::uint64_t from = 0, n = 0;
            if (!readN(p, end, v == 0 ? 2 : 4, from) || !readN(p, end, 2, n))
                continue;
            std::vector<std::uint32_t> to;
            for (std::uint64_t k = 0; k < n; ++k) {
                std::uint64_t t = 0;
                if (!readN(p, end, v == 0 ? 2 : 4, t))
                    break;
                to.push_back(static_cast<std::uint32_t>(t));
            }
            h.refs.insert({r.type, {static_cast<std::uint32_t>(from), std::move(to)}});
        }
    }
    // properties and their association
    if (const Box* iprp = find(m, "iprp")) {
        const std::vector<Box> pr = boxes(iprp->data, iprp->size);
        if (const Box* ipco = find(pr, "ipco"))
            h.props = boxes(ipco->data, ipco->size);
        for (const Box& ipma : pr) {
            if (ipma.type != "ipma" || ipma.size < 8)
                continue;
            const std::uint8_t* p = ipma.data;
            const std::uint8_t* end = ipma.data + ipma.size;
            const int v = p[0];
            const bool wide = (p[3] & 1) != 0;
            p += 4;
            std::uint64_t entries = 0;
            if (!readN(p, end, 4, entries))
                continue;
            for (std::uint64_t e = 0; e < entries && e < 65536; ++e) {
                std::uint64_t id = 0, n = 0;
                if (!readN(p, end, v < 1 ? 2 : 4, id) || !readN(p, end, 1, n))
                    break;
                Item& it = h.items[static_cast<std::uint32_t>(id)];
                for (std::uint64_t k = 0; k < n; ++k) {
                    std::uint64_t a = 0;
                    if (!readN(p, end, wide ? 2 : 1, a))
                        break;
                    const int index = static_cast<int>(a & (wide ? 0x7FFF : 0x7F));
                    if (index > 0)
                        it.props.push_back(index - 1);
                }
            }
        }
    }
    if (!h.items.count(h.primary)) {
        error = "heif: no primary image";
        return false;
    }
    return true;
}

std::vector<std::uint8_t> itemData(const Heif& h, const Item& it, const std::uint8_t* data, std::size_t size) {
    std::vector<std::uint8_t> out;
    for (const Extent& e : it.extents) {
        const std::uint8_t* src = it.construction == 1 ? h.idat : data;
        const std::size_t n = it.construction == 1 ? h.idatSize : size;
        if (!src || e.offset > n)
            return {};
        const std::uint64_t len = e.length == 0 ? n - e.offset : e.length; // (0: to the end)
        if (len > n - e.offset || out.size() + len > (std::size_t{1} << 30))
            return {};
        out.insert(out.end(), src + e.offset, src + e.offset + len);
    }
    return out;
}

const Box* property(const Heif& h, const Item& it, const char* type) {
    for (int i : it.props)
        if (i >= 0 && static_cast<std::size_t>(i) < h.props.size() && h.props[static_cast<std::size_t>(i)].type == type)
            return &h.props[static_cast<std::size_t>(i)];
    return nullptr;
}

// The coded image as a raw stream FFmpeg reads: HEVC Annex B (parameter sets from hvcC, NAL
// units with start codes) or AV1 low-overhead OBUs (temporal delimiter, config OBUs, data).
bool rawStream(const Heif& h, const Item& it, const std::vector<std::uint8_t>& coded, std::vector<std::uint8_t>& out, std::string& suffix) {
    static const std::uint8_t start[4] = {0, 0, 0, 1};
    if (it.type == "hvc1") {
        const Box* c = property(h, it, "hvcC");
        if (!c || c->size < 23)
            return false;
        const int lengthSize = (c->data[21] & 3) + 1;
        const std::uint8_t* p = c->data + 23;
        const std::uint8_t* end = c->data + c->size;
        for (int a = 0, arrays = c->data[22]; a < arrays && end - p >= 3; ++a) {
            const std::uint32_t n = be16(p + 1);
            p += 3;
            for (std::uint32_t k = 0; k < n && end - p >= 2; ++k) {
                const std::uint32_t len = be16(p);
                p += 2;
                if (static_cast<std::uint32_t>(end - p) < len)
                    return false;
                out.insert(out.end(), start, start + 4);
                out.insert(out.end(), p, p + len);
                p += len;
            }
        }
        for (std::size_t at = 0; at + static_cast<std::size_t>(lengthSize) <= coded.size();) {
            std::uint32_t len = 0;
            for (int k = 0; k < lengthSize; ++k)
                len = (len << 8) | coded[at + static_cast<std::size_t>(k)];
            at += static_cast<std::size_t>(lengthSize);
            if (len > coded.size() - at)
                return false;
            out.insert(out.end(), start, start + 4);
            out.insert(out.end(), coded.begin() + static_cast<std::ptrdiff_t>(at), coded.begin() + static_cast<std::ptrdiff_t>(at + len));
            at += len;
        }
        suffix = ".hevc";
        return !out.empty();
    }
    if (it.type == "av01") {
        out = {0x12, 0x00}; // temporal delimiter OBU
        if (const Box* c = property(h, it, "av1C"); c && c->size > 4)
            out.insert(out.end(), c->data + 4, c->data + c->size); // configOBUs (the sequence header)
        out.insert(out.end(), coded.begin(), coded.end());
        suffix = ".obu";
        return true;
    }
    return false;
}

// One coded image through FFmpeg.
Image decodeCoded(const Heif& h, const Item& it, const std::uint8_t* data, std::size_t size, std::string& error) {
    const std::vector<std::uint8_t> coded = itemData(h, it, data, size);
    std::vector<std::uint8_t> raw;
    std::string suffix;
    if (coded.empty() || !rawStream(h, it, coded, raw, suffix)) {
        error = "heif: unsupported or damaged image item (" + it.type + ")";
        return {};
    }
    const TemporaryFile temp(suffix);
    const std::string& path = temp.path;
    if (!writeFile(path, raw, error))
        return {};
    VideoInfo info;
    std::string err;
    std::unique_ptr<VideoDecoder> dec = openVideoDecoder(path, info, err, HardwareDecoding::Off);
    if (!dec) {
        error = err == "ffmpeg not found" ? std::string("heif: ffmpeg is needed to decode HEIC/AVIF images (not found)") : "heif: " + err;
        return {};
    }
    Image img;
    double pts = 0;
    if (dec->decodeNext(img, pts, -1e300, [](int w, int hh) { return Image(w, hh); }) != 1 || img.isNull()) {
        error = "heif: the coded image could not be decoded";
        return {};
    }
    return img;
}

// An image item: coded, or a grid of coded tiles, with its own transforms applied.
Image decodeItem(const Heif& h, std::uint32_t id, const std::uint8_t* data, std::size_t size, std::string& error, int depth = 0) {
    const auto f = h.items.find(id);
    if (f == h.items.end() || depth > 2) {
        error = "heif: missing image item";
        return {};
    }
    const Item& it = f->second;
    Image img;
    if (it.type == "grid") {
        const std::vector<std::uint8_t> g = itemData(h, it, data, size);
        if (g.size() < 8) {
            error = "heif: damaged grid";
            return {};
        }
        const bool wide = (g[1] & 1) != 0;
        const int rows = g[2] + 1, cols = g[3] + 1;
        const std::uint32_t ow = wide ? be32(g.data() + 4) : be16(g.data() + 4);
        const std::uint32_t oh = wide ? (g.size() >= 12 ? be32(g.data() + 8) : 0) : be16(g.data() + 6);
        std::vector<std::uint32_t> tiles;
        for (auto r = h.refs.equal_range("dimg"); r.first != r.second; ++r.first)
            if (r.first->second.first == id)
                tiles = r.first->second.second;
        if (ow == 0 || oh == 0 || std::uint64_t{ow} * oh > static_cast<std::uint64_t>(decodeLimits().maxPixels) ||
            tiles.size() != static_cast<std::size_t>(rows * cols)) {
            error = "heif: damaged grid";
            return {};
        }
        img = Image(static_cast<int>(ow), static_cast<int>(oh));
        int tw = 0, th = 0;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const Image t = decodeItem(h, tiles[static_cast<std::size_t>(r * cols + c)], data, size, error, depth + 1);
                if (t.isNull())
                    return {};
                if (tw == 0) {
                    tw = t.width();
                    th = t.height();
                }
                for (int y = 0; y < t.height(); ++y) {
                    const int dy = r * th + y;
                    if (dy >= img.height())
                        break;
                    const int dx = c * tw, n = std::min(t.width(), img.width() - dx);
                    if (n > 0)
                        std::memcpy(img.scanLine(dy) + static_cast<std::size_t>(dx) * 4u, t.scanLine(y), static_cast<std::size_t>(n) * 4u);
                }
            }
    } else {
        img = decodeCoded(h, it, data, size, error);
        if (img.isNull())
            return img;
        // the coded size may be padded: ispe says the image's
        if (const Box* ispe = property(h, it, "ispe"); ispe && ispe->size >= 12) {
            const int w = static_cast<int>(be32(ispe->data + 4)), hh = static_cast<int>(be32(ispe->data + 8));
            if (w > 0 && hh > 0 && w <= img.width() && hh <= img.height() && (w != img.width() || hh != img.height())) {
                Image cut(w, hh);
                for (int y = 0; y < hh; ++y)
                    std::memcpy(cut.scanLine(y), img.scanLine(y), static_cast<std::size_t>(w) * 4u);
                img = std::move(cut);
            }
        }
    }
    // transforms in the order they are associated: clap, irot, imir
    for (int i : it.props) {
        if (i < 0 || static_cast<std::size_t>(i) >= h.props.size())
            continue;
        const Box& p = h.props[static_cast<std::size_t>(i)];
        if (p.type == "clap" && p.size >= 32) {
            auto frac = [&](int k) {
                const auto num = static_cast<std::int32_t>(be32(p.data + 8 * k)), den = static_cast<std::int32_t>(be32(p.data + 8 * k + 4));
                return den != 0 ? static_cast<double>(num) / den : 0.0;
            };
            const double cw = frac(0), ch = frac(1), hoff = frac(2), voff = frac(3);
            const int w = static_cast<int>(cw + 0.5), hh = static_cast<int>(ch + 0.5);
            const int x0 = static_cast<int>((img.width() - cw) / 2 + hoff + 0.5), y0 = static_cast<int>((img.height() - ch) / 2 + voff + 0.5);
            if (w > 0 && hh > 0 && x0 >= 0 && y0 >= 0 && x0 + w <= img.width() && y0 + hh <= img.height()) {
                Image cut(w, hh);
                for (int y = 0; y < hh; ++y)
                    std::memcpy(cut.scanLine(y), img.scanLine(y0 + y) + static_cast<std::size_t>(x0) * 4u, static_cast<std::size_t>(w) * 4u);
                img = std::move(cut);
            }
        } else if (p.type == "irot" && p.size >= 1) {
            const int ccw = p.data[0] & 3; // counter-clockwise quarter turns
            if (ccw) {
                Image turned;
                rotateImage(img, turned, (4 - ccw) % 4);
                img = std::move(turned);
            }
        } else if (p.type == "imir" && p.size >= 1) {
            const bool topBottom = (p.data[0] & 1) != 0; // axis 1: about the horizontal axis
            Image m(img.width(), img.height());
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x) {
                    const int sx = topBottom ? x : img.width() - 1 - x, sy = topBottom ? img.height() - 1 - y : y;
                    std::memcpy(m.scanLine(y) + static_cast<std::size_t>(x) * 4u, img.scanLine(sy) + static_cast<std::size_t>(sx) * 4u, 4);
                }
            img = std::move(m);
        }
    }
    return img;
}

bool isAlphaAux(const Heif& h, const Item& it) {
    const Box* aux = property(h, it, "auxC");
    if (!aux || aux->size <= 4)
        return false;
    const std::string urn(reinterpret_cast<const char*>(aux->data + 4), strnlen(reinterpret_cast<const char*>(aux->data + 4), aux->size - 4));
    return urn == "urn:mpeg:hevc:2015:auxid:1" || urn == "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha";
}

} // namespace

bool isHeif(const std::uint8_t* data, std::size_t size) {
    if (size < 16 || std::memcmp(data + 4, "ftyp", 4) != 0)
        return false;
    const std::size_t boxSize = std::min<std::size_t>(be32(data), size);
    static const char* const brands[] = {"heic", "heix", "heim", "heis", "hevc", "hevx", "mif1", "msf1", "avif", "avis", "mif2"};
    for (std::size_t at = 8; at + 4 <= boxSize; at += 4) {
        if (at == 12)
            continue; // (the minor version)
        for (const char* b : brands)
            if (std::memcmp(data + at, b, 4) == 0)
                return true;
    }
    return false;
}

Image decodeHeif(const std::uint8_t* data, std::size_t size, std::string& error) {
    Heif h;
    if (!parse(data, size, h, error))
        return {};
    Image img = decodeItem(h, h.primary, data, size, error);
    if (img.isNull())
        return img;
    const Item& primary = h.items.at(h.primary);
    // alpha: an auxiliary image that references the primary one
    for (auto r = h.refs.equal_range("auxl"); r.first != r.second; ++r.first) {
        const auto& [from, to] = r.first->second;
        if (std::find(to.begin(), to.end(), h.primary) == to.end() || !h.items.count(from) || !isAlphaAux(h, h.items.at(from)))
            continue;
        std::string err;
        const Image a = decodeItem(h, from, data, size, err);
        if (a.size() != img.size())
            break; // (an alpha of another size: left out)
        for (int y = 0; y < img.height(); ++y) {
            std::uint8_t* p = img.scanLine(y);
            const std::uint8_t* q = a.scanLine(y);
            for (int x = 0; x < img.width(); ++x, p += 4) {
                const Color c = Color::fromRgba(p[2], p[1], p[0], 255);
                storePremultiplied(p, c.r, c.g, c.b, q[x * 4 + 1]); // (the gray alpha image's luma)
            }
        }
        break;
    }
    // the ICC profile (colr 'prof'/'rICC') and the EXIF item
    if (const Box* colr = property(h, primary, "colr"); colr && colr->size > 4 &&
                                                         (std::memcmp(colr->data, "prof", 4) == 0 || std::memcmp(colr->data, "rICC", 4) == 0))
        img.setIccProfile(std::vector<std::uint8_t>(colr->data + 4, colr->data + colr->size));
    for (auto r = h.refs.equal_range("cdsc"); r.first != r.second; ++r.first) {
        const auto& [from, to] = r.first->second;
        const auto it = h.items.find(from);
        if (it == h.items.end() || it->second.type != "Exif" || std::find(to.begin(), to.end(), h.primary) == to.end())
            continue;
        std::vector<std::uint8_t> e = itemData(h, it->second, data, size);
        if (e.size() > 4) {
            const std::uint32_t skip = be32(e.data()); // the offset to the TIFF header
            if (skip + 4 <= e.size()) {
                std::vector<std::uint8_t> tiff(e.begin() + 4 + skip, e.end());
                exifSetOrientation(tiff, 1); // (irot/imir are applied already)
                img.setExif(std::move(tiff));
            }
        }
        break;
    }
    return img;
}

} // namespace lmb::detail
