#pragma once

// BoxImpl: all state of a LoupeMediaBox (view, layers, playback, panel, markers, docks,
// sync, caches). The public sub-objects and properties are thin views onto it.
// LayerAccess gives the box's internals access to a Layer's private parts (mipmaps,
// masks, rasters for the current zoom, adjusted pictures, styles).

#include <mutex>
#include <atomic>

#include <array>
#include <functional>
#include <unordered_map>
#include <cstdint>
#include <memory>
#include <vector>

#include "lmb/control_panel_view.h"
#include "lmb/loupe_media_box.h"

namespace lmb::detail {

class AudioEngine;
class AudioStream;
class MediaSource;
namespace panel { class PanelView; }
class HoverPreview;

// Internal access to a box's state (tests, adapters inside the core).
struct BoxAccess {
    static BoxImpl& impl(LoupeMediaBox& box) { return *box.d_; }
};

// Internal access to Layer data for the renderer.
// Tests: every still job works `ms` before its first stop check (like a slow decode step).
void setStillJobLagForTests(int ms);

// A point of a w x h area after `turns` clockwise quarter turns of that area (layer.cpp).
PointF turnPoint(PointF p, Size s, int turns);

// 2x2 box reduction (premultiplied; odd sizes reuse the last row/column), layer.cpp.
Image halveImage(const Image& src);

class ColorTransform;
struct RenderParams;
struct RenderProgram;
struct TemporalState;

struct StyleCache;
struct StyleInput;

struct LayerAccess {
    // Level 0 = the image itself, level n = downscaled by 2^n (clamped to the smallest level).
    // `view`: for the view (its level owns the temporal filters' state).
    static const Image& mipmap(const Layer& layer, int level, bool view = false);
    // The layer's image turned by layer.rotation, without the adjustments (saving).
    static void unadjusted(const Layer& layer, Image& out);
    // The view's adjusted image: zoomed in on a large frame with local adjustments only the
    // part the view needs (`setViewWanted`, image pixels) is adjusted, the same pixels as the
    // whole frame's; else displayImage().
    static void setViewWanted(const Layer& layer, Rect wanted);
    static const Image& viewDisplay(const Layer& layer);
    static void setRegionAdjustForTests(bool on); // false: always the whole frame (the reference)
    // the worker's sharper raster (EPS/PDF zoomed in, slow SVG): still coming / just arrived
    static bool rasterPending(const Layer& layer);
    static bool rasterArrived(const Layer& layer);
    static void setVectorRenderMsForTests(const Layer& layer, double ms); // > 40: SVG rasters on the worker
    // A media frame shown the way the layer shows its own image: turned, adjusted (when
    // `withAdjustments`; `prev`/`next` carry the temporal filters' state, `seed` the grain)
    // and in the document's colors. box.saveAnimation.
    static void processFrame(const Layer& layer, const Image& frame, Image& out, bool withAdjustments, std::uint32_t seed,
                             const TemporalState* prev, TemporalState* next);
    // Counts the changes of what processFrame does (settings, colors, content); a cache key.
    static std::uint64_t adjustStamp(const Layer& layer) { return layer.adjustedDirty_.stamp; }
    // The level the view samples (owns the temporal filters' state).
    static void setViewLevel(const Layer& layer, int level);
    // Tests: the adjusted picture (whole, or the view's part) is current without making it again.
    static bool adjustedCurrent(const Layer& layer) {
        return !layer.adjustedDirty_ || layer.viewAdjustedStamp_ == layer.adjustedDirty_.stamp;
    }
    // The active mask (pixel x vector, inverted if set) at content size and
    // mipmap level, or nullptr when the layer has none / it is disabled.
    static const Image* mask(const Layer& layer, Size content, int level);
    // Vector layers (SVG): the document rendered at `factor` for the
    // visible part of the view (plus a margin, cached), with the image
    // coordinates of its pixel (0, 0). nullptr for raster layers or at 100 %.
    // Media layers: shows the frame for the layer's own time t; true when image() changed.
    static bool showMediaFrame(Layer& layer, double t);
    static double delay(const Layer& layer);
    // Next/previous frame start (layer time) relative to t, < 0 if none.
    static double nextFrameTime(const Layer& layer, double t);
    static double prevFrameTime(const Layer& layer, double t);
    static bool mediaPending(const Layer& layer);
    static std::shared_ptr<AudioStream> audio(const Layer& layer);
    static MediaSource* media(const Layer& layer); // tests
    static std::uint64_t renderVersion(const Layer& layer);
    // the layer's style effects (null: none active), computed for its current pixels and cached
    // `zoom`: what one layer pixel is on the screen; vector layers draw sharper effects above 1
    static const StyleCache* style(const Layer& layer, double zoom = 1.0);
    static constexpr int kMaxStyleScale = 16;
    static constexpr double kStylePixelBudget = 6.0e6; // shape pixels for a sharper vector style
    // a group's effects, from its children composed (`merge`, at document size); `contentKey`
    // changes whenever that picture would
    static const StyleCache* groupStyle(const Layer& group, std::uint64_t contentKey, const std::function<Image()>& merge);
    static const StyleCache* computeStyle(const Layer& layer, std::uint64_t key, const Image& shape, double pixelScale);
    static std::uint64_t contentVersion(const Layer& layer); // renderVersion without the view's bumps
    static StyleInput styleInput(const Layer& layer, const Image& shape, double pixelScale);
    static const StyleCache* updateStyle(const Layer& layer, std::uint64_t key, std::uint64_t rest, std::uint64_t version, int scale);
    static const Image& styleLevel(const Layer& layer, std::size_t index, int level); // mipmap `level` of effect `index`
    static long mediaFrame(const Layer& layer);              // the shown frame's serial
    static void setSource(Layer& layer, std::string source); // .lmb fallback: keeps the missing path
    static FillRule vectorRule(const Layer& layer) { return layer.vectorRule_; }
    // the enhanced still replaces the shown frame (`deep`: its 16-bit version, optional)
    static void setStillFrame(Layer& layer, Image enhanced, std::shared_ptr<const DeepImage> deep = nullptr);
    static void restoreStillFrame(Layer& layer);             // back to the decoded frame
    // StillEnhanceEvent: the layer's active filter steps, and the ones to leave out for its shown frame
    static std::uint32_t filterSteps(const Layer& layer);
    static void skipFilters(Layer& layer, std::uint32_t steps);
    static void updateDeepRequest(Layer& layer);             // tells its media source whether 16-bit frames are wanted
    // while playing, a video is decoded at the view's level (no full-size conversion zoomed
    // out); paused or zoomed in at full size (the shown frame decoded again)
    static void updateFrameLevel(Layer& layer, bool playing);
    static int frameLevel(const Layer& layer);
    static double volume(const Layer& layer);
    static const Image* vectorRaster(const Layer& layer, double factor, double offsetX, double offsetY, Size viewport,
                                     double& originX, double& originY);
    // Image layers above 100 % with zoom.enhancedUpscaling: the visible part upscaled
    // (bicubic, clamped to the nearest source pixels: no halos), cached like vectorRaster.
    static const Image* upscaledRaster(const Layer& layer, double factor, double offsetX, double offsetY, Size viewport,
                                       double& originX, double& originY);
    static void colorChanged(Layer& layer); // the document's profile changed: converted again (and the children)
    // Image layers below 100 % with zoom.downscaleFilter Trilinear/Lanczos: the visible part at
    // the zoom factor (cached like upscaledRaster).
    static const Image* downscaledRaster(const Layer& layer, DownscaleFilter filter, double factor, double offsetX, double offsetY,
                                         Size viewport, double& originX, double& originY);
    static const DeepImage* deep(const Layer& layer); // the 16-bit copy (tests)
    // Above 100 % for a layer with a vector mask: the effective mask (pixel x vector, inverted)
    // of the visible part at the zoom factor, the vector part rasterized there (sharp edges), the
    // pixel mask sampled nearest or bilinear like the view; nullptr when not needed.
    static const Image* maskRaster(const Layer& layer, Size content, double factor, double offsetX, double offsetY, Size viewport,
                                   bool nearest, double& originX, double& originY);
};


// All state of one LoupeMediaBox. The public sub-objects (Zoom, Layers,
// properties) are thin views onto this.
struct BoxImpl {
    explicit BoxImpl(LoupeMediaBox& b); // in box_impl.cpp, where AudioEngine is complete

