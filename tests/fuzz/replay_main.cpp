// Runs fuzz targets once over files, without libFuzzer (any compiler; CTest in every build,
// under ASan in linux-asan): the seeds from tests/data and the findings in tests/fuzz/findings.
//   lmb_fuzz_replay <data dir> <findings dir> [target]
// Each finding lives in findings/<target>/: an input that once crashed or ran away.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fuzz_targets.h"

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: lmb_fuzz_replay <data dir> <findings dir> [target]\n");
        return 2;
    }
    lmb::fuzz::prepare();
    int files = 0;
    for (const auto& t : lmb::fuzz::targets()) {
        if (argc > 3 && std::string(argv[3]) != t.name)
            continue;
        std::vector<fs::path> dirs;
        for (const char* seed : t.seeds)
            dirs.push_back(fs::path(argv[1]) / seed);
        dirs.push_back(fs::path(argv[2]) / t.name);
        const auto start = std::chrono::steady_clock::now();
        int count = 0;
        for (const fs::path& dir : dirs) {
            std::error_code ec;
            if (!fs::is_directory(dir, ec))
                continue;
            std::vector<fs::path> paths;
            for (const auto& e : fs::recursive_directory_iterator(dir, ec))
                if (e.is_regular_file() && e.path().extension() != ".py")
                    paths.push_back(e.path());
            std::sort(paths.begin(), paths.end());
            for (const fs::path& p : paths) {
                std::ifstream in(p, std::ios::binary);
                const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                t.run(bytes.data(), bytes.size());
                ++count;
            }
        }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("%-8s %4d files  %.1f s\n", t.name, count, s);
        files += count;
    }
    std::printf("%d files, no crash\n", files);
    return 0;
}
