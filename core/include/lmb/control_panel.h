#pragma once

// Playback of media layers (`box.controlPanel`): play/pause, seeking, frame
// stepping, speed, volume, repeat and playback time ranges. All media layers
// share one timeline: a layer starts `delay` seconds after the timeline start,
// and the total duration is the largest delay + media duration.
//
// The core has no event loop: while playing, the adapter calls box.tick()
// from a timer (it starts one on onTickRequest and stops when
// box.needsTick() is false).
//
// The built-in panel is drawn by the core into render() output at
// the bottom of the view while the box holds media. It fades in on mouse
// movement and out after `autoHideDelay` seconds without movement while
// playing. Everything it does is also available through this API, so a host
// can switch it off and build its own.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "lmb/control_panel_view.h"
#include "lmb/image.h"
#include "lmb/types.h"
#include "lmb/export.h"
#include "lmb/property.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }
class Layer;

// The enhanced still of a paused video frame, for the host's own models (an ML denoiser,
// super resolution, ...): box.onBeforeStillEnhance fires before the built-in enhancement
// starts (cancel it: the host makes the still and hands it over with
// controlPanel.provideStill), box.onStillEnhance after it with both pictures. Images are
// valid during the event only (copy what a worker thread needs).
// The steps that make a paused frame's picture: the still job's (Merge .. MotionDeblur) and
// the layer's adjustment filters on top (Deblock .. Tone). Bits of StillEnhanceEvent::steps.
enum class EnhanceStep : std::uint8_t {
    Merge,             // neighbor frames aligned and merged (less noise)
    RepairBlocks,      // broken blocks replaced from neighbors (needs Merge)
    Deblur,            // adjustments.deblur
    MotionDeblur,      // adjustments.motionDeblur
    Deblock,           // the layer's filters on the still: adjustments.deblock
    Dering,
    Deband,
    DenoiseSpatial,    // denoiseLuma/ChromaSpatial
    DenoiseTemporal,   // denoiseLuma/ChromaTemporal
    AntiFlicker,
    ShadowsHighlights,
    Sharpen,
    Grain,
    Tone,              // brightness, contrast, gamma, saturation, hue, threshold
    Count
};
constexpr std::uint32_t enhanceStepBit(EnhanceStep s) { return std::uint32_t{1} << static_cast<unsigned>(s); }

struct StillEnhanceEvent {
    std::uint64_t id = 0;          // for controlPanel.provideStill / provideStillInput
    Layer* layer = nullptr;
    double time = 0.0;             // the frame's media time (seconds)
    const Image* source = nullptr; // the shown frame as decoded: full resolution, before the layer's adjustments
    Rect visibleRegion;            // the part of the frame the view shows (frame pixels; the whole frame when unknown)
    Image* result = nullptr;       // onStillEnhance: the built-in still (may be changed in place); null in onBeforeStillEnhance
    // The steps that run for this frame. onBeforeStillEnhance: cancel single ones (a filter
    // left out applies to this frame only); cancelAll() (or the Cancelable) leaves out all of
    // them, and the host makes the still (provideStill). onStillEnhance: what ran / runs.
    std::uint32_t steps = 0;
    bool runs(EnhanceStep s) const { return (steps & enhanceStepBit(s)) != 0; }
    void cancel(EnhanceStep s) { steps &= ~enhanceStepBit(s); }
    void cancelAll() { steps = 0; allCanceled = true; }
    bool allCanceled = false;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// A playback time range on the timeline (seconds). A missing start means the
// timeline start, a missing end the timeline end.
struct TimeRange {
    std::optional<double> start;
    std::optional<double> end;
};

class LMB_API ControlPanel {
public:
    ControlPanel(const ControlPanel&) = delete;
    ControlPanel& operator=(const ControlPanel&) = delete;

    // ---- playback ----
    void play();        // plays (also when already playing); restarts at the start when at the end
    void pause();       // pauses (also when already paused)
    void togglePlay();
    void stop();        // pauses and goes back to the start (of the first time range)
    void nextFrame();   // pauses, then shows the next frame of any media layer
    void prevFrame();   // pauses, then shows the previous frame
    bool isPlaying() const;

    double duration() const;           // seconds: max(delay + media duration) over the media layers
    Property<double> currentTime;      // seconds; setting it seeks (clamped to 0 .. duration)
    Property<double> volume;           // 0 .. 100 (percent), default 100
    Property<bool> muted;              // default false
    Property<double> speed;            // 0.1 .. 5.0, default 1.0
    Property<bool> repeat;             // loop at the end (of the last time range), default false
    Property<bool> autoPlay;           // start playing when media is loaded, default false