    LoupeMediaBox& box;

    // ---- view ----
    Size viewport;
    double factor = 1.0;
    double offsetX = 0.0;
    double offsetY = 0.0;

    double minFactor = 0.01;
    double maxFactor = 256.0;
    double step = 1.25;
    bool zoomLocked = false;
    bool panLocked = false;
    PanAxis panAxis = PanAxis::Both;
    Modifiers wheelModifiers = Modifiers::None;
    Modifiers panModifiers = Modifiers::None;
    MouseButton panButton = MouseButton::Left;
    Interpolation interpolation = Interpolation::Auto;
    bool enhancedUpscaling = true;
    DownscaleFilter downscaleFilter = DownscaleFilter::Mipmap;
    PanLimit panLimit = PanLimit::None;
    double panLimitMargin = 32.0;
    void limitPan(double f, double& ox, double& oy) const; // zoom.panLimit applied to a view
    void reapplyPanLimit();                                 // after the viewport, free area or content changed
    bool fitOnLoad = true;
    bool autoFit = false;        // zoom.autoFit


    bool zoomMode = false;
    bool panMode = false;

    // A fit/fill/100 % request that could not be done yet because the
    // viewport or the content was still empty.
    enum class PendingView { None, Fit, Fill, Original };
    PendingView pendingView = PendingView::None;
    // Fit or Fill while the view is what applyView made it (any other view change clears it);
    // with autoFit it is applied again when the viewport, the free area or the content size changes.
    PendingView fitted = PendingView::None;
    bool keepAutoFit();          // true when it refitted
    bool pendingAutoFit = false; // the pending view is fitOnLoad's (a synced box takes the group's view instead)

