// Ghostscript as a separate process: found in PATH (on Windows also under
// Program Files\\gs); LMB_GHOSTSCRIPT overrides the path, "none" disables it. EPS and PDF.

#include "codecs/ghostscript.h"

#include <cstdlib>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string_view>

#include "codecs/codecs.h"
#include "io/file_io.h"
#include "io/process.h"

namespace lmb::detail {

namespace {
constexpr int kGhostscriptTimeoutMs = 30000;

} // namespace

std::string ghostscript() {
    if (const char* env = std::getenv("LMB_GHOSTSCRIPT"); env && *env)
        return std::string(env) == "none" ? std::string() : std::string(env);
#ifdef _WIN32
    std::string found = findExecutable({"gswin64c", "gswin32c", "gs"});
    if (!found.empty())
        return found;
    // the installer doesn't add itself to PATH: look in Program Files\gs\gs*\bin
    for (const char* var : {"ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"}) {
        const char* root = std::getenv(var);
        if (!root)
            continue;
        std::error_code ec;
        const std::filesystem::path gsDir = pathFromUtf8(root) / "gs";
        for (std::filesystem::directory_iterator it(gsDir, ec), end; it != end && !ec; it.increment(ec))
            for (const char* exe : {"gswin64c.exe", "gswin32c.exe"}) {
                const std::filesystem::path p = it->path() / "bin" / exe;
                if (std::filesystem::is_regular_file(p, ec)) {
                    const std::u8string u = p.u8string();
                    return std::string(u.begin(), u.end());
                }
            }
    }
    return {};
#else
    return findExecutable({"gs"});
#endif
}

Image renderWithGhostscript(const std::string& gs, const std::uint8_t* input, std::size_t size, const std::string& suffix,
                            const std::vector<std::string>& options, std::string& error, double dpi, const std::string& postscript) {
    const TemporaryFile inFile(suffix), outFile(".png");
    const std::string &in = inFile.path, &out = outFile.path;
    if (!writeFile(in, std::vector<std::uint8_t>(input, input + size), error))
        return {};
    std::vector<std::string> argv = {gs, "-q", "-dSAFER", "-dBATCH", "-dNOPAUSE"};
    argv.insert(argv.end(), options.begin(), options.end());
    char res[32];
    std::snprintf(res, sizeof res, "-r%.6f", dpi > 0 ? dpi : 96.0);
    for (const char* a : {"-sDEVICE=pngalpha", static_cast<const char*>(res), "-dTextAlphaBits=4", "-dGraphicsAlphaBits=4"})
        argv.emplace_back(a);
    argv.push_back("-sOutputFile=" + out);
    if (!postscript.empty()) {
        argv.push_back("-c");
        argv.push_back(postscript);
    }
    argv.push_back("-f");
    argv.push_back(in);
    if (!runProcess(argv, kGhostscriptTimeoutMs, error)) {
        error = "ghostscript: " + error;
        return {};
    }
    std::vector<std::uint8_t> png;
    if (!readFile(out, png, error)) {
        error = "ghostscript wrote no image";
        return {};
    }
    return decodePng(png.data(), png.size(), error);
}


Image renderRegionWithGhostscript(const std::string& gs, const std::uint8_t* input, std::size_t size, const std::string& suffix,
                                  const std::vector<std::string>& options, double dpi, double left, double bottom, int width, int height,
                                  std::string& error) {
    if (width <= 0 || height <= 0 || !(dpi > 0)) {
        error = "ghostscript: empty region";
        return {};
    }
    char install[160];
    std::snprintf(install, sizeof install, "<</Install {%.6f %.6f translate}>> setpagedevice", -left, -bottom);
    std::vector<std::string> args = options;
    char geom[48];
    std::snprintf(geom, sizeof geom, "-g%dx%d", width, height);
    args.insert(args.end(), {std::string(geom), "-dFIXEDMEDIA"});
    return renderWithGhostscript(gs, input, size, suffix, args, error, dpi, install);
}

bool epsBoundingBox(const std::uint8_t* data, std::size_t size, double box[4]) {
    // the PostScript part of a DOS EPS
    if (size >= 30 && data[0] == 0xC5 && data[1] == 0xD0 && data[2] == 0xD3 && data[3] == 0xC6) {
        const std::uint32_t start = data[4] | (data[5] << 8) | (data[6] << 16) | (std::uint32_t{data[7]} << 24);
        const std::uint32_t len = data[8] | (data[9] << 8) | (data[10] << 16) | (std::uint32_t{data[11]} << 24);
        if (start >= size || len > size - start)
            return false;
        data += start;
        size = len;
    }
    const std::string_view text(reinterpret_cast<const char*>(data), std::min<std::size_t>(size, 64 * 1024));
    for (const char* key : {"%%HiResBoundingBox:", "%%BoundingBox:"}) {
        const std::size_t at = text.find(key);
        if (at == std::string_view::npos)
            continue;
        const std::string line(text.substr(at + std::strlen(key), 120));
        double v[4];
        if (std::sscanf(line.c_str(), "%lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3]) == 4 && v[2] > v[0] && v[3] > v[1]) {
            std::copy(v, v + 4, box);
            return true;
        }
    }
    return false;
}

bool pdfPageBox(const std::uint8_t* data, std::size_t size, int page, double box[4]) {
    const std::string gs = ghostscript();
    if (gs.empty())
        return false;
    const TemporaryFile inFile(".pdf");
    const std::string& in = inFile.path;
    std::string error;
    if (!writeFile(in, std::vector<std::uint8_t>(data, data + size), error))
        return false;
    std::string ps;
    for (char c : in) {
        if (c == '\\' || c == '(' || c == ')')
            ps += '\\';
        ps += c;
    }
    const std::string script = "(" + ps + ") (r) file runpdfbegin " + std::to_string(page + 1) +
                               " pdfgetpage dup /CropBox pget {exch pop} {/MediaBox pget pop} ifelse == quit";
    std::string out;
    if (!captureOutput({gs, "-q", "-dNODISPLAY", "-dSAFER", "--permit-file-read=" + in, "-c", script}, kGhostscriptTimeoutMs, 4096, out, error))
        return false;
    double v[4];
    const std::size_t open = out.find('[');
    if (open == std::string::npos || std::sscanf(out.c_str() + open + 1, "%lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3]) != 4 || !(v[2] > v[0]) || !(v[3] > v[1]))
        return false;
    std::copy(v, v + 4, box);
    return true;
}

} // namespace lmb::detail
