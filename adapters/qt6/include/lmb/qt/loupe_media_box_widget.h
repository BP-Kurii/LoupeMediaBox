#pragma once

// Qt6 adapter: a QWidget around the toolkit-neutral LoupeMediaBox core.
//
//   lmb::qt::LoupeMediaBoxWidget box;
//   box.layers.add().load("image.png");
//   box.zoom.wheelModifiers = lmb::Modifiers::Ctrl;
//   connect(&box, &lmb::qt::LoupeMediaBoxWidget::onZoomChange, ...);
//
// The core works in *device* pixels: on HiDPI screens 100 % zoom means one
// image pixel per physical screen pixel. The Qt signals report logical
// widget coordinates, like every other Qt API.

#include <memory>
#include <vector>

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPointer>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include "lmb/lmb.h"
#include "lmb/qt/export.h"

class QMenuBar;

namespace lmb::qt {

class LMB_QT_API LoupeMediaBoxWidget : public QWidget {
    Q_OBJECT
    // Settings as Qt properties (Qt Designer, .ui files, QObject::setProperty); they are the
    // box's own settings (box().zoom.fitOnLoad etc.), these only forward to them.
    // BEGIN GENERATED DESIGNER PROPERTIES (Q_PROPERTY)
    Q_PROPERTY(QColor backgroundColor READ backgroundColorSetting WRITE setBackgroundColor)
    Q_PROPERTY(TransparencyBackground transparencyBackground READ transparencyBackgroundSetting WRITE setTransparencyBackground)
    Q_PROPERTY(QColor transparencyColor READ transparencyColor WRITE setTransparencyColor)
    Q_PROPERTY(QColor checkerColor1 READ checkerColor1 WRITE setCheckerColor1)
    Q_PROPERTY(QColor checkerColor2 READ checkerColor2 WRITE setCheckerColor2)
    Q_PROPERTY(int checkerSize READ checkerSize WRITE setCheckerSize)
    Q_PROPERTY(bool showMessages READ showMessages WRITE setShowMessages)
    Q_PROPERTY(bool fitOnLoad READ fitOnLoad WRITE setFitOnLoad)
    Q_PROPERTY(bool autoFit READ autoFit WRITE setAutoFit)
    Q_PROPERTY(bool zoomLocked READ zoomLocked WRITE setZoomLocked)
    Q_PROPERTY(bool panLocked READ panLocked WRITE setPanLocked)
    Q_PROPERTY(PanAxis panAxis READ panAxis WRITE setPanAxis)
    Q_PROPERTY(PanLimit panLimit READ panLimit WRITE setPanLimit)
    Q_PROPERTY(double panLimitMargin READ panLimitMargin WRITE setPanLimitMargin)
    Q_PROPERTY(Interpolation interpolation READ interpolation WRITE setInterpolation)
    Q_PROPERTY(DownscaleFilter downscaleFilter READ downscaleFilter WRITE setDownscaleFilter)
    Q_PROPERTY(bool enhancedUpscaling READ enhancedUpscaling WRITE setEnhancedUpscaling)
    Q_PROPERTY(double minZoom READ minZoom WRITE setMinZoom)
    Q_PROPERTY(double maxZoom READ maxZoom WRITE setMaxZoom)
    Q_PROPERTY(double zoomStep READ zoomStep WRITE setZoomStep)
    Q_PROPERTY(bool autoPlay READ autoPlay WRITE setAutoPlay)
    Q_PROPERTY(bool repeat READ repeat WRITE setRepeat)
    Q_PROPERTY(bool muted READ muted WRITE setMuted)
    Q_PROPERTY(double volume READ volume WRITE setVolume)
    Q_PROPERTY(double speed READ speed WRITE setSpeed)
    Q_PROPERTY(bool timeRangesEnabled READ timeRangesEnabled WRITE setTimeRangesEnabled)
    Q_PROPERTY(bool stillEnhancement READ stillEnhancement WRITE setStillEnhancement)
    Q_PROPERTY(int stillEnhancementRadius READ stillEnhancementRadius WRITE setStillEnhancementRadius)
    Q_PROPERTY(HardwareDecoding hardwareDecoding READ hardwareDecoding WRITE setHardwareDecoding)
    Q_PROPERTY(bool controlPanelEnabled READ controlPanelEnabled WRITE setControlPanelEnabled)
    Q_PROPERTY(bool controlPanelAutoHide READ controlPanelAutoHide WRITE setControlPanelAutoHide)
    Q_PROPERTY(double controlPanelAutoHideDelay READ controlPanelAutoHideDelay WRITE setControlPanelAutoHideDelay)
    Q_PROPERTY(double controlPanelOpacity READ controlPanelOpacity WRITE setControlPanelOpacity)
    Q_PROPERTY(bool allowSeek READ allowSeek WRITE setAllowSeek)
    Q_PROPERTY(bool allowFrameStep READ allowFrameStep WRITE setAllowFrameStep)
    Q_PROPERTY(bool allowSpeedChange READ allowSpeedChange WRITE setAllowSpeedChange)
    Q_PROPERTY(bool allowVolumeChange READ allowVolumeChange WRITE setAllowVolumeChange)
    Q_PROPERTY(bool allowRepeatChange READ allowRepeatChange WRITE setAllowRepeatChange)
    Q_PROPERTY(bool allowTimeRangeEdit READ allowTimeRangeEdit WRITE setAllowTimeRangeEdit)
    Q_PROPERTY(bool hoverPreview READ hoverPreview WRITE setHoverPreview)
    Q_PROPERTY(double hoverPreviewWidth READ hoverPreviewWidth WRITE setHoverPreviewWidth)
    Q_PROPERTY(bool hoverPreviewExact READ hoverPreviewExact WRITE setHoverPreviewExact)
    Q_PROPERTY(bool markersEnabled READ markersEnabled WRITE setMarkersEnabled)
    Q_PROPERTY(MarkerStyle markerStyle READ markerStyle WRITE setMarkerStyle)
    Q_PROPERTY(bool markersNumbered READ markersNumbered WRITE setMarkersNumbered)
    Q_PROPERTY(MarkerColorMode markerColorMode READ markerColorMode WRITE setMarkerColorMode)
    Q_PROPERTY(QColor markerColor READ markerColor WRITE setMarkerColor)
    Q_PROPERTY(double markerSize READ markerSize WRITE setMarkerSize)
    Q_PROPERTY(double markerLineWidth READ markerLineWidth WRITE setMarkerLineWidth)
    Q_PROPERTY(bool minimapVisible READ minimapVisible WRITE setMinimapVisible)
    Q_PROPERTY(MinimapCorner minimapCorner READ minimapCorner WRITE setMinimapCorner)
    Q_PROPERTY(double minimapSize READ minimapSize WRITE setMinimapSize)
    Q_PROPERTY(double minimapOpacity READ minimapOpacity WRITE setMinimapOpacity)
    Q_PROPERTY(bool minimapClickToJump READ minimapClickToJump WRITE setMinimapClickToJump)
    Q_PROPERTY(bool minimapZoomSlider READ minimapZoomSlider WRITE setMinimapZoomSlider)
    Q_PROPERTY(bool minimapAutoHide READ minimapAutoHide WRITE setMinimapAutoHide)
    Q_PROPERTY(bool editingEnabled READ editingEnabled WRITE setEditingEnabled)
    Q_PROPERTY(MouseButton editingButton READ editingButton WRITE setEditingButton)
    Q_PROPERTY(bool pixelGrid READ pixelGrid WRITE setPixelGrid)
    Q_PROPERTY(double pixelGridMinZoom READ pixelGridMinZoom WRITE setPixelGridMinZoom)
    Q_PROPERTY(bool brushCursor READ brushCursor WRITE setBrushCursor)
    Q_PROPERTY(double brushRadius READ brushRadius WRITE setBrushRadius)
    Q_PROPERTY(double brushExactMinZoom READ brushExactMinZoom WRITE setBrushExactMinZoom)
    Q_PROPERTY(bool hidePointer READ hidePointer WRITE setHidePointer)
    Q_PROPERTY(int documentWidth READ documentWidth WRITE setDocumentWidth)
    Q_PROPERTY(int documentHeight READ documentHeight WRITE setDocumentHeight)
    Q_PROPERTY(QString documentName READ documentName WRITE setDocumentName)
    Q_PROPERTY(int documentChannels READ documentChannels WRITE setDocumentChannels)
    Q_PROPERTY(double globalLightAngle READ globalLightAngle WRITE setGlobalLightAngle)
    Q_PROPERTY(double globalLightAltitude READ globalLightAltitude WRITE setGlobalLightAltitude)
    Q_PROPERTY(bool syncZoom READ syncZoom WRITE setSyncZoom)
    Q_PROPERTY(bool syncPan READ syncPan WRITE setSyncPan)
    Q_PROPERTY(bool syncMarkers READ syncMarkers WRITE setSyncMarkers)
    Q_PROPERTY(SyncMode syncMode READ syncMode WRITE setSyncMode)
    Q_PROPERTY(bool allowFullscreen READ allowFullscreen WRITE setAllowFullscreen)
    Q_PROPERTY(bool fullscreenHideCursor READ fullscreenHideCursor WRITE setFullscreenHideCursor)
    Q_PROPERTY(bool fullscreenMenuOnAlt READ fullscreenMenuOnAlt WRITE setFullscreenMenuOnAlt)
    Q_PROPERTY(DoubleClickAction doubleClickAction READ doubleClickAction WRITE setDoubleClickAction)
    Q_PROPERTY(bool hotkeysEnabled READ hotkeysEnabled WRITE setHotkeysEnabled)
    // END GENERATED DESIGNER PROPERTIES (Q_PROPERTY)
    // What the box starts with (Qt Designer, .ui files): see the "designer content" functions.
    Q_PROPERTY(QString layerDefinitions READ layerDefinitions WRITE setLayerDefinitions)
    Q_PROPERTY(QString documentFile READ documentFile WRITE setDocumentFile)
    Q_PROPERTY(QString layerBaseDirectory READ layerBaseDirectory WRITE setLayerBaseDirectory)
    Q_PROPERTY(QString syncWithName READ syncWithName WRITE setSyncWithName)

