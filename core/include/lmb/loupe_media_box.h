#pragma once

// LoupeMediaBox: the toolkit-neutral picture box, the entry point of the library.
//
// The box owns everything (layers, view, playback, markers, overlays, ...) and exposes it
// as sub-objects (`box.zoom`, `box.layers`, `box.controlPanel`, ...), Property<T> members and
// on* events. It has no window: an adapter (Qt, Win32, .NET, Python) forwards the viewport
// size, mouse and keyboard input to it, calls render() into its own buffer on
// onUpdateRequest and tick() while needsTick(). Without an adapter it renders into any BGRA
// buffer (renderToImage, save).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/control_panel.h"
#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/input.h"
#include "lmb/docks.h"
#include "lmb/document.h"
#include "lmb/editing.h"
#include "lmb/overlays.h"
#include "lmb/hotkeys.h"
#include "lmb/markers.h"
#include "lmb/minimap.h"
#include "lmb/sync.h"
#include "lmb/layer.h"
#include "lmb/property.h"
#include "lmb/save_options.h"
#include "lmb/signal.h"
#include "lmb/types.h"
#include "lmb/zoom.h"

namespace lmb {

class Painter;

namespace detail { struct BoxImpl; struct BoxAccess; struct BoxMembers; }

enum class TransparencyBackground : std::uint8_t { Checkerboard, SolidColor };

// What a double click on the image does (besides onDoubleClick). None: it counts as a
// second press; otherwise the action takes the click.
enum class DoubleClickAction : std::uint8_t { None, Fit, Fullscreen };

// A message the adapter shows on top of the view (e.g. a load error or
// "ffmpeg not found"). Adapters draw the text with the native font, so any
// Unicode text works. Layout used by all adapters: dark rounded boxes with
// white text, centered horizontally, stacked around the vertical center.
struct StatusMessage {
    std::string text;            // "<layer name>: <error>", or just the error if the name is empty or the file path
    const Layer* layer = nullptr;
    Reserved<16> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

// The FFmpeg version used for video/audio (e.g. "7.1 (libavformat 61)"), or
// "" when no supported FFmpeg was found (media layers then show "ffmpeg not found").
LMB_API std::string ffmpegVersion();

// Where the core draws: a BGRA8 premultiplied buffer owned by the adapter.
struct RenderTarget {
    std::uint8_t* data = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;   // bytes per row, >= width * 4
};

// The toolkit-neutral core of the widget. An adapter owns one, forwards input
// and resize events, repaints on onUpdateRequest and draws render() output.
// Use from one thread (the UI thread).
// What box.saveAnimation() writes: seconds on the timeline; frameRate 0 = automatic.
struct AnimationRange {
    double start = 0.0;
    double end = -1.0; // -1: the end
    double frameRate = 0.0;
    Reserved<16> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

class LMB_API LoupeMediaBox {
    // Declared first: the sub-objects below are bound to it.
    std::unique_ptr<detail::BoxImpl> d_;
    // The sub-objects, properties and events themselves. The box only holds references to
    // them, so its size stays the same when a later 1.x version adds members: a program built
    // against an older version keeps working with the newer library.
    std::unique_ptr<detail::BoxMembers> m_;
    friend struct detail::BoxAccess;

public:
    LoupeMediaBox();
    ~LoupeMediaBox();
    LoupeMediaBox(const LoupeMediaBox&) = delete;
    LoupeMediaBox& operator=(const LoupeMediaBox&) = delete;

    // ---- sub-objects -------------------------------------------------------
    Zoom& zoom;
    Layers& layers;
    ControlPanel& controlPanel;
    Markers& markers;
    Sync& sync;                 // what follows the synced boxes (see lmb/sync.h)
    Minimap& minimap;           // overview in a corner (see lmb/minimap.h)
    Hotkeys& hotkeys;           // keyboard shortcuts (see lmb/hotkeys.h)
    Docks& docks;               // host tool windows at the edges (see lmb/docks.h)
    Document& document;         // the canvas the layers are shown and saved on (see lmb/document.h)
    Editing& editing;           // hooks for editing hosts (see lmb/editing.h)
    Overlays& overlays;         // the host's shapes, texts and pictures over the image (see lmb/overlays.h)

    // ---- display -----------------------------------------------------------
    Property<Color>& backgroundColor;                         // outside the image, default #2b2b2b
    Property<TransparencyBackground>& transparencyBackground; // behind transparent pixels, default Checkerboard
    Property<Color>& transparencyColor;                       // for SolidColor, default white
    Property<Color>& checkerColor1;                           // default white
    Property<Color>& checkerColor2;                           // default #cccccc
    Property<int>& checkerSize;                               // square size in widget pixels, default 8
    Property<bool>& showMessages;                             // adapters draw messages(), default true