    // ---- interaction ----
    bool panning = false;
    // fullscreen comfort
    bool fullscreenHideCursor = true, fullscreenMenuOnAlt = true;
    bool altArmed = false;             // Alt is down and nothing else happened since
    bool cursorHidden = false;         // hidden by fullscreenHideCursor
    double lastPointerMove = -1e9;
    void updateCursorHiding();         // tick, mouse
    PointF panLast;
    CursorShape cursor = CursorShape::Arrow;

    // ---- display ----
    Color backgroundColor = Color::fromHex(0x2B2B2B);
    TransparencyBackground transparencyBackground = TransparencyBackground::Checkerboard;
    Color transparencyColor = Color::fromHex(0xFFFFFF);
    Color checkerColor1 = Color::fromHex(0xFFFFFF);
    Color checkerColor2 = Color::fromHex(0xCCCCCC);
    int checkerSize = 8;
    bool showMessages = true;
    double devicePixelRatio = 1.0;
    bool fullscreen = false;
    bool allowFullscreen = true;
    int fullscreenScreen = -1;
    HardwareDecoding hardwareDecoding = HardwareDecoding::Off;
    void setHardwareDecoding(HardwareDecoding mode); // switches the loaded videos too
    bool setFullscreen(bool on);       // with onBeforeFullscreenChange/onFullscreenChange
    // Across a fullscreen switch the view keeps its zoom relative to "fit"
    // and the image point in the middle; applied on every viewport change
    // until the view is changed otherwise (zoom, pan, fit, ...).
    struct ViewKeep {
        bool active = false;
        double relativeZoom = 1.0; // factor / fit factor
        PointF center;             // image point at the viewport center
    } viewKeep;
    bool applyingViewKeep = false;
    double fitFactor() const;      // 0 when viewport or content is empty

