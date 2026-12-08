#pragma once

// Runs a media test once per FFmpeg backend that is available here: the
// libraries and the ffmpeg/ffprobe programs, each forced in turn.

#include <cstdio>

#include "media/media_decoder.h"

template <class F>
void forEachMediaBackend(F f) {
    using lmb::detail::MediaBackend;
    for (MediaBackend b : {MediaBackend::Library, MediaBackend::Process}) {
        const char* name = b == MediaBackend::Library ? "libraries" : "programs";
        lmb::detail::setMediaBackendForTests(b);
        if (lmb::detail::mediaBackend() != b) {
            std::printf("    (FFmpeg %s not found: skipped)\n", name);
            continue;
        }
        f(name);
    }
    lmb::detail::setMediaBackendForTests(std::nullopt);
}