    // ---- fullscreen --------------------------------------------------------
    // The state lives in the core; the adapter shows the box fullscreen when
    // onFullscreenChange(true) fires and restores it on false.
    Property<bool>& fullscreen;                               // default false
    Property<bool>& allowFullscreen;                          // the built-in controls offer fullscreen (panel button), default true
    // The monitor for fullscreen: -1 (default) = the one the box is on; n = the
    // adapter's n-th monitor (Qt: QGuiApplication::screens(), Win32: the primary
    // monitor first, then the others; an invalid n means -1). A change while
    // fullscreen moves the box there (onFullscreenScreenChange).
    Property<int>& fullscreenScreen;
    void enterFullscreen();
    void exitFullscreen();
    void toggleFullscreen();

    // ---- minimap (lmb/minimap.h) ----------------------------------------------
    void showMinimap();   // minimap.visible = true
    void hideMinimap();
    void toggleMinimap();

    // ---- synchronized boxes (lmb/sync.h) ------------------------------------
    // Joins other's group (both groups merge). This box takes over other's
    // view, and other's markers (when other has none, this box's markers go
    // to the group). The boxes must live in the same thread; a box leaves its
    // group when it is destroyed.
    void syncWith(LoupeMediaBox& other);
    void unsync();                                     // leaves the group
    std::vector<LoupeMediaBox*> syncedBoxes() const;   // the others in the group
    bool isSynced() const;

    // ---- media -------------------------------------------------------------
    // Hardware video decoding (see HardwareDecoding), default Off. A change
    // switches the decoders of loaded videos too (at the current frame), so
    // turning it off frees the GPU memory right away.
    Property<HardwareDecoding>& hardwareDecoding;
    // The monitor's ICC profile: the view is converted from
    // document.colorProfile() into it. Null (default): an sRGB monitor. Only profiles
    // that canBeOutput(). A host setting (not saved in .lmb files).
    bool setDisplayProfile(const ColorProfile& profile, std::string* error = nullptr);
    const ColorProfile& displayProfile() const;
    Property<DoubleClickAction>& doubleClickAction; // default None
    // Fullscreen: the mouse cursor hides while it rests (controlPanel.autoHideDelay) and the
    // control panel is out of sight; any movement brings it back. Default true.
    Property<bool>& fullscreenHideCursor;
    // Fullscreen: Alt pressed and released alone fires onFullscreenMenuRequest (the adapters
    // show the host window's menu bar). Default true.
    Property<bool>& fullscreenMenuOnAlt;
    // When only edited pixels changed since the last frame (layer.unlockPixels, the mask, pasteRegion)
    // and nothing else (view, layers, settings), render() composes just their part of the view again
    // and draws the overlays over the kept rest; an overlay-only repaint (brush cursor) is a copy.
    // Default true; false: every frame is composed completely (the view-sized copy is not kept).
    Property<bool>& partialRendering;

    // ---- events ------------------------------------------------------------
    Signal<>& onUpdateRequest;                 // the adapter should repaint
    Signal<double>& onZoomChange;              // new factor
    Signal<double, double>& onPan;             // new offsetX, offsetY
    Signal<CursorShape>& onCursorChange;           // the adapter should show this cursor
    Signal<const PointerInfo&>& onMouseMove;      // widget and image position, inside the image
    Signal<Layer&>& onLayerAdd;                // a layer or group was added (any stack)
    Signal<Layer&>& onLayerRemove;             // fired right before the layer is destroyed
    Signal<Layer&>& onLayerReorder;            // moved within its stack (the new index)
    Signal<Layer&>& onLayerVisibilityChange;   // layer.visible changed
    Signal<Layer&>& onLayerStyleChange;        // opacity, blend mode or the layer style (effects) changed
    Signal<Layer&>& onLayerAdjustmentChange;   // layer.adjustments changed
    Signal<Layer&>& onLayerTransformChange;    // layer.transform changed (position, scale, angle, mirroring)
    Signal<Layer&, Rect>& onLayerPixelsChange;    // unlockPixels: the changed part (image pixels)
    // editing.enabled: the edit button in image coordinates (lmb/editing.h)
    Signal<const EditEvent&>& onEditPress;        // the edit button went down over the box
    Signal<const EditEvent&>& onEditMove;         // while pressed (also outside the widget)
    Signal<const EditEvent&>& onEditRelease;      // the edit button went up
    Signal<const EditEvent&>& onEditHover;        // moving without the edit button (brush previews)
    Signal<>& onEditLeave;                        // the pointer left the widget
    Signal<const EditEvent&>& onDoubleClick;      // any button (button = which); see doubleClickAction
    Signal<const KeyEvent&>& onEditKey;           // editing.textInput: a key went down (also repeats)
    Signal<const std::string&>& onEditText;       // editing.textInput: characters were typed (UTF-8)
    // Every frame, after box.overlays (widget device pixels; zoom.imageToWidget maps image points).
    Signal<Painter&>& onDrawOverlay;              // draw the host's own overlays on the frame
    Signal<Layer&>& onLayerRotationChange;     // layer.rotation changed (the content size may have too)
    Signal<Layer&>& onMediaLoaded;             // layer.load finished (image, animation, video, audio)
    Signal<Layer&, const std::string&>& onMediaError; // loading or decoding failed: the message

