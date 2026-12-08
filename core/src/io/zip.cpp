// The ZIP reader and writer: stored or deflated entries, CRC-32, UTF-8 names, ZIP64.

#include "io/zip.h"

#include <algorithm>
#include <cstring>

#include "codecs/checksum.h"
#include "codecs/deflate.h"
#include "codecs/inflate.h"

namespace lmb::detail {

namespace {
constexpr std::uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;
constexpr std::uint32_t kEnd64 = 0x06064b50, kLocator64 = 0x07064b50;
constexpr std::uint64_t kMax32 = 0xffffffffu;
constexpr std::uint16_t kUtf8 = 1u << 11;

void put16(std::vector<std::uint8_t>& o, std::uint32_t v) {
    o.push_back(static_cast<std::uint8_t>(v));
    o.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(std::vector<std::uint8_t>& o, std::uint32_t v) {
    put16(o, v & 0xffff);
    put16(o, v >> 16);
}
void put64(std::vector<std::uint8_t>& o, std::uint64_t v) {
    put32(o, static_cast<std::uint32_t>(v));
    put32(o, static_cast<std::uint32_t>(v >> 32));
}
std::uint32_t clamp32(std::uint64_t v) { return v >= kMax32 ? 0xffffffffu : static_cast<std::uint32_t>(v); }

// little-endian reads with bounds (false when outside)
struct Cursor {
    const std::uint8_t* p;
    std::size_t size, pos;
    bool ok = true;
    bool need(std::size_t n) {
        if (!ok || pos > size || size - pos < n)
            ok = false;
        return ok;
    }
    std::uint64_t le(int bytes) {
        if (!need(static_cast<std::size_t>(bytes)))
            return 0;
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < static_cast<std::size_t>(bytes); ++i)
            v |= static_cast<std::uint64_t>(p[pos + i]) << (8 * i);
        pos += static_cast<std::size_t>(bytes);
        return v;
    }
    std::uint16_t u16() { return static_cast<std::uint16_t>(le(2)); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(le(4)); }
    std::uint64_t u64() { return le(8); }
    void skip(std::size_t n) {
        if (need(n))
            pos += n;
    }
};
} // namespace

ZipWriter::ZipWriter(std::time_t modified) {
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &modified);
#else
    localtime_r(&modified, &t);
#endif
    const int year = std::clamp(t.tm_year + 1900, 1980, 2107);
    dosTime_ = static_cast<std::uint16_t>((t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec / 2));
    dosDate_ = static_cast<std::uint16_t>(((year - 1980) << 9) | ((t.tm_mon + 1) << 5) | t.tm_mday);
}

void ZipWriter::add(const std::string& name, const std::uint8_t* data, std::size_t size, int level) {
    Entry e;
    e.name = name;
    e.size = size;
    e.crc = crc32(0, data, size);
    e.offset = out_.size();
    std::vector<std::uint8_t> packed;
    if (level > 0 && size > 0) {
        packed = deflateRaw(data, size, std::min(level, 9));
        if (packed.size() < size)
            e.method = 8;
    }
    const std::uint8_t* body = e.method == 8 ? packed.data() : data;
    e.packed = e.method == 8 ? packed.size() : size;
    const bool big = e.size >= kMax32 || e.packed >= kMax32;
    put32(out_, kLocal);
    put16(out_, big ? 45 : 20);
    put16(out_, kUtf8);
    put16(out_, e.method);
    put16(out_, dosTime_);
    put16(out_, dosDate_);
    put32(out_, e.crc);
    put32(out_, big ? 0xffffffffu : static_cast<std::uint32_t>(e.packed));
    put32(out_, big ? 0xffffffffu : static_cast<std::uint32_t>(e.size));
    put16(out_, static_cast<std::uint32_t>(name.size()));
    put16(out_, big ? 20 : 0);
    out_.insert(out_.end(), name.begin(), name.end());
    if (big) { // ZIP64 extra: both sizes in the local header
        put16(out_, 0x0001);
        put16(out_, 16);
        put64(out_, e.size);
        put64(out_, e.packed);
    }
    if (e.packed > 0)
        out_.insert(out_.end(), body, body + e.packed);
    entries_.push_back(std::move(e));
}

