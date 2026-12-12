#pragma once

// The fuzz targets (fuzz_targets.cpp), shared by lmb_fuzz (libFuzzer) and lmb_fuzz_replay.

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string_view>

namespace lmb::fuzz {

struct Target {
    const char* name;
    void (*run)(const std::uint8_t* data, std::size_t size);
    std::initializer_list<const char*> seeds; // folders below tests/data that seed this target
};

std::span<const Target> targets();
const Target* findTarget(std::string_view name);
// Once before the first input: no Ghostscript, no FFmpeg.
void prepare();

} // namespace lmb::fuzz