    // Declared first: the public references below point into it.
    std::unique_ptr<lmb::LoupeMediaBox> core_;

public:
    explicit LoupeMediaBoxWidget(QWidget* parent = nullptr);
    ~LoupeMediaBoxWidget() override;

    // The complete core API.
    lmb::LoupeMediaBox& box() { return *core_; }
    const lmb::LoupeMediaBox& box() const { return *core_; }

    // Shortcuts in the spec's style: widget.zoom.offsetX = 100;
    lmb::Zoom& zoom;
    lmb::Layers& layers;
    lmb::ControlPanel& controlPanel;
    lmb::Markers& markers;
    lmb::Sync& sync;
    lmb::Minimap& minimap;
    lmb::Hotkeys& hotkeys;
    lmb::Docks& docks;
    lmb::Document& document;
    lmb::Editing& editing;
    lmb::Overlays& overlays;

    // ---- dock areas (lmb/docks.h) ----
    // The widget becomes a child of the box and is placed at the area's edge when
    // the core shows it (AutoReveal by default: the cursor at that edge). Its size
    // comes from its sizeHint (docks[side].size can change it). nullptr removes it
    // (the widget is hidden and handed back to no parent: delete it yourself).
    void setDockWidget(lmb::DockSide side, QWidget* widget);
    QWidget* dockWidget(lmb::DockSide side) const;
    // An own control panel instead of the built-in one: the bottom area with the
    // ControlPanel role (shown with media on mouse movement, auto hide while playing).
    void setCustomControlPanel(QWidget* panel);