std::vector<std::uint8_t> ZipWriter::finish() {
    const std::uint64_t cdStart = out_.size();
    for (const Entry& e : entries_) {
        std::vector<std::uint8_t> extra;
        if (e.size >= kMax32)
            put64(extra, e.size);
        if (e.packed >= kMax32)
            put64(extra, e.packed);
        if (e.offset >= kMax32)
            put64(extra, e.offset);
        put32(out_, kCentral);
        put16(out_, (3u << 8) | 45); // made by: Unix, 4.5
        put16(out_, extra.empty() ? 20 : 45);
        put16(out_, kUtf8);
        put16(out_, e.method);
        put16(out_, dosTime_);
        put16(out_, dosDate_);
        put32(out_, e.crc);
        put32(out_, clamp32(e.packed));
        put32(out_, clamp32(e.size));
        put16(out_, static_cast<std::uint32_t>(e.name.size()));
        put16(out_, extra.empty() ? 0u : static_cast<std::uint32_t>(extra.size() + 4));
        put16(out_, 0); // comment
        put16(out_, 0); // disk
        put16(out_, 0); // internal attributes
        put32(out_, 0100644u << 16); // external: a regular file, rw-r--r--
        put32(out_, clamp32(e.offset));
        out_.insert(out_.end(), e.name.begin(), e.name.end());
        if (!extra.empty()) {
            put16(out_, 0x0001);
            put16(out_, static_cast<std::uint32_t>(extra.size()));
            out_.insert(out_.end(), extra.begin(), extra.end());
        }
    }
    const std::uint64_t cdSize = out_.size() - cdStart, count = entries_.size();
    if (count >= 0xffff || cdStart >= kMax32 || cdSize >= kMax32) {
        const std::uint64_t end64 = out_.size();
        put32(out_, kEnd64);
        put64(out_, 44);
        put16(out_, 45);
        put16(out_, 45);
        put32(out_, 0);
        put32(out_, 0);
        put64(out_, count);
        put64(out_, count);
        put64(out_, cdSize);
        put64(out_, cdStart);
        put32(out_, kLocator64);
        put32(out_, 0);
        put64(out_, end64);
        put32(out_, 1);
    }
    put32(out_, kEnd);
    put16(out_, 0);
    put16(out_, 0);
    put16(out_, static_cast<std::uint32_t>(std::min<std::uint64_t>(count, 0xffff)));
    put16(out_, static_cast<std::uint32_t>(std::min<std::uint64_t>(count, 0xffff)));
    put32(out_, clamp32(cdSize));
    put32(out_, clamp32(cdStart));
    put16(out_, 0);
    entries_.clear();
    return std::move(out_);
}

