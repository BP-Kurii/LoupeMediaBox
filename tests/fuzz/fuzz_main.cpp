// libFuzzer entry (preset linux-fuzz):  LMB_FUZZ_TARGET=image build/linux-fuzz/bin/lmb_fuzz corpus/ seeds/
// tools/fuzz/run_fuzz.py prepares the corpora and runs every target in turn.

#include <cstdio>
#include <cstdlib>

#include "fuzz_targets.h"

namespace {
const lmb::fuzz::Target* target = nullptr;
}

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    const char* name = std::getenv("LMB_FUZZ_TARGET");
    target = name ? lmb::fuzz::findTarget(name) : nullptr;
    if (!target) {
        std::fprintf(stderr, "set LMB_FUZZ_TARGET to one of:");
        for (const auto& t : lmb::fuzz::targets())
            std::fprintf(stderr, " %s", t.name);
        std::fprintf(stderr, "\n");
        std::exit(2);
    }
    lmb::fuzz::prepare();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    target->run(data, size);
    return 0;
}
