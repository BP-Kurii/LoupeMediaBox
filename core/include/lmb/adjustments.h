#pragma once

// Image adjustments of a layer (`layer.adjustments.*`): brightness,
// contrast, gamma, saturation, hue, sharpening, film grain and a brightness
// threshold (the rotation is layer.rotation). They are
// non-destructive: layer.image() stays the decoded/loaded pixels; the view,
// the minimap, composite() and box.save() show the adjusted result. Video
// frames are adjusted as they come (after the enhanced still).
// Groups ignore them for now.
//
// Order: deblocking (the 8x8 grid of the codec's blocks), deringing (ripples
// next to hard edges), debanding (steps in smooth gradients), denoising (spatial/temporal, luma/chroma, like hqdn3d), anti-flicker
// (the frame's mean brightness follows a smoothed mean), shadows/highlights
// (local tone: dark areas lifted, bright ones held back), sharpening (unsharp
// mask on the luma), contrast and brightness,
// gamma (per channel), saturation and hue (in YCbCr, BT.601), film grain,
// then the threshold (black/white by luma).

#include "lmb/export.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

class Layer;

struct AdjustmentSettings {
    double brightness = 0.0;      // -1 .. 1, added (0.2 = +51 of 255)
    double contrast = 1.0;        // 0 .. 4, around the middle gray (0: all gray)
    double gamma = 1.0;           // 0.1 .. 10, out = in^(1/gamma): > 1 brightens the shadows
    double saturation = 1.0;      // 0 .. 4 (0: gray)
    double hue = 0.0;             // degrees, -180 < hue <= 180 (wraps)
    double sharpen = 0.0;         // 0 .. 5: amount of the unsharp mask (0: off, 1: the detail doubled)
    double sharpenRadius = 1.0;   // 0.3 .. 10: sigma of its Gaussian in image pixels
    double grainVariance = 0.0;   // 0 .. 1000: variance of the film grain in 8-bit levels² (0: off; 25 = sd 5)
    double deblock = 0.0;         // 0 .. 1: smooths the edges of 8x8 compression blocks in flat areas (0: off)
    double dering = 0.0;          // 0 .. 1: smooths the ripples ("mosquito noise") next to hard edges, the edges stay (0: off)
    double deband = 0.0;          // 0 .. 1: smooths the steps of banded gradients, with a fine dither (0: off)
    // Denoising strengths 0 .. 254 (0: off; hqdn3d's usual values: 4, 6, 3, 4.5).
    // The temporal ones use the previous frames of a playing video; they start
    // again after a seek and do nothing for still images.
    double denoiseLumaSpatial = 0.0;
    double denoiseLumaTemporal = 0.0;
    double denoiseChromaSpatial = 0.0;
    double denoiseChromaTemporal = 0.0;
    double antiFlicker = 0.0;     // 0 .. 100: frames the mean brightness is smoothed over (0: off; scene cuts start again)
    // Local tone: an edge-preserving smoothed brightness (guided filter) decides how much
    // a pixel is lifted or held back; detail and colors stay (the pixel is scaled).
    double shadows = 0.0;         // 0 .. 1: lift dark areas (0: off)
    double highlights = 0.0;      // 0 .. 1: hold back bright areas (0: off)
    double shadowRadius = 0.0;    // 0 .. 1000: size of the "area" in image pixels (0: automatic, 2 % of the image)
    // Deblurring, only on the enhanced still of a paused video (needs
    // controlPanel.stillEnhancement; it takes about a second per 1080p frame):
    double deblur = 0.0;              // 0 .. 1: spatial (Gaussian) blur removal (0: off)
    double deblurRadius = 1.5;        // 0.3 .. 10: sigma of that blur in image pixels
    double motionDeblur = 0.0;        // 0 .. 1: motion blur removal along the motion measured from the neighbor frames
    double motionDeblurShutter = 0.5; // 0.05 .. 1: the part of the frame interval the shutter was open (0.5 = 180°)
    // Also only on the enhanced still: 16x16 blocks broken by transmission errors
    // (differing from the frames before and after, which agree) are replaced from them.
    bool repairBlocks = false;
    bool threshold = false;       // black/white: luma >= thresholdLevel becomes white
    double thresholdLevel = 0.5;  // 0 .. 1

    bool operator==(const AdjustmentSettings&) const = default;
    // Nothing changes the shown pixels (the threshold counts as a change; the
    // deblurring and block repair belong to the enhanced still and don't count here).
    bool isIdentity() const;
    bool isTemporal() const { return denoiseLumaTemporal > 0 || denoiseChromaTemporal > 0 || antiFlicker > 0; }
    Reserved<128> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

class LMB_API Adjustments {
public:
    Adjustments(const Adjustments&) = delete;
    Adjustments& operator=(const Adjustments&) = delete;

    Property<bool> enabled;          // default true; false shows the unadjusted image (values stay)
    Property<double> brightness;
    Property<double> contrast;
    Property<double> gamma;
    Property<double> saturation;
    Property<double> hue;
    Property<double> sharpen;
    Property<double> sharpenRadius;
    Property<double> grainVariance;
    Property<double> deblock;
    Property<double> dering;
    Property<double> deband;
    Property<double> denoiseLumaSpatial;
    Property<double> denoiseLumaTemporal;
    Property<double> denoiseChromaSpatial;
    Property<double> denoiseChromaTemporal;
    Property<double> antiFlicker;
    Property<double> shadows;
    Property<double> highlights;
    Property<double> shadowRadius;
    Property<double> deblur;
    Property<double> deblurRadius;
    Property<double> motionDeblur;
    Property<double> motionDeblurShutter;
    Property<bool> repairBlocks;
    Property<bool> threshold;
    Property<double> thresholdLevel;

    AdjustmentSettings settings() const;
    void setSettings(const AdjustmentSettings& s); // clamped like the properties; one change event
    void reset();                                  // all values back to their defaults
    // Enabled and not the identity: the shown pixels differ from layer.image().
    bool isActive() const;

private:
    friend class Layer;
    explicit Adjustments(Layer& layer);
    Layer& layer_;
};

} // namespace lmb