    // ---- better still frames while paused ----
    // While paused (also after frame steps), the shown video frame is replaced
    // by one merged from its aligned neighbor frames: less noise and fewer
    // compression artifacts. It runs in the background on the CPU (own decoder,
    // never the GPU) shortly after the frame stopped changing; where neighbors
    // don't fit (scene cut, fast motion) the original pixels stay. Layer::image()
    // is then the enhanced frame (isStillEnhanced()); onStillEnhanced reports it.
    Property<bool> stillEnhancement;   // default true; false also restores the original frames
    // Neighbor frames on each side, 1 .. 8; 0 (default): automatic -- 3, up to 8 for
    // noisy footage, fewer for very large frames (memory)
    Property<int> stillEnhancementRadius;
    // An enhanced still is waiting or being made right now (onStillEnhancingChange).
    bool isStillEnhancing() const;
    // The host's own still (StillEnhanceEvent::id), from any thread, any time later: it
    // replaces the shown frame (before the layer's adjustments, like the built-in still)
    // while that frame is still shown (else it is dropped). After onStillEnhance it
    // replaces the built-in result. Same size as the source. false: unknown id / wrong size.
    bool provideStill(std::uint64_t id, Image still);
    // After onBeforeStillEnhance was cancelled: the built-in enhancement runs after all,
    // with this picture in place of the shown frame (the host's model in between; the
    // neighbor frames stay as decoded). Then onStillEnhance as usual.
    bool provideStillInput(std::uint64_t id, Image input);

    // ---- playback time ranges ----
    // Played one after the other in the order of the list (they may overlap).
    // With repeat, the first range follows the last one.
    Property<bool> timeRangesEnabled;  // default true; false: the whole timeline plays
    std::size_t addTimeRange(std::optional<double> start, std::optional<double> end); // returns its index
    bool removeTimeRange(std::size_t index);
    void clearTimeRanges();
    std::size_t timeRangeCount() const;
    TimeRange timeRange(std::size_t index) const;        // throws std::out_of_range
    void setTimeRange(std::size_t index, TimeRange range); // throws std::out_of_range
    // The selected range (-1: none): what the panel's buttons and the hotkeys act on,
    // highlighted on the timeline. Setting it doesn't seek. onTimeRangeSelect.
    Property<int> selectedTimeRange;
    // Play (and with repeat: loop) only the selected range; default false.
    Property<bool> playSelectedTimeRangeOnly;
    // A new range from the current time to the end, selected (time ranges are switched on).
    std::size_t markTimeRangeStart();
    // The selected range ends at the current time (it starts there when that is earlier);
    // without a selection a new range from the start up to here. Returns its index.
    std::size_t markTimeRangeEnd();
    // Selects the next / previous range by start time (wrapping) and jumps to its start.
    bool selectNextTimeRange();
    bool selectPrevTimeRange();
    bool removeSelectedTimeRange();
    void setTimeRangeStart(std::size_t index, std::optional<double> start);
    void setTimeRangeEnd(std::size_t index, std::optional<double> end);

    // ---- the built-in panel ----
    Property<bool> enabled;            // default true; false: no built-in panel
    Property<double> opacity;          // 0 .. 1, default 1
    Property<bool> autoHide;           // fade out while playing when the mouse rests, default true
    Property<double> autoHideDelay;    // seconds without mouse movement, default 2.0 (>= 0)
    bool isShown() const;              // visible or fading in

    // ---- the panel itself (lmb/control_panel_view.h) ----
    // A panel of your own, drawn and driven by the core instead of the built-in
    // one (nullptr: the built-in one again). The box keeps a reference; attach()
    // / detach() tell the panel. The settings above (enabled, opacity, autoHide,
    // allow*) belong to the built-in panel; a custom one may read them.
    void setImplementation(std::shared_ptr<IControlPanel> panel);
    std::shared_ptr<IControlPanel> implementation() const; // the custom one, nullptr for the built-in
    IControlPanel& current() const;                         // the one in use

    // What the built-in controls offer (panel buttons, later hotkeys). Like
    // zoomLocked, these never restrict the API. A disabled option's button
    // is not shown. All default to true.
    Property<bool> allowSeek;          // click/drag/wheel on the timeline (it still shows the progress)
    Property<bool> allowFrameStep;     // frame back / forward buttons
    Property<bool> allowSpeedChange;   // speed button
    Property<bool> allowVolumeChange;  // mute button and volume slider
    Property<bool> allowRepeatChange;  // repeat button
    Property<bool> allowTimeRangeEdit; // time range toggle and dragging range edges
    // A small picture of the frame under the pointer above the timeline (videos are
    // decoded for it in the background, never on the GPU). Default true.
    Property<bool> hoverPreview;
    Property<double> hoverPreviewWidth; // logical pixels, 48 .. 480, default 160
    // Videos: the exact frame (slower with long keyframe distances) instead of the
    // keyframe at or before the time (fast). Default false. A loading indicator shows
    // while the picture is older than the pointer position.
    Property<bool> hoverPreviewExact;
    bool hasAudio() const;             // a media layer has sound (else no mute/volume in the panel)

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit ControlPanel(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