bool ZipReader::open(const std::vector<std::uint8_t>& archive, std::string& error) {
    data_ = &archive;
    entries_.clear();
    const std::size_t n = archive.size();
    if (n < 22) {
        error = "not a zip archive (too short)";
        return false;
    }
    // the end record: the last 22 bytes plus at most a 65535-byte comment
    std::size_t endPos = std::string::npos;
    for (std::size_t i = n - 22 + 1; i-- > (n > 22 + 65535 ? n - 22 - 65535 : 0);) {
        Cursor c{archive.data(), n, i};
        if (c.u32() == kEnd) {
            endPos = i;
            break;
        }
    }
    if (endPos == std::string::npos) {
        error = "not a zip archive (no end record)";
        return false;
    }
    Cursor c{archive.data(), n, endPos + 4};
    const std::uint16_t disk = c.u16(), cdDisk = c.u16();
    c.u16();
    std::uint64_t count = c.u16();
    std::uint64_t cdSize = c.u32(), cdStart = c.u32();
    if (disk != 0 || cdDisk != 0) {
        error = "multi-disk zip archives are not supported";
        return false;
    }
    if (endPos >= 20) { // ZIP64 locator right before the end record
        Cursor l{archive.data(), n, endPos - 20};
        if (l.u32() == kLocator64) {
            l.u32();
            const std::uint64_t end64 = l.u64();
            Cursor e{archive.data(), n, static_cast<std::size_t>(std::min<std::uint64_t>(end64, n))};
            if (e.u32() != kEnd64) {
                error = "broken zip64 end record";
                return false;
            }
            e.skip(8 + 2 + 2 + 4 + 4 + 8);
            count = e.u64();
            cdSize = e.u64();
            cdStart = e.u64();
            if (!e.ok) {
                error = "broken zip64 end record";
                return false;
            }
        }
    }
    if (cdStart > n || cdSize > n - cdStart) {
        error = "broken zip archive (central directory outside the file)";
        return false;
    }
    Cursor d{archive.data(), static_cast<std::size_t>(cdStart + cdSize), static_cast<std::size_t>(cdStart)};
    for (std::uint64_t k = 0; k < count; ++k) {
        if (d.u32() != kCentral) {
            error = "broken zip archive (central directory)";
            return false;
        }
        Entry e;
        d.skip(4);
        e.flags = d.u16();
        e.method = d.u16();
        d.skip(4);
        e.crc = d.u32();
        e.packed = d.u32();
        e.size = d.u32();
        const std::uint16_t nameLen = d.u16(), extraLen = d.u16(), commentLen = d.u16();
        d.skip(8);
        e.offset = d.u32();
        if (!d.need(nameLen)) break;
        e.name.assign(reinterpret_cast<const char*>(archive.data() + d.pos), nameLen);
        d.pos += nameLen;
        Cursor x{archive.data(), std::min(d.size, d.pos + extraLen), d.pos};
        while (x.ok && x.pos + 4 <= x.size) {
            const std::uint16_t id = x.u16(), len = x.u16();
            const std::size_t next = x.pos + len;
            if (id == 0x0001) {
                if (e.size == kMax32) e.size = x.u64();
                if (e.packed == kMax32) e.packed = x.u64();
                if (e.offset == kMax32) e.offset = x.u64();
            }
            x.pos = next;
        }
        d.skip(static_cast<std::size_t>(extraLen) + commentLen);
        if (!d.ok) break;
        entries_.push_back(std::move(e));
    }
    if (!d.ok) {
        error = "broken zip archive (central directory)";
        entries_.clear();
        return false;
    }
    return true;
}

const ZipReader::Entry* ZipReader::find(const std::string& name) const {
    for (const Entry& e : entries_)
        if (e.name == name)
            return &e;
    return nullptr;
}

bool ZipReader::read(const std::string& name, std::vector<std::uint8_t>& out, std::string& error, std::size_t maxSize) const {
    const Entry* e = find(name);
    if (!e) {
        error = "zip entry not found: " + name;
        return false;
    }
    return read(*e, out, error, maxSize);
}

bool ZipReader::read(const Entry& e, std::vector<std::uint8_t>& out, std::string& error, std::size_t maxSize) const {
    out.clear();
    if (!data_) {
        error = "zip archive not open";
        return false;
    }
    if (e.flags & 1u) {
        error = "encrypted zip entries are not supported: " + e.name;
        return false;
    }
    if (e.size > maxSize) {
        error = "zip entry too large: " + e.name;
        return false;
    }
    const std::vector<std::uint8_t>& a = *data_;
    Cursor c{a.data(), a.size(), static_cast<std::size_t>(std::min<std::uint64_t>(e.offset, a.size()))};
    if (c.u32() != kLocal) {
        error = "broken zip entry: " + e.name;
        return false;
    }
    c.skip(22);
    const std::uint16_t nameLen = c.u16(), extraLen = c.u16();
    c.skip(static_cast<std::size_t>(nameLen) + extraLen);
    if (!c.ok || e.packed > a.size() - c.pos) {
        error = "broken zip entry: " + e.name;
        return false;
    }
    const std::uint8_t* body = a.data() + c.pos;
    if (e.method == 0) {
        if (e.packed != e.size) {
            error = "broken zip entry: " + e.name;
            return false;
        }
        out.assign(body, body + e.packed);
    } else if (e.method == 8) {
        out.reserve(static_cast<std::size_t>(e.size));
        if (!inflateRaw(body, static_cast<std::size_t>(e.packed), out, static_cast<std::size_t>(e.size), error))
            return false;
        if (out.size() != e.size) {
            error = "broken zip entry (size): " + e.name;
            return false;
        }
    } else {
        error = "unsupported zip compression method " + std::to_string(e.method) + ": " + e.name;
        return false;
    }
    if (crc32(0, out.data(), out.size()) != e.crc) {
        error = "zip entry checksum mismatch: " + e.name;
        out.clear();
        return false;
    }
    return true;
}

} // namespace lmb::detail