    // Zoom, pan and markers follow the other widget's (lmb/sync.h): box().syncWith(other.box()).
    void syncWith(LoupeMediaBoxWidget& other) { core_->syncWith(*other.core_); }
    void unsync() { core_->unsync(); }
    lmb::Property<lmb::Color>& backgroundColor;
    lmb::Property<lmb::TransparencyBackground>& transparencyBackground;

    // Adds a layer on top and loads the file into it. On failure the (empty)
    // layer stays, onMediaError is emitted and false is returned.
    bool addLayerFromFile(const QString& path);

    // Conversions between lmb::Image and QImage (copies).
    static QImage toQImage(const lmb::Image& image);
    static lmb::Image fromQImage(const QImage& image);

    QSize sizeHint() const override { return {640, 480}; }

    // ---- the Qt properties (Qt Designer, .ui files, setProperty), generated from one table
    // with the other adapters' designer properties: tools/designer/generate_designer_properties.py.
    // The enums mirror the lmb ones (same values) so that Qt Designer shows their names.
    // BEGIN GENERATED DESIGNER PROPERTIES (accessors)
    enum class TransparencyBackground { Checkerboard = 0, SolidColor = 1 };
    Q_ENUM(TransparencyBackground)
    enum class PanAxis { Both = 0, HorizontalOnly = 1, VerticalOnly = 2 };
    Q_ENUM(PanAxis)
    enum class PanLimit { None = 0, Visible = 1, Contain = 2, Center = 3 };
    Q_ENUM(PanLimit)
    enum class Interpolation { Auto = 0, Nearest = 1, Bilinear = 2 };
    Q_ENUM(Interpolation)
    enum class DownscaleFilter { Mipmap = 0, Trilinear = 1, Lanczos = 2 };
    Q_ENUM(DownscaleFilter)
    enum class HardwareDecoding { Off = 0, Auto = 1, Cuda = 2, Vaapi = 3, Vdpau = 4, D3d11va = 5, Dxva2 = 6 };
    Q_ENUM(HardwareDecoding)
    enum class MarkerStyle { Crosshair = 0, Cross = 1, Circle = 2, Dot = 3 };
    Q_ENUM(MarkerStyle)
    enum class MarkerColorMode { Single = 0, Sequence = 1 };
    Q_ENUM(MarkerColorMode)
    enum class MinimapCorner { TopLeft = 0, TopRight = 1, BottomLeft = 2, BottomRight = 3 };
    Q_ENUM(MinimapCorner)
    enum class MouseButton { None = 0, Left = 1, Right = 2, Middle = 3, X1 = 4, X2 = 5 };
    Q_ENUM(MouseButton)
    enum class SyncMode { Relative = 0, Absolute = 1 };
    Q_ENUM(SyncMode)
    enum class DoubleClickAction { None = 0, Fit = 1, Fullscreen = 2 };
    Q_ENUM(DoubleClickAction)
    // The color around the picture.
    QColor backgroundColorSetting() const { const lmb::Color c = core_->backgroundColor.get(); return QColor(c.r, c.g, c.b, c.a); }
    void setBackgroundColor(const QColor& c) { core_->backgroundColor = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }
    // What shows behind transparent pixels: a checkerboard or a solid color.
    TransparencyBackground transparencyBackgroundSetting() const { return static_cast<TransparencyBackground>(core_->transparencyBackground.get()); }
    void setTransparencyBackground(TransparencyBackground v) { core_->transparencyBackground = static_cast<lmb::TransparencyBackground>(v); }
    // The color behind transparent pixels (with TransparencyBackground SolidColor).
    QColor transparencyColor() const { const lmb::Color c = core_->transparencyColor.get(); return QColor(c.r, c.g, c.b, c.a); }
    void setTransparencyColor(const QColor& c) { core_->transparencyColor = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }
    // The first color of the checkerboard.
    QColor checkerColor1() const { const lmb::Color c = core_->checkerColor1.get(); return QColor(c.r, c.g, c.b, c.a); }
    void setCheckerColor1(const QColor& c) { core_->checkerColor1 = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }
    // The second color of the checkerboard.
    QColor checkerColor2() const { const lmb::Color c = core_->checkerColor2.get(); return QColor(c.r, c.g, c.b, c.a); }
    void setCheckerColor2(const QColor& c) { core_->checkerColor2 = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }
    // The size of a checkerboard square in pixels.
    int checkerSize() const { return core_->checkerSize.get(); }
    void setCheckerSize(int v) { core_->checkerSize = v; }
    // Shows messages (e.g. a file that could not be loaded) in the view.
    bool showMessages() const { return core_->showMessages.get(); }
    void setShowMessages(bool v) { core_->showMessages = v; }
    // Fits the picture into the view when the first one is loaded.
    bool fitOnLoad() const { return core_->zoom.fitOnLoad.get(); }
    void setFitOnLoad(bool v) { core_->zoom.fitOnLoad = v; }
    // Keeps a fitted picture fitted when the control is resized.
    bool autoFit() const { return core_->zoom.autoFit.get(); }
    void setAutoFit(bool v) { core_->zoom.autoFit = v; }
    // The user cannot zoom with the mouse (the API still can).
    bool zoomLocked() const { return core_->zoom.zoomLocked.get(); }
    void setZoomLocked(bool v) { core_->zoom.zoomLocked = v; }
    // The user cannot pan with the mouse (the API still can).
    bool panLocked() const { return core_->zoom.panLocked.get(); }
    void setPanLocked(bool v) { core_->zoom.panLocked = v; }
    // The directions the user can pan in.
    PanAxis panAxis() const { return static_cast<PanAxis>(core_->zoom.panAxis.get()); }
    void setPanAxis(PanAxis v) { core_->zoom.panAxis = static_cast<lmb::PanAxis>(v); }
    // How far the picture can be moved out of the view.
    PanLimit panLimit() const { return static_cast<PanLimit>(core_->zoom.panLimit.get()); }
    void setPanLimit(PanLimit v) { core_->zoom.panLimit = static_cast<lmb::PanLimit>(v); }
    // With PanLimit Visible: how many pixels of the picture stay in view.
    double panLimitMargin() const { return core_->zoom.panLimitMargin.get(); }
    void setPanLimitMargin(double v) { core_->zoom.panLimitMargin = v; }
    // How pixels are drawn when zoomed in: Auto (smooth), Nearest (pixel-exact) or Bilinear.
    Interpolation interpolation() const { return static_cast<Interpolation>(core_->zoom.interpolation.get()); }
    void setInterpolation(Interpolation v) { core_->zoom.interpolation = static_cast<lmb::Interpolation>(v); }
    // The filter used below 100 %.
    DownscaleFilter downscaleFilter() const { return static_cast<DownscaleFilter>(core_->zoom.downscaleFilter.get()); }
    void setDownscaleFilter(DownscaleFilter v) { core_->zoom.downscaleFilter = static_cast<lmb::DownscaleFilter>(v); }
    // Smoother edges when zoomed in (with Interpolation Auto).
    bool enhancedUpscaling() const { return core_->zoom.enhancedUpscaling.get(); }
    void setEnhancedUpscaling(bool v) { core_->zoom.enhancedUpscaling = v; }
    // The smallest zoom factor (1 = 100 %).
    double minZoom() const { return core_->zoom.minFactor.get(); }
    void setMinZoom(double v) { core_->zoom.minFactor = v; }
    // The largest zoom factor (1 = 100 %).
    double maxZoom() const { return core_->zoom.maxFactor.get(); }
    void setMaxZoom(double v) { core_->zoom.maxFactor = v; }
    // The factor of one mouse wheel step.
    double zoomStep() const { return core_->zoom.step.get(); }
    void setZoomStep(double v) { core_->zoom.step = v; }
    // Starts playing when a video or audio file is loaded.
    bool autoPlay() const { return core_->controlPanel.autoPlay.get(); }
    void setAutoPlay(bool v) { core_->controlPanel.autoPlay = v; }
    // Starts again at the end.
    bool repeat() const { return core_->controlPanel.repeat.get(); }
    void setRepeat(bool v) { core_->controlPanel.repeat = v; }
    // No sound.
    bool muted() const { return core_->controlPanel.muted.get(); }
    void setMuted(bool v) { core_->controlPanel.muted = v; }
    // The volume (0 to 100).
    double volume() const { return core_->controlPanel.volume.get(); }
    void setVolume(double v) { core_->controlPanel.volume = v; }
    // The playback speed (0.1 to 5); the pitch stays.
    double speed() const { return core_->controlPanel.speed.get(); }
    void setSpeed(double v) { core_->controlPanel.speed = v; }
    // Plays only the time ranges when there are some (false: the whole timeline).
    bool timeRangesEnabled() const { return core_->controlPanel.timeRangesEnabled.get(); }
    void setTimeRangesEnabled(bool v) { core_->controlPanel.timeRangesEnabled = v; }
    // A sharper, less noisy picture of a paused video frame.
    bool stillEnhancement() const { return core_->controlPanel.stillEnhancement.get(); }
    void setStillEnhancement(bool v) { core_->controlPanel.stillEnhancement = v; }
    // Neighbor frames on each side for the paused picture (1 to 8; 0: automatic).
    int stillEnhancementRadius() const { return core_->controlPanel.stillEnhancementRadius.get(); }
    void setStillEnhancementRadius(int v) { core_->controlPanel.stillEnhancementRadius = v; }
    // Decodes video on the GPU (off: the CPU).
    HardwareDecoding hardwareDecoding() const { return static_cast<HardwareDecoding>(core_->hardwareDecoding.get()); }
    void setHardwareDecoding(HardwareDecoding v) { core_->hardwareDecoding = static_cast<lmb::HardwareDecoding>(v); }
    // Shows the built-in control panel for video and audio.
    bool controlPanelEnabled() const { return core_->controlPanel.enabled.get(); }
    void setControlPanelEnabled(bool v) { core_->controlPanel.enabled = v; }
    // The control panel fades out while the mouse rests.
    bool controlPanelAutoHide() const { return core_->controlPanel.autoHide.get(); }
    void setControlPanelAutoHide(bool v) { core_->controlPanel.autoHide = v; }
    // Seconds without mouse movement before the control panel fades out.
    double controlPanelAutoHideDelay() const { return core_->controlPanel.autoHideDelay.get(); }
    void setControlPanelAutoHideDelay(double v) { core_->controlPanel.autoHideDelay = v; }
    // The opacity of the control panel (0 to 1).
    double controlPanelOpacity() const { return core_->controlPanel.opacity.get(); }
    void setControlPanelOpacity(double v) { core_->controlPanel.opacity = v; }
    // The user can seek on the timeline.
    bool allowSeek() const { return core_->controlPanel.allowSeek.get(); }
    void setAllowSeek(bool v) { core_->controlPanel.allowSeek = v; }
    // The frame back / forward buttons.
    bool allowFrameStep() const { return core_->controlPanel.allowFrameStep.get(); }
    void setAllowFrameStep(bool v) { core_->controlPanel.allowFrameStep = v; }
    // The speed button.
    bool allowSpeedChange() const { return core_->controlPanel.allowSpeedChange.get(); }
    void setAllowSpeedChange(bool v) { core_->controlPanel.allowSpeedChange = v; }
    // The mute button and the volume slider.
    bool allowVolumeChange() const { return core_->controlPanel.allowVolumeChange.get(); }
    void setAllowVolumeChange(bool v) { core_->controlPanel.allowVolumeChange = v; }
    // The repeat button.
    bool allowRepeatChange() const { return core_->controlPanel.allowRepeatChange.get(); }
    void setAllowRepeatChange(bool v) { core_->controlPanel.allowRepeatChange = v; }
    // The time range buttons and dragging the edges of a range.
    bool allowTimeRangeEdit() const { return core_->controlPanel.allowTimeRangeEdit.get(); }
    void setAllowTimeRangeEdit(bool v) { core_->controlPanel.allowTimeRangeEdit = v; }
    // A picture of the frame under the mouse above the timeline.
    bool hoverPreview() const { return core_->controlPanel.hoverPreview.get(); }
    void setHoverPreview(bool v) { core_->controlPanel.hoverPreview = v; }
    // The width of that picture (48 to 480).
    double hoverPreviewWidth() const { return core_->controlPanel.hoverPreviewWidth.get(); }
    void setHoverPreviewWidth(double v) { core_->controlPanel.hoverPreviewWidth = v; }
    // The exact frame under the mouse (slower) instead of the nearest keyframe.
    bool hoverPreviewExact() const { return core_->controlPanel.hoverPreviewExact.get(); }
    void setHoverPreviewExact(bool v) { core_->controlPanel.hoverPreviewExact = v; }
    // The user can set markers by clicking.
    bool markersEnabled() const { return core_->markers.enabled.get(); }
    void setMarkersEnabled(bool v) { core_->markers.enabled = v; }
    // How markers look.
    MarkerStyle markerStyle() const { return static_cast<MarkerStyle>(core_->markers.style.get()); }
    void setMarkerStyle(MarkerStyle v) { core_->markers.style = static_cast<lmb::MarkerStyle>(v); }
    // Markers show their number.
    bool markersNumbered() const { return core_->markers.numbered.get(); }
    void setMarkersNumbered(bool v) { core_->markers.numbered = v; }
    // One color for all markers, or a color sequence.
    MarkerColorMode markerColorMode() const { return static_cast<MarkerColorMode>(core_->markers.colorMode.get()); }
    void setMarkerColorMode(MarkerColorMode v) { core_->markers.colorMode = static_cast<lmb::MarkerColorMode>(v); }
    // The color of the markers.
    QColor markerColor() const { const lmb::Color c = core_->markers.color.get(); return QColor(c.r, c.g, c.b, c.a); }
    void setMarkerColor(const QColor& c) { core_->markers.color = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }
    // The radius of a marker in pixels.
    double markerSize() const { return core_->markers.size.get(); }
    void setMarkerSize(double v) { core_->markers.size = v; }
    // The line width of a marker in pixels.
    double markerLineWidth() const { return core_->markers.lineWidth.get(); }
    void setMarkerLineWidth(double v) { core_->markers.lineWidth = v; }
    // Shows an overview of the picture with the visible part.
    bool minimapVisible() const { return core_->minimap.visible.get(); }
    void setMinimapVisible(bool v) { core_->minimap.visible = v; }
    // The corner of the minimap.
    MinimapCorner minimapCorner() const { return static_cast<MinimapCorner>(core_->minimap.corner.get()); }
    void setMinimapCorner(MinimapCorner v) { core_->minimap.corner = static_cast<lmb::MinimapCorner>(v); }
    // The longest side of the minimap in pixels.
    double minimapSize() const { return core_->minimap.size.get(); }
    void setMinimapSize(double v) { core_->minimap.size = v; }
    // The opacity of the minimap (0 to 1).
    double minimapOpacity() const { return core_->minimap.opacity.get(); }
    void setMinimapOpacity(double v) { core_->minimap.opacity = v; }
    // A click in the minimap moves the view there.
    bool minimapClickToJump() const { return core_->minimap.clickToJump.get(); }
    void setMinimapClickToJump(bool v) { core_->minimap.clickToJump = v; }
    // A zoom slider below the minimap.
    bool minimapZoomSlider() const { return core_->minimap.zoomSlider.get(); }
    void setMinimapZoomSlider(bool v) { core_->minimap.zoomSlider = v; }
    // Hides the minimap while the whole picture is in view.
    bool minimapAutoHide() const { return core_->minimap.autoHide.get(); }
    void setMinimapAutoHide(bool v) { core_->minimap.autoHide = v; }
    // Mouse input goes to the Edit events (for painting tools) instead of panning.
    bool editingEnabled() const { return core_->editing.enabled.get(); }
    void setEditingEnabled(bool v) { core_->editing.enabled = v; }
    // The mouse button that edits.
    MouseButton editingButton() const { return static_cast<MouseButton>(core_->editing.button.get()); }
    void setEditingButton(MouseButton v) { core_->editing.button = static_cast<lmb::MouseButton>(v); }
    // Shows the pixel grid when zoomed in far.
    bool pixelGrid() const { return core_->editing.pixelGrid.get(); }
    void setPixelGrid(bool v) { core_->editing.pixelGrid = v; }
    // The zoom factor from which the pixel grid shows.
    double pixelGridMinZoom() const { return core_->editing.pixelGridMinZoom.get(); }
    void setPixelGridMinZoom(double v) { core_->editing.pixelGridMinZoom = v; }
    // Shows a brush outline at the mouse.
    bool brushCursor() const { return core_->editing.brushCursor.get(); }
    void setBrushCursor(bool v) { core_->editing.brushCursor = v; }
    // The radius of the brush outline in picture pixels.
    double brushRadius() const { return core_->editing.brushRadius.get(); }
    void setBrushRadius(double v) { core_->editing.brushRadius = v; }
    // The zoom factor from which the brush outline follows the pixel grid.
    double brushExactMinZoom() const { return core_->editing.brushExactMinZoom.get(); }
    void setBrushExactMinZoom(double v) { core_->editing.brushExactMinZoom = v; }
    // Hides the mouse pointer while the brush outline shows.
    bool hidePointer() const { return core_->editing.hidePointer.get(); }
    void setHidePointer(bool v) { core_->editing.hidePointer = v; }
    // The document's width in pixels (0 with the height: the first picture sets the size).
    int documentWidth() const { return core_->document.width.get(); }
    void setDocumentWidth(int v) { core_->document.width = v; }
    // The document's height in pixels (0 with the width: the first picture sets the size).
    int documentHeight() const { return core_->document.height.get(); }
    void setDocumentHeight(int v) { core_->document.height = v; }
    // The document's name (saved in .lmb files).
    QString documentName() const { return QString::fromStdString(core_->document.name.get()); }
    void setDocumentName(const QString& v) { core_->document.name = v.toStdString(); }
    // What the document holds: 1 gray, 3 RGB, 4 RGBA.
    int documentChannels() const { return core_->document.channels.get(); }
    void setDocumentChannels(int v) { core_->document.channels = v; }
    // The angle of the global light of the layer styles (degrees).
    double globalLightAngle() const { return core_->document.globalLightAngle.get(); }
    void setGlobalLightAngle(double v) { core_->document.globalLightAngle = v; }
    // The altitude of the global light of the layer styles (0 to 90 degrees).
    double globalLightAltitude() const { return core_->document.globalLightAltitude.get(); }
    void setGlobalLightAltitude(double v) { core_->document.globalLightAltitude = v; }
    // Synced boxes share the zoom.
    bool syncZoom() const { return core_->sync.zoom.get(); }
    void setSyncZoom(bool v) { core_->sync.zoom = v; }
    // Synced boxes share the visible part.
    bool syncPan() const { return core_->sync.pan.get(); }
    void setSyncPan(bool v) { core_->sync.pan = v; }
    // Synced boxes share the markers.
    bool syncMarkers() const { return core_->sync.markers.get(); }
    void setSyncMarkers(bool v) { core_->sync.markers = v; }
    // Relative: the same spot at the same relative size, whatever the picture sizes. Absolute: pixels and zoom as they are.
    SyncMode syncMode() const { return static_cast<SyncMode>(core_->sync.mode.get()); }
    void setSyncMode(SyncMode v) { core_->sync.mode = static_cast<lmb::SyncMode>(v); }
    // The user can switch to fullscreen (button, double click, key).
    bool allowFullscreen() const { return core_->allowFullscreen.get(); }
    void setAllowFullscreen(bool v) { core_->allowFullscreen = v; }
    // Hides the mouse pointer in fullscreen while it rests.
    bool fullscreenHideCursor() const { return core_->fullscreenHideCursor.get(); }
    void setFullscreenHideCursor(bool v) { core_->fullscreenHideCursor = v; }
    // The Alt key shows the window's menu in fullscreen.
    bool fullscreenMenuOnAlt() const { return core_->fullscreenMenuOnAlt.get(); }
    void setFullscreenMenuOnAlt(bool v) { core_->fullscreenMenuOnAlt = v; }
    // What a double click does.
    DoubleClickAction doubleClickAction() const { return static_cast<DoubleClickAction>(core_->doubleClickAction.get()); }
    void setDoubleClickAction(DoubleClickAction v) { core_->doubleClickAction = static_cast<lmb::DoubleClickAction>(v); }
    // The keyboard shortcuts of the box (zoom, play, ...).
    bool hotkeysEnabled() const { return core_->hotkeys.enabled.get(); }
    void setHotkeysEnabled(bool v) { core_->hotkeys.enabled = v; }
    // END GENERATED DESIGNER PROPERTIES (accessors)