    // ---- layer cache (render(), loupe_media_box.cpp) ----
    struct RenderCache {
        static constexpr int kActiveRenders = 3;   // an item that changed within this many renders is "active"
        bool enabled = true;
        std::uint64_t view = 0;                     // the view the buffers belong to
        std::unordered_map<const Layer*, std::pair<std::uint64_t, int>> items; // print, renders since its last change
        Image below, above;                         // the buffered parts, view sized
        std::uint64_t belowKey = 0, aboveKey = 0;
        int belowBuilds = 0, aboveBuilds = 0;       // statistics (tests)
        int lastCached = 0;                         // items taken from buffers in the last render
    };
    mutable RenderCache renderCache;
    // ---- partial rendering (box.partialRendering) ----
    bool partialRendering = true;
    struct DirtyNote {
        std::uint64_t base = 0, latest = 0; // the layer's render version before the first and after the last edit
        RectF doc;                          // the changed part of the document, all edits together (incl. the adjustments' reach)
        double spread = 0.0;                // the adjustments' reach in full-size pixels (more on a reduced level)
    };
    mutable std::unordered_map<const Layer*, DirtyNote> dirtyNotes;
    void noteDirty(const Layer* layer, RectF doc, std::uint64_t before, std::uint64_t after, double spread = 0.0);
    // A cached raster of the layer was made again (render version before -> after) because of
    // the noted change: the note covers it too, `pad` (document units) around. No note: nothing.
    void extendDirty(const Layer* layer, std::uint64_t before, std::uint64_t after, double pad) const;
    struct Frame {
        Image image;                                          // the last composed view (before the overlays)
        std::uint64_t key = 0;                                // view, structure and display settings it was made with
        std::unordered_map<const Layer*, std::uint64_t> versions; // the layers' render versions in it
        int partial = 0, full = 0;                            // statistics (tests)
    };
    mutable Frame lastFrame;

    // ---- synchronized boxes (sync.cpp) ----
    struct SyncGroup;
    std::shared_ptr<SyncGroup> syncGroup;  // null: not synced
    bool syncZoom = true, syncPan = true, syncMarkers = true;
    SyncMode syncMode = SyncMode::Relative;
    void syncWith(BoxImpl& other);
    void unsync();
    bool syncing() const;                  // a change is being passed on right now (no echo)
    void pushView();                       // after a view change: the partners follow
    void followView(const BoxImpl& from);  // take over from's view (zoom and/or pan)
    void pushMarkerAdd(const Marker& m);
    void pushMarkerRemove(std::size_t index);
    void pushMarkerMove(const Marker& m);
    PointF mapPoint(const BoxImpl& from, PointF p) const; // a marker position from `from` to this box
    bool adoptGroupView();                 // new content: take over a partner's view instead of fitting

    // ---- dock areas (docks.cpp) ----
    struct DockState {
        bool enabled = false;
        DockMode mode = DockMode::AutoReveal;
        DockRole role = DockRole::Tools;
        double size = 240.0, revealZone = 8.0, hideDelay = 0.6, slideTime = 0.15;
        double progress = 0.0;        // 0 hidden .. 1 shown
        bool manual = false;          // show() until hide()
        bool hostHover = false, hostFocus = false; // the adapter: pointer / keyboard focus in the content
        double lastNear = -1e9;       // AutoReveal: the pointer was at the edge or on the area
        bool pointerNear = false;     // ... and is there now
        double lastActivity = -1e9;   // ControlPanel role: mouse activity
        bool vetoed = false;          // onBeforeDockShow canceled this showing
        bool notifiedShown = false;
        RectF lastGeometry;
    };
    // box.editing (lmb/editing.h)
    struct EditState {
        bool enabled = false;
        MouseButton button = MouseButton::Left;
        bool pressed = false;
        bool grid = false;
        double gridMinZoom = 8.0;
        Color gridColor = Color::fromRgba(255, 255, 255, 40);
        bool brush = false;
        double brushRadius = 12.0;
        double brushExactMinZoom = 8.0;
        bool textInput = false; // keys and typed text go to the host (onEditKey / onEditText)
        RectF textCursor;       // the caret (image coordinates) for the input method
        bool hidePointer = false;
        Image stamp;                   // a host's brush (gray), else the disk
        bool hover = false;            // the pointer is over the widget (the brush shows)
        int hoverX = 0, hoverY = 0;    // the image pixel under it
    } edit;
    void drawPixelGrid(const RenderTarget& target) const;     // editing.cpp
    void drawBrushCursor(const RenderTarget& target) const;
    // box.overlays (overlays.cpp)
    std::vector<std::unique_ptr<Overlay>> overlayItems;
    std::uint64_t overlaySerial = 0;          // insertion order
    void drawHostOverlays(const RenderTarget& target) const;
    bool overlaysAnimating() const;           // moving dashes, blinking: keep ticking
    bool overlaysChanged() const;             // moving dashes, a blink phase changed: draw again
    void editPointer(PointF widget, bool inside);             // the brush follows the pointer
    DoubleClickAction doubleClickAction = DoubleClickAction::None;
    EditEvent editEvent(const MouseEvent& e, MouseButton button) const;
    std::array<DockState, 4> docks;
    bool docksAllHidden = false;            // docks.allHidden
    double docksLastUpdate = -1.0;
    bool pointerInside = false;
    PointF pointer;
    RectF lastFreeArea;                     // the pinned insets last applied (left, top, right, bottom)
    RectF freeArea() const;                 // the viewport minus the pinned areas
    PointF freeCenter() const;
    RectF dockGeometry(int side) const;     // where the content goes now (empty: hidden)
    double dockTarget(int side) const;      // 0 or 1
    void updateDocks();                     // animation, events, free area (tick, mouse, viewport)
    bool docksPending() const;              // sliding or a hide is due (keeps ticking)
    void docksPointer(PointF p, bool inside);
    bool controlPanelDock() const;          // an area with the ControlPanel role is in use

