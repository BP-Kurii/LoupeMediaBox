#pragma once

// A better still frame from its neighbors (multi-frame denoising): every
// neighbor frame is aligned to the reference frame (tile-wise motion,
// coarse-to-fine on a luma pyramid, sub-pixel) and the frames are merged with
// per-pixel robust weights. Noise and compression artifacts differ from frame
// to frame and average out; where a neighbor doesn't fit (scene cut,
// occlusion, fast motion) it gets no weight and the reference stays.
// Pure image processing on its own threads (it runs in the background while
// the main thread renders).

#include <atomic>
#include <cstddef>
#include <vector>

#include "deep_image.h"
#include "lmb/image.h"

namespace lmb::detail {

struct StillEnhanceStats {
    double noiseSigma = 0;      // estimated noise (luma levels)
    int neighborsUsed = 0;      // neighbors that contributed somewhere
    double weightShare = 0;     // mean neighbor weight per pixel / neighbor count (0..1)
    int blocksRepaired = 0;     // 16x16 tiles replaced from the neighbors (repairBlocks)
};

// Per motion tile: how far the content moves per frame interval (pixels),
// from the matches with the neighbor frames; confidence 0 where none fit.
struct MotionField {
    int tile = 16;
    int tilesX = 0, tilesY = 0;
    std::vector<float> vx, vy, confidence;
    bool empty() const { return tilesX == 0; }
};

// `frames` must have the same size (in time order); frames[center] is the reference. Returns
// a null image when stopped or the input is invalid. The result has 256 bytes
// of trailing padding (like decoded video frames, so their buffers mix).
struct StillEnhanceOptions {
    MotionField* field = nullptr; // receives the motion of the reference frame
    // Broken blocks (transmission errors): a tile that differs strongly from both
    // direct neighbors while they agree with each other is replaced by their mean,
    // moved with the motion of the tiles around it.
    bool repairBlocks = false;
    DeepImage* deep = nullptr;    // receives the result in 16 bits too (the merge is finer than 8 bits)
};

Image enhanceStill(const std::vector<const Image*>& frames, std::size_t center, const std::atomic<bool>& stop,
                   StillEnhanceStats* stats = nullptr, const StillEnhanceOptions& options = {});

} // namespace lmb::detail
