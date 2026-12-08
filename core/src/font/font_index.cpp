// The font index: scans the system font directories (and LMB_FONT_PATH) without
// fontconfig, and matches a CSS family list, weight and style to a face, with fallbacks
// for missing characters.

#include "font/font_index.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>

namespace lmb::detail::font {

namespace {

namespace fs = std::filesystem;

struct Entry {
    fs::path path;
    int face = 0;
    FaceInfo info;
    std::string familyLower;
};

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Reads `len` bytes at `offset` (shorter at the end of the file).
std::vector<std::uint8_t> readRange(std::ifstream& in, std::uint64_t offset, std::size_t len) {
    std::vector<std::uint8_t> buf(len);
    in.clear();
    in.seekg(static_cast<std::streamoff>(offset));
    in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(len));
    buf.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    return buf;
}

std::uint32_t be32(const std::vector<std::uint8_t>& b, std::size_t at) {
    return at + 4 <= b.size() ? (std::uint32_t{b[at]} << 24 | std::uint32_t{b[at + 1]} << 16 | std::uint32_t{b[at + 2]} << 8 | b[at + 3]) : 0;
}
std::uint16_t be16(const std::vector<std::uint8_t>& b, std::size_t at) {
    return at + 2 <= b.size() ? static_cast<std::uint16_t>(b[at] << 8 | b[at + 1]) : 0;
}

// Indexes the faces of one file, reading only the directory and the name/OS/2/post tables.
void indexFile(const fs::path& path, std::vector<Entry>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return;
    const std::vector<std::uint8_t> head = readRange(in, 0, 12);
    std::vector<std::uint32_t> faces;
    if (be32(head, 0) == 0x74746366u) { // 'ttcf'
        const std::uint32_t count = std::min<std::uint32_t>(be32(head, 8), 256);
        const std::vector<std::uint8_t> offs = readRange(in, 12, 4u * count);
        for (std::uint32_t i = 0; i < count; ++i)
            faces.push_back(be32(offs, 4u * i));
    } else {
        faces.push_back(0);
    }
    for (std::size_t f = 0; f < faces.size(); ++f) {
        const std::vector<std::uint8_t> dirHead = readRange(in, faces[f], 12);
        const std::uint32_t version = be32(dirHead, 0);
        if (version != 0x00010000u && version != 0x4F54544Fu /* OTTO */ && version != 0x74727565u /* true */)
            continue;
        const std::size_t numTables = std::min<std::size_t>(be16(dirHead, 4), 256);
        const std::vector<std::uint8_t> dir = readRange(in, faces[f] + 12, 16 * numTables);
        std::vector<std::uint8_t> tables[3]; // name, OS/2, post
        bool hasOutlines = false;
        for (std::size_t t = 0; t < numTables; ++t) {
            const std::uint32_t tg = be32(dir, 16 * t), off = be32(dir, 16 * t + 8), len = be32(dir, 16 * t + 12);
            int slot = -1;
            if (tg == 0x6E616D65u) slot = 0;      // name
            else if (tg == 0x4F532F32u) slot = 1; // OS/2
            else if (tg == 0x706F7374u) slot = 2; // post
            else if (tg == 0x676C7966u || tg == 0x43464620u) hasOutlines = true; // glyf, 'CFF '
            if (slot >= 0)
                tables[slot] = readRange(in, off, std::min<std::uint32_t>(len, 1u << 20));
        }
        if (!hasOutlines) // bitmap-only fonts (e.g. color emoji) can't be drawn
            continue;
        Entry e;
        e.path = path;
        e.face = static_cast<int>(f);
        if (!Font::readInfoFromTables(tables[0].data(), tables[0].size(), tables[1].data(), tables[1].size(), tables[2].data(),
                                      tables[2].size(), e.info))
            continue;
        e.familyLower = lower(e.info.family);
        out.push_back(std::move(e));
    }
}

std::vector<fs::path> fontDirectories() {
    std::vector<fs::path> dirs;
    auto env = [](const char* name) -> std::string {
        const char* v = std::getenv(name);
        return v ? v : "";
    };
    if (const std::string extra = env("LMB_FONT_PATH"); !extra.empty()) {
#ifdef _WIN32
        const char sep = ';';
#else
        const char sep = ':';
#endif
        std::size_t start = 0;
        while (start <= extra.size()) {
            const std::size_t end = extra.find(sep, start);
            const std::string part = extra.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!part.empty())
                dirs.emplace_back(part);
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
    }
#ifdef _WIN32
    std::string win = env("WINDIR");
    if (win.empty())
        win = env("SystemRoot");
    if (!win.empty())
        dirs.emplace_back(fs::path(win) / "Fonts");
    if (const std::string local = env("LOCALAPPDATA"); !local.empty())
        dirs.emplace_back(fs::path(local) / "Microsoft" / "Windows" / "Fonts");
#else
    dirs.emplace_back("/usr/share/fonts");
    dirs.emplace_back("/usr/local/share/fonts");
    if (const std::string data = env("XDG_DATA_HOME"); !data.empty())
        dirs.emplace_back(fs::path(data) / "fonts");
    if (const std::string home = env("HOME"); !home.empty()) {
        dirs.emplace_back(fs::path(home) / ".local" / "share" / "fonts");
        dirs.emplace_back(fs::path(home) / ".fonts");
    }
#endif
    return dirs;
}

class Index {
public:
    static Index& instance() {
        static Index idx;
        return idx;
    }