    // ---- enhanced still frames while paused (still_frame.cpp) ----
    struct StillState {
        bool enabled = true;
        int radius = 0;     // neighbors per side; 0: automatic (3, more for noisy footage)
        int lastRadius = 0; // tests: what the last installed still used
        bool busy = false;  // stillPending() as last reported (onStillEnhancingChange)
        struct Job;
        std::vector<std::shared_ptr<Job>> jobs; // one per video layer: waiting, running or done
        // cancelled jobs whose threads still run out (until their next stop check): a new
        // job starts only when these are gone, so at most one still thread runs at a time
        std::vector<std::shared_ptr<Job>> retiring;
        // the host's own stills (controlPanel.provideStill / provideStillInput), from any thread
        std::atomic<std::uint64_t> nextId{0};
        struct Provided {
            std::uint64_t id = 0;
            Image image;
            bool input = false; // provideStillInput
        };
        std::mutex provideMutex;
        std::vector<Provided> provided;
        std::atomic<bool> anyProvided{false};
    } still;
    bool provideStill(std::uint64_t id, Image image, bool input);
    Layer* videoLayer(const Layer* layer);          // that video layer, if it is still in the box
    Rect visibleFrameRegion(const Layer& l) const;  // StillEnhanceEvent::visibleRegion
    void updateStill();          // from tick(): start, finish and cancel jobs
    void cancelStillJobs();      // all jobs stop (their threads run out as `retiring`)
    void reportStillBusy();      // onStillEnhancingChange when stillPending() changed
    void updateDeepRequests();   // media layers ask for 16-bit frames only while paused and their adjustments need them
    int stillThreadsRunning() const; // tests: job threads not done yet (running or running out)
    bool stillPending() const;
    // a layer's sharper raster is being made (box.needsTick) / arrived since the last tick (redraw)
    bool rastersPending() const;
    bool rastersArrived() const;   // a job waits or runs (keeps the box ticking)
    void setStillEnhancement(bool on);

    // ---- hotkeys (hotkeys.cpp) ----
    struct HotkeyState {
        bool enabled = true;
        bool windowWide = false;
        double panStep = 50.0;
        double seekStep = 10.0;
        double volumeStep = 5.0;
        std::array<Shortcut, static_cast<std::size_t>(HotkeyAction::Count)> bindings;
    } hotkeys;
    void resetHotkeys();
    HotkeyAction hotkeyFor(KeyCombo combo) const;
    bool hotkeyApplicable(HotkeyAction action) const;
    bool runHotkey(HotkeyAction action);               // with the events
    bool hotkeyKey(const KeyEvent& e, bool apply);     // processKeyPress / wantsKey

    // ---- minimap (minimap.cpp) ----
    struct MinimapState {
        bool visible = false;
        MinimapCorner corner = MinimapCorner::TopRight;
        double size = 200.0;
        double opacity = 0.9;
        bool clickToJump = true;
        bool zoomSlider = false;
        bool autoHide = true;
        enum class Drag { None, Map, Slider } drag = Drag::None;
        // the picture, rendered again only when what it shows changed
        mutable Image picture;
        mutable std::uint64_t pictureKey = 0;
    } minimap;
    struct MinimapLayout {
        bool shown = false;
        RectF frame;          // the background box
        RectF map;            // the picture
        RectF slider;         // the zoom slider's hit area (empty without one)
        double scale = 0.0;   // picture pixels per image pixel
    };
    MinimapLayout minimapLayout() const;
    void setMinimapVisible(bool on);
    bool minimapPress(const MouseEvent& e);
    bool minimapMove(const MouseEvent& e);
    bool minimapRelease(const MouseEvent& e);
    void drawMinimap(const RenderTarget& target) const;
    const Image& minimapPicture(Size size, double scale) const; // loupe_media_box.cpp (cached)
    double sliderFactor(double t) const;                      // zoom slider: 0..1 -> factor
    double sliderPosition() const;                            // current factor -> 0..1