    // ---- designer content: what the box starts with ----
    // The layers as a description's JSON (Document::loadDescription): an array of layers
    // ([{"source": "photo.jpg"}, {"kind": "group", "children": [...]}]) or a whole description
    // ({"document": {...}, "layers": [...]}). Sources are relative to layerBaseDirectory.
    QString layerDefinitions() const;
    void setLayerDefinitions(const QString& json);
    // A .lmb file (or a description in a .json file) loaded before the layer definitions.
    QString documentFile() const;
    void setDocumentFile(const QString& path);
    // The folder relative sources and the document file are in: relative to the default
    // base directory (setDefaultBaseDirectory, else the application's folder), or absolute.
    QString layerBaseDirectory() const;
    void setLayerBaseDirectory(const QString& directory);
    // Another LoupeMediaBoxWidget in the same window, by its objectName: zoom, pan and markers
    // are shared (like syncWith(other)). Empty: no sync from this property.
    QString syncWithName() const;
    void setSyncWithName(const QString& objectName);
    // The folder used when layerBaseDirectory is empty or relative (default: the application's
    // folder). Qt Designer's plugin sets the form's folder here for its preview.
    void setDefaultBaseDirectory(const QString& directory);
    // The content is built when the event loop runs after the properties were set (or when
    // the widget is shown); this builds it now: the document file, then the layer definitions
    // (replacing the layers), then the sync. Changing a property later builds it again.
    void applyContent();
    // What went wrong building it (missing sources, unreadable files, an unknown syncWithName box).
    QStringList contentWarnings() const;

signals:
    void onZoomChange(double factor);
    void onPan(double offsetX, double offsetY);
    void onMouseMove(QPointF widgetPosition, QPointF imagePosition, bool insideImage);
    void onLayerAdd(int index);
    void onLayerRemove(int index);               // right before the layer is removed
    void onLayerReorder(int newIndex);
    void onLayerVisibilityChange(int index, bool visible);
    void onLayerStyleChange(int index);          // opacity or blend mode
    void onLayerAdjustmentChange(int index);     // layer.adjustments
    void onLayerRotationChange(int index);       // layer.rotation
    void onLayerTransformChange(int index);      // layer.transform (position, scale, angle, mirroring)
    void onMediaLoaded(int index);
    void onMediaError(int index, QString message);