    // ---- cancelable events (fired before the action; cancel() stops it) ----
    // Zoom and pan change together (zoom-to-point moves the offset), so
    // canceling either one cancels the whole view change.
    Signal<double, Cancelable&>& onBeforeZoomChange;                // new factor
    Signal<double, double, Cancelable&>& onBeforePan;               // new offsetX, offsetY
    Signal<Layer&, Cancelable&>& onBeforeLayerRemove;               // (also for each layer of clear())
    Signal<Layer&, std::size_t, Cancelable&>& onBeforeLayerReorder;  // target index
    Signal<Layer&, bool, Cancelable&>& onBeforeLayerVisibilityChange; // new visibility
    Signal<Layer&, const std::string&, Cancelable&>& onBeforeMediaLoad; // path ("" when loading from memory)

    // ---- playback (controlPanel) ----
    Signal<>& onPlay;                          // playback started
    Signal<>& onPause;                         // playback paused
    Signal<double, double>& onTimeSkip;        // seek: from, to (seconds)
    Signal<int>& onFrameSkip;                  // +1 next frame, -1 previous frame
    Signal<double>& onTimeUpdate;              // current time while playing / after a change
    Signal<>& onMediaEnd;                      // playback reached the end and stopped
    Signal<>& onRepeat;                        // playback looped (repeat)
    Signal<double>& onDurationChange;          // seconds
    Signal<double>& onVolumeChange;            // 0 .. 100
    Signal<bool>& onMuteChange;                // controlPanel.muted
    Signal<double>& onSpeedChange;             // controlPanel.speed (0.1 .. 5)
    Signal<bool>& onRepeatChange;              // controlPanel.repeat
    Signal<std::size_t>& onTimeRangeEnter;     // index of the time range now playing
    Signal<std::size_t>& onTimeRangeLeave;     // index of the time range playback left
    Signal<>& onTimeRangesChange;              // ranges added, removed or changed
    Signal<int>& onTimeRangeSelect;            // controlPanel.selectedTimeRange (-1: none)
    Signal<>& onTickRequest;                   // the adapter should call tick() from a timer while needsTick()
    Signal<Cancelable&>& onBeforePlay;         // play() / the panel / a hotkey
    Signal<Cancelable&>& onBeforePause;        // pause() / the panel / a hotkey
    Signal<double, double, Cancelable&>& onBeforeTimeSkip; // from, to
    Signal<int, Cancelable&>& onBeforeFrameSkip;           // +1 / -1
    Signal<bool>& onFullscreenChange;                      // new state
    Signal<>& onFullscreenMenuRequest;                     // Alt tapped in fullscreen (fullscreenMenuOnAlt)
    Signal<bool, Cancelable&>& onBeforeFullscreenChange;   // new state
    Signal<int>& onFullscreenScreenChange;                 // fullscreenScreen changed (adapters move a fullscreen box)
    Signal<bool>& onControlPanelVisibilityChange;          // the built-in panel appeared / disappeared
    Signal<bool>& onMinimapVisibilityChange;               // minimap.visible changed
    Signal<HotkeyAction>& onHotkey;                        // a hotkey action ran
    Signal<DockSide>& onDockGeometryChange;                // adapters move the area's content to docks[side].geometry()
    Signal<DockSide, bool>& onDockVisibilityChange;        // an area appeared / disappeared
    Signal<DockSide, Cancelable&>& onBeforeDockShow;       // an area is about to appear
    Signal<Layer&>& onStillEnhanced;                       // a paused video frame was replaced by its enhanced still
    Signal<StillEnhanceEvent&, Cancelable&>& onBeforeStillEnhance; // the enhanced still is about to be made: id, layer, the frame, the visible part
    Signal<StillEnhanceEvent&>& onStillEnhance;            // the built-in still is made: the frame and the result (changeable), before it is shown
    Signal<Size>& onDocumentSizeChange;                    // box.document's size (set by the first layer, the API or turn())
    Signal<bool>& onStillEnhancingChange;                  // true: enhanced stills are being made (a busy indicator), false: done
    Signal<HotkeyAction, Cancelable&>& onBeforeHotkey;     // a hotkey action is about to run
    Signal<Marker&>& onMarkerAdd;                          // a marker was added (click or API)
    Signal<Marker&>& onMarkerRemove;                       // fired right before the marker is destroyed
    Signal<Marker&>& onMarkerMove;                         // a marker was dragged or moved
    Signal<double, double, Cancelable&>& onBeforeMarkerAdd;          // image x, y
    Signal<Marker&, Cancelable&>& onBeforeMarkerRemove;    // (right click, removeNear, API)
    Signal<Marker&, double, double, Cancelable&>& onBeforeMarkerMove; // new x, y