    // ---- markers (markers.cpp) ----
    struct MarkerState {
        bool enabled = false;
        MarkerStyle style = MarkerStyle::Crosshair;
        bool numbered = true;
        MarkerColorMode colorMode = MarkerColorMode::Single;
        Color color = Color::fromHex(0xFFD23F);
        std::vector<Color> sequence = {Color::fromHex(0xE53935), Color::fromHex(0x1E88E5), Color::fromHex(0xFDD835),
                                       Color::fromHex(0x43A047), Color::fromHex(0x8E24AA), Color::fromHex(0x00ACC1),
                                       Color::fromHex(0xFB8C00), Color::fromHex(0xD81B60)};
        double size = 7.0;
        double lineWidth = 1.5;
        Modifiers modifiers = Modifiers::Ctrl;
        bool mode = false;
        std::vector<std::unique_ptr<Marker>> items;
    } markers;
    // With the events; `mirrored` (from a synced box) skips the onBefore* events.
    Marker* addMarker(double x, double y, bool mirrored = false); // nullptr when canceled
    bool removeMarker(std::size_t index, bool mirrored = false);
    bool moveMarker(Marker& m, double x, double y, bool mirrored = false);
    int nearestMarker(double x, double y, double maxDistance) const;
    std::size_t markerIndex(const Marker& m) const;
    Color markerColor(std::size_t index) const;
    bool markerClick(const MouseEvent& e);    // marker mode / modifiers: place or remove
    void drawMarkers(const RenderTarget& target) const;
    void drawOverlays(const RenderTarget& target) const; // markers, then the panel

    // ---- the built-in control panel (panel/panel_view.cpp) ----
    std::unique_ptr<panel::PanelView> panel; // the built-in one (its settings are the controlPanel properties)
    std::shared_ptr<IControlPanel> customPanel; // controlPanel.setImplementation()
    // the timeline's frame preview (hover_preview.h; the worker starts with the first request)
    std::unique_ptr<HoverPreview> hoverPreview;
    std::uint64_t hoverPreviewSeen = 0;
    Image hoverPicture;                // the last composed preview
    double hoverPictureTime = -1.0;
    bool hoverPictureFresh = false;    // the last hoverPreviewPicture() is for the time asked
    std::uint64_t hoverPictureKey = 0;
    struct HoverFrame { // a preview frame turned, adjusted and in the document's colors
        const Image* source = nullptr;
        std::uint64_t key = 0;
        std::shared_ptr<const Image> processed;
    };
    std::unordered_map<const Layer*, HoverFrame> hoverFrames;
    // The document at timeline time t, `width` device pixels wide (media layers at their
    // frame for t). nullptr while nothing is ready yet; asks the worker for missing frames.
    const Image* hoverPreviewPicture(double t, int width);
    IControlPanel& ui() const;               // the panel in use: the custom one, else the built-in
    void panelRefresh();                     // after a state change: ui().update(now)
    void panelSettingsChanged();             // both panels