    std::shared_ptr<const Font> match(const std::vector<std::string>& families, int weight, bool italic) {
        std::lock_guard<std::mutex> lock(mutex_);
        build();
        for (const std::string& fam : families)
            for (const std::string& name : expand(fam))
                if (auto f = best(name, weight, italic))
                    return f;
        for (const std::string& name : expand("sans-serif"))
            if (auto f = best(name, weight, italic))
                return f;
        return entries_.empty() ? nullptr : load(entries_.front());
    }

    std::shared_ptr<const Font> fallbackFor(char32_t cp, int weight, bool italic) {
        std::lock_guard<std::mutex> lock(mutex_);
        build();
        static const char* const chain[] = {"Noto Sans", "DejaVu Sans", "Noto Sans Symbols", "Noto Sans Symbols2", "Noto Sans Math",
                                            "Noto Sans CJK SC", "Noto Sans CJK JP", "Noto Sans Arabic", "Noto Sans Hebrew",
                                            "Noto Sans Devanagari", "Noto Sans Thai", "Segoe UI", "Segoe UI Symbol", "Arial",
                                            "Microsoft YaHei", "MS Gothic", "Arial Unicode MS", "FreeSans", "Liberation Sans"};
        for (const char* fam : chain)
            if (auto f = best(lower(fam), weight, italic); f && f->glyphIndex(cp) != 0)
                return f;
        return nullptr;
    }

    std::vector<std::string> familyNames() {
        std::lock_guard<std::mutex> lock(mutex_);
        build();
        std::vector<std::string> out;
        for (const Entry& e : entries_)
            if (!e.info.family.empty())
                out.push_back(e.info.family);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    std::size_t size() {
        std::lock_guard<std::mutex> lock(mutex_);
        build();
        return entries_.size();
    }

private:
    void build() {
        if (built_)
            return;
        built_ = true;
        for (const fs::path& dir : fontDirectories()) {
            std::error_code ec;
            if (!fs::is_directory(dir, ec))
                continue;
            for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec;
                 it.increment(ec)) {
                if (!it->is_regular_file(ec))
                    continue;
                const std::string ext = lower(it->path().extension().string());
                if (ext == ".ttf" || ext == ".otf" || ext == ".ttc" || ext == ".otc")
                    indexFile(it->path(), entries_);
                if (entries_.size() > 20000)
                    return;
            }
        }
    }

    static std::vector<std::string> expand(const std::string& family) {
        std::string f = lower(family);
        if (f == "sans-serif" || f == "system-ui" || f == "sans")
            return {"noto sans", "dejavu sans", "liberation sans", "arial", "segoe ui", "helvetica", "freesans", "ubuntu"};
        if (f == "serif")
            return {"noto serif", "dejavu serif", "liberation serif", "times new roman", "freeserif"};
        if (f == "monospace")
            return {"dejavu sans mono", "noto sans mono", "liberation mono", "consolas", "courier new", "freemono"};
        if (f == "cursive")
            return {"comic sans ms", "noto sans"};
        if (f == "fantasy")
            return {"impact", "noto sans"};
        return {f};
    }

    // The closest weight/style of a family (CSS font matching, simplified).
    std::shared_ptr<const Font> best(const std::string& familyLower, int weight, bool italic) {
        const Entry* pick = nullptr;
        int bestScore = 1 << 30;
        for (const Entry& e : entries_) {
            if (e.familyLower != familyLower)
                continue;
            int score = std::abs(e.info.weight - weight);
            if (e.info.weight < weight && weight > 500) // bold requests prefer heavier faces
                score += 50;
            if (e.info.italic != italic)
                score += 1000;
            if (score < bestScore) {
                bestScore = score;
                pick = &e;
            }
        }
        return pick ? load(*pick) : nullptr;
    }

    std::shared_ptr<const Font> load(const Entry& e) {
        const std::string key = e.path.string() + "#" + std::to_string(e.face);
        if (const auto it = loaded_.find(key); it != loaded_.end())
            return it->second;
        std::ifstream in(e.path, std::ios::binary);
        std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        auto f = Font::load(std::move(data), e.face, error);
        if (loaded_.size() > 64) // keep memory bounded (CJK fonts are large)
            loaded_.clear();
        loaded_.emplace(key, f);
        return f;
    }

    std::mutex mutex_;
    bool built_ = false;
    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::shared_ptr<const Font>> loaded_;
};

} // namespace

std::shared_ptr<const Font> match(const std::vector<std::string>& families, int weight, bool italic) {
    return Index::instance().match(families, weight, italic);
}

std::shared_ptr<const Font> fallbackFor(char32_t cp, int weight, bool italic) {
    return Index::instance().fallbackFor(cp, weight, italic);
}

std::vector<std::string> families() { return Index::instance().familyNames(); }

std::size_t indexedFaces() { return Index::instance().size(); }

} // namespace lmb::detail::font
