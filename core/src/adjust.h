#pragma once

// Pixel work of the layer adjustments (lmb/adjustments.h).

#include "lmb/adjustments.h"
#include "deep_image.h"
#include "lmb/image.h"

#include <cstdint>
#include <vector>

namespace lmb::detail {

// Clamps every value to its range (hue wrapped to -180 .. 180, NaN -> default).
AdjustmentSettings clampAdjustments(AdjustmentSettings s);

// What the temporal filters keep from one frame to the next.
struct TemporalState {
    Size size;
    std::vector<std::uint16_t> planes[3]; // Y, Cb, Cr after the denoiser (x16)
    std::vector<std::uint16_t> scratch[3]; // the horizontal pass (kept only to reuse the memory)
    bool hasPlanes = false;
    double meanLuma = -1.0;                // anti-flicker: the smoothed mean (0 .. 255), < 0: none
    void reset() {
        hasPlanes = false;
        meanLuma = -1.0;
    }
};

// dst = src adjusted (premultiplied BGRA in and out; dst reuses its storage
// when the size matches). Runs on the render pool for large images. The
// grain is a pure function of (seed, x, y): the same frame gets the same grain.
// `prev` is the state after the previous frame (nullptr or reset: none, the
// temporal filters start here), `next` receives this frame's.
// `gridX/gridY`: where the codec's block grid starts (0 unless the image was
// turned, see blockGridOf); `gridSize`: 8, or 4 on a half-size level (smaller: no deblocking).
// `deep` (optional, same size): the 16-bit copy of src; the steps that need the
// precision (usesDeep) then run on it before it is dithered to 8 bits.
void applyAdjustments(const Image& src, Image& dst, const AdjustmentSettings& s, std::uint32_t seed = 0,
                      const TemporalState* prev = nullptr, TemporalState* next = nullptr, int gridX = 0, int gridY = 0, int gridSize = 8,
                      const DeepImage* deep = nullptr);
// The same in place.
void applyAdjustments(Image& img, const AdjustmentSettings& s, std::uint32_t seed = 0, const TemporalState* prev = nullptr,
                      TemporalState* next = nullptr, int gridX = 0, int gridY = 0, int gridSize = 8, const DeepImage* deep = nullptr);

// The settings change tones a 16-bit source keeps better (denoise, anti-flicker,
// shadows/highlights, brightness/contrast/gamma).
bool usesDeep(const AdjustmentSettings& s);

// How far (in pixels of an image of `size`) a changed pixel changes the adjusted image:
// 0 for per-pixel steps, -1 when unbounded (denoising runs along whole rows, temporal and
// still-only steps). box.partialRendering.
double adjustmentSpread(const AdjustmentSettings& s, Size size);

// The adjusted `region` of the frame `src` (out: region-sized), the same pixels as adjusting
// the whole frame and cutting the region out: the adjustments' reach around it is adjusted
// too, the grain/dither and the block grid keep the frame's coordinates, the automatic
// local-tone area the frame's size. Only for steps with a bounded reach and no temporal
// state (adjustmentSpread >= 0; out stays empty otherwise).
void applyAdjustmentsRegion(const Image& src, Rect region, Image& out, const AdjustmentSettings& s, std::uint32_t seed, int gridX = 0, int gridY = 0,
                            const DeepImage* deep = nullptr);

// The block grid's offsets after `quarterTurns` of an image of the (unturned) size.
void blockGridOf(Size unturned, int quarterTurns, int& gridX, int& gridY, int gridSize = 8);

// The w x h part of `src` magnified by `factor` whose pixel (0, 0) starts at
// image point (ox, oy): bicubic (Catmull-Rom), clamped per channel to the 2x2
// nearest source pixels (sharp edges without halos).
void upscaleBicubic(const Image& src, double factor, double ox, double oy, int w, int h, Image& dst);

// Turned clockwise by 90 * quarterTurns degrees (dst reuses its storage).
void rotateImage(const Image& src, Image& dst, int quarterTurns);

} // namespace lmb::detail
