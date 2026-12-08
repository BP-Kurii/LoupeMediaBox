// PDF and PDF-based Adobe Illustrator files (.ai): rendered by Ghostscript
// at 96 dpi, the crop box of one page, transparent background. No Ghostscript:
// an error (PDFs have no embedded preview to fall back to).

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>

#include "codecs/codecs.h"
#include "codecs/ghostscript.h"
#include "io/file_io.h"
#include "io/process.h"

namespace lmb::detail {

namespace {
constexpr int kCountTimeoutMs = 30000;
} // namespace

bool isPdf(const std::uint8_t* data, std::size_t size) {
    // "%PDF-" within the first 1024 bytes (the specification allows something in front)
    const std::size_t n = std::min<std::size_t>(size, 1024);
    for (std::size_t i = 0; i + 5 <= n; ++i)
        if (std::memcmp(data + i, "%PDF-", 5) == 0)
            return true;
    return false;
}

Image decodePdf(const std::uint8_t* data, std::size_t size, int page, std::string& error) {
    if (!isPdf(data, size)) {
        error = "pdf: not a PDF file";
        return {};
    }
    const std::string gs = ghostscript();
    if (gs.empty()) {
        error = "pdf: ghostscript not found";
        return {};
    }
    if (page < 0) {
        error = "pdf: invalid page";
        return {};
    }
    const std::string p = std::to_string(page + 1);
    Image img = renderWithGhostscript(gs, data, size, ".pdf", {"-dUseCropBox", "-dFirstPage=" + p, "-dLastPage=" + p}, error);
    if (img.isNull()) {
        const int pages = pdfPageCount(data, size);
        error = pages > 0 && page >= pages ? "pdf: there is no page " + p + " (" + std::to_string(pages) + " pages)" : "pdf: " + error;
    }
    return img;
}

Image decodePdfFirstPage(const std::uint8_t* data, std::size_t size, std::string& error) { return decodePdf(data, size, 0, error); }

int pdfPageCount(const std::uint8_t* data, std::size_t size) {
    const std::string gs = ghostscript();
    if (gs.empty() || !isPdf(data, size))
        return 0;
    const TemporaryFile in(".pdf");
    std::string error;
    if (!writeFile(in.path, std::vector<std::uint8_t>(data, data + size), error))
        return 0;
    // the file name as a PostScript string: escape \ ( )
    std::string ps;
    for (char c : in.path) {
        if (c == '\\' || c == '(' || c == ')')
            ps += '\\';
        ps += c;
    }
    std::string out;
    const std::vector<std::string> argv = {gs, "-q", "-dNODISPLAY", "-dSAFER", "--permit-file-read=" + in.path, "-c",
                                           "(" + ps + ") (r) file runpdfbegin pdfpagecount = quit"};
    if (!captureOutput(argv, kCountTimeoutMs, 4096, out, error))
        return 0;
    try {
        const int n = std::stoi(out);
        return n > 0 ? n : 0;
    } catch (...) {
        return 0;
    }
}

} // namespace lmb::detail