    Size lastContent;
    // the document (lmb/document.h): empty until the first layer or the API sets it
    struct DocumentState {
        Size size;
        bool automatic = false; // set by the first layer
        Size pending;           // what width/height were set to (a side may still be 0)
        int revision = 0;       // saves of the .lmb
        int channels = 4;
        std::string name;
        ColorProfile colorProfile; // the working space (null: sRGB)
        bool exifSet = false;      // document.setExif() (else: from the first layer)
        std::vector<std::uint8_t> exif;
        double lightAngle = 120.0, lightAltitude = 30.0; // the global light of the layer styles
    } document;
    // ---- color ----
    std::uint64_t colorRevision = 1;   // bumped when the document's profile changes (layers convert again)
    ColorProfile displayProfile;       // the monitor (null: sRGB)
    mutable std::shared_ptr<const ColorTransform> displayXform; // document -> display
    mutable std::uint64_t displayKey = 0;
    std::uint64_t displayRevision = 1;
    const ColorTransform* displayTransform() const; // nullptr: the frame needs no conversion
    void documentProfileChanged();
    void tagWithDocumentProfile(Image& img) const; // composite(): the image carries the working space
    // The view composed: into the display's colors, then the overlays (markers, panel, ...).
    // `frameKey` != 0 (box.partialRendering): the composed view is kept for partial updates.
    void finishFrame(const RenderTarget& target, std::uint64_t frameKey = 0, const RenderProgram* prog = nullptr) const;
    bool renderPartial(const RenderTarget& target, const RenderParams& p, const RenderProgram& prog, Size content,
                       std::uint64_t key) const;
    void setDocumentSize(Size s, bool automatic);
    void applyPendingDocument(); // document.width/height set: fixed when both are > 0

    // ---- playback (controlPanel, playback.cpp) ----
    struct Playback {
        bool playing = false;
        double time = 0.0;      // timeline position, seconds
        double duration = 0.0;  // max(delay + media duration)
        double volume = 100.0;
        bool muted = false;
        double speed = 1.0;
        bool repeat = false;
        bool autoPlay = false;
        bool rangesEnabled = true;
        bool hasAudio = false;  // a media layer has an audio track (syncAudio)
        std::vector<TimeRange> ranges;
        int activeRange = -1;   // the range being played, -1 = none
        int selectedRange = -1; // controlPanel.selectedTimeRange
        bool selectedOnly = false; // controlPanel.playSelectedTimeRangeOnly
        double lastTick = 0.0;  // clock() at the previous tick
    } playback;
    std::function<double()> clock; // monotonic seconds; tests replace it

    double now() const;
    void updateDuration();             // after media was added, removed or delayed
    void showTime();                   // every media layer shows its frame for playback.time
    bool rangesActive() const { return playback.rangesEnabled && !playback.ranges.empty(); }
    double rangeStart(std::size_t i) const;
    double rangeEnd(std::size_t i) const;
    int rangeContaining(double t) const;
    bool soloRange() const { // only the selected range plays
        return playback.selectedOnly && playback.selectedRange >= 0 && playback.selectedRange < static_cast<int>(playback.ranges.size());
    }
    std::size_t firstRange() const { return soloRange() ? static_cast<std::size_t>(playback.selectedRange) : 0; }
    void selectRange(int index);       // with onTimeRangeSelect
    void setTime(double t);            // no events
    bool seek(double t);               // with onBeforeTimeSkip/onTimeSkip
    bool play();
    bool pause();
    void stop();
    void stepFrame(int direction);     // +1 / -1 frame
    void tick();
    void advance(double dt);
    void mediaLoaded(Layer& layer);    // duration, first frame, autoPlay
    bool mediaPending() const;         // a media layer still decodes towards the current time
    std::unique_ptr<AudioEngine> audio; // created when the first layer with sound appears
    void syncAudio();                  // tracks (streams, delays, volumes) to the mixer
    void pushAudioState();             // play state, time, speed, volume to the mixer
    ~BoxImpl();

    // ---- operations ----
    Size contentSize() const;
    void requestUpdate();

    // Sets the view; fires onZoomChange/onPan and requests a repaint when
    // something changed. Non-finite values are ignored.
    void setView(double newFactor, double newOffsetX, double newOffsetY);
    double clampFactor(double f) const;

    void zoomAt(PointF widgetPoint, double newFactor);
    void zoomTo(double newFactor);
    void applyView(PendingView mode); // Fit, Fill or Original (centered)
    void centerOn(PointF imagePoint);

    PointF widgetToImage(PointF p) const { return {(p.x - offsetX) / factor, (p.y - offsetY) / factor}; }
    PointF imageToWidget(PointF p) const { return {p.x * factor + offsetX, p.y * factor + offsetY}; }

    void setViewportSize(Size s);
    void contentChanged();

    void setCursor(CursorShape c);
    void updateIdleCursor();
    void stopPanning();
};

} // namespace lmb::detail