    // playback (see lmb::ControlPanel); times in seconds
    void onPlay();
    void onPause();
    void onTimeSkip(double from, double to);
    void onFrameSkip(int direction);
    void onTimeUpdate(double time);
    void onMediaEnd();
    void onRepeat();
    void onDurationChange(double duration);
    void onVolumeChange(double volume);
    void onMuteChange(bool muted);
    void onSpeedChange(double speed);
    void onRepeatChange(bool repeat);
    void onTimeRangeEnter(int index);
    void onTimeRangeLeave(int index);
    void onTimeRangesChange();
    void onTimeRangeSelect(int index);           // controlPanel.selectedTimeRange (-1: none)

    // Cancelable events: call cancel->cancel() in the slot to stop the action.
    // They only work with direct connections (the default for widgets in the
    // GUI thread); a queued slot would run after the decision.
    void onBeforeZoomChange(double factor, lmb::Cancelable* cancel);
    void onBeforePan(double offsetX, double offsetY, lmb::Cancelable* cancel);
    void onBeforeLayerRemove(int index, lmb::Cancelable* cancel);
    void onBeforeLayerReorder(int index, int targetIndex, lmb::Cancelable* cancel);
    void onBeforeLayerVisibilityChange(int index, bool visible, lmb::Cancelable* cancel);
    void onBeforeMediaLoad(int index, QString path, lmb::Cancelable* cancel);
    void onBeforePlay(lmb::Cancelable* cancel);
    void onBeforePause(lmb::Cancelable* cancel);
    void onBeforeTimeSkip(double from, double to, lmb::Cancelable* cancel);
    void onBeforeFrameSkip(int direction, lmb::Cancelable* cancel);
    // fullscreen (box().fullscreen, the panel's button, Escape leaves it)
    void onFullscreenChange(bool fullscreen);
    void onFullscreenMenuRequest();              // Alt tapped in fullscreen (the widget shows the host's menus itself)
    void onFullscreenScreenChange(int screen);   // box().fullscreenScreen changed
    void onBeforeFullscreenChange(bool fullscreen, lmb::Cancelable* cancel);
    // the built-in control panel appeared / disappeared
    void onControlPanelVisibilityChange(bool shown);
    void onMinimapVisibilityChange(bool visible);
    void onHotkey(lmb::HotkeyAction action);
    void onStillEnhanced(int index);             // the layer's paused video frame is now the enhanced still
    // the enhanced still for host models (direct connections only: valid during the call;
    // cancel steps on the event, all with cancelAll / cancel; later controlPanel.provideStill)
    void onBeforeStillEnhance(lmb::StillEnhanceEvent* event, lmb::Cancelable* cancel);
    void onStillEnhance(lmb::StillEnhanceEvent* event); // the frame (event->source) and the built-in result (changeable)
    void onStillEnhancingChange(bool busy);      // enhanced stills are being made (true) / done
    void onDocumentSizeChange(int width, int height); // box.document's size (0, 0: none)
    void onBeforeHotkey(lmb::HotkeyAction action, lmb::Cancelable* cancel);
    // markers (box().markers); positions in image coordinates
    void onMarkerAdd(int index);
    void onMarkerRemove(int index);              // right before the marker is removed
    void onMarkerMove(int index);
    void onBeforeMarkerAdd(double x, double y, lmb::Cancelable* cancel);
    void onBeforeMarkerRemove(int index, lmb::Cancelable* cancel);
    void onBeforeMarkerMove(int index, double x, double y, lmb::Cancelable* cancel);
    // editing hooks (box().editing); event.widget is in logical pixels like the other signals
    void onEditPress(const lmb::EditEvent& event);
    void onEditMove(const lmb::EditEvent& event);
    void onEditRelease(const lmb::EditEvent& event);
    void onEditHover(const lmb::EditEvent& event);
    void onEditLeave();
    void onDoubleClick(const lmb::EditEvent& event);
    void onEditKey(const lmb::KeyEvent& event); // editing.textInput: a key went down (also repeats)
    void onEditText(const QString& text);       // editing.textInput: typed characters (input method included)
    void onLayerPixelsChange(int index, QRect changed); // unlockPixels: the changed image pixels
    // dock areas (the widget places their content itself)
    void onDockVisibilityChange(lmb::DockSide side, bool shown);
    void onBeforeDockShow(lmb::DockSide side, lmb::Cancelable* cancel);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool event(QEvent* event) override;                       // ShortcutOverride: our hotkeys before the window's shortcuts
    bool eventFilter(QObject* watched, QEvent* event) override; // hotkeys.windowWide
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override; // editing.textInput: composed text (IME)
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override; // Tab walks the built-in panel first
    void contextMenuEvent(QContextMenuEvent* event) override; // none after a right click the core used

private:
    // The widget's state lives in the .cpp, so it can change within a major version without
    // changing the widget's size (programs built against an older version keep working).
    struct Private;
    std::unique_ptr<Private> p_;
    [[maybe_unused]] void* reserved_[8] = {}; // room for members of later 1.x versions

    // editing.textInput turns the input method on and off like a text field does (attribute
    // + QInputMethod::update); turned on silently, Wayland's text input swallows the keys
    void syncInputMethod();
    QRectF imeCursorRect() const;
    double dpr() const;
    lmb::PointF toCore(QPointF logical) const;
    lmb::Modifiers toModifiers(Qt::KeyboardModifiers m) const;
    static lmb::Key toKey(int qtKey);
    void syncViewport();
    void drawMessages(QPainter& p);
    void applyFullscreen(bool on);
    QScreen* fullscreenTarget() const;     // box().fullscreenScreen, else the widget's monitor
    void moveFullscreenTo(QScreen* screen);
    int indexOf(const lmb::Layer& layer) const;
    lmb::KeyEvent toKeyEvent(const QKeyEvent* e) const;
    void placeDock(lmb::DockSide side);
    int dockOf(const QObject* o) const; // the dock area whose widget is o or contains it, -1 if none

    // fullscreen: a child widget becomes its own window and comes back to its place
    void toggleFullscreenMenu();
    void hideFullscreenMenu();
};

} // namespace lmb::qt