    // ---- adapter interface -------------------------------------------------
    void setViewportSize(Size size);
    Size viewportSize() const;
    // Physical pixels per logical pixel (HiDPI); scales the built-in panel. Default 1.
    void setDevicePixelRatio(double ratio);
    double devicePixelRatio() const;
    // Size of the composed image (the union of all layers).
    Size contentSize() const;

    // Return true when the core used the event (the adapter then accepts it).
    bool processMousePress(const MouseEvent& e);
    bool processMouseMove(const MouseEvent& e);
    bool processMouseRelease(const MouseEvent& e);
    // The second press of a double click (adapters call it instead of processMousePress
    // for that press): onDoubleClick, then doubleClickAction or a normal press.
    bool processMouseDoubleClick(const MouseEvent& e);
    bool processWheel(const WheelEvent& e);
    void processMouseLeave();
    // The pointer / keyboard focus is in the content of a dock area (a native child
    // widget: the box gets no mouse events there). Keeps an AutoReveal area open.
    void processDockHover(DockSide side, bool inside);
    void processDockFocus(DockSide side, bool inside);
    // Keyboard (the adapter forwards keys while the widget has the focus).
    // Tab / Shift+Tab move through the built-in panel's controls; when the
    // core returns false for them, the adapter moves the focus to the next
    // widget as usual.
    bool processKeyPress(const KeyEvent& e);
    bool processKeyRelease(const KeyEvent& e);
    bool wantsKey(const KeyEvent& e) const;   // processKeyPress would use it (Win32 WM_GETDLGCODE)
    // Typed text (UTF-8, from the toolkit's text input, IME included; no control characters):
    // onEditText while editing.textInput is on. true: used.
    bool processTextInput(const std::string& text);
    void processFocusIn(FocusReason reason);
    void processFocusOut();

    CursorShape cursor() const;

    // Advances playback to the current time (call from a timer while needsTick()).
    void tick();
    bool needsTick() const;
    // For overlays and custom panels (IControlPanel): asks the adapter to repaint
    // (onUpdateRequest) / to start ticking (onTickRequest).
    void requestUpdate();
    void requestTick();

    // Messages to draw on top of the view (empty when showMessages is false):
    // one per visible layer with a load error, bottom layer first.
    std::vector<StatusMessage> messages() const;

    // Draws the current view into `target` (any size; normally the viewport).
    void render(const RenderTarget& target) const;
    Image renderToImage() const;   // viewport-sized

    // ---- output ------------------------------------------------------------
    // All visible layers composed at 100 %, without background; withAdjustments
    // = false leaves out layer.adjustments (the rotation stays).
    Image composite(bool withAdjustments = true) const;
    // One layer or group composed at 100 % (also used by Layer::composite()).
    Image compositeOf(const Layer& layer, bool withAdjustments = true) const;
    bool save(const std::string& path, const ISaveOptions& options, std::string* error = nullptr) const;
    // The composed document over the timeline as an animation (GIF, WebP, APNG: the options'
    // animationWriter): from range.start to
    // range.end (-1: the end), a frame at every change of an animation layer and per video
    // frame (at most 50 per second, GIF's 1/100 s delays), or range.frameRate frames per
    // second. Video frames come from an own decoder (never the GPU); the box's playback
    // state isn't touched. Media frames get the layer's rotation, adjustments (temporal ones
    // along the frames; options.withAdjustments) and color conversion; GIF frames are sRGB,
    // WebP/PNG carry the document's profile and EXIF. Without media: one frame.
    bool saveAnimation(const std::string& path, const ISaveOptions& options, const AnimationRange& range = {},
                       std::string* error = nullptr) const;
    // The format from the extension (.gif, .webp, .png) with default settings.
    bool saveAnimation(const std::string& path, const AnimationRange& range = {}, std::string* error = nullptr) const;
    // Format from the file extension (ISaveOptions::forPath) with default settings.
    bool save(const std::string& path, std::string* error = nullptr) const;

private:
    // Room for the references of members added in later 1.x versions (each takes one slot).
    [[maybe_unused]] void* reserved_[64] = {};
};

} // namespace lmb
