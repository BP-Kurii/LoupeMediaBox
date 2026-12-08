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
    Q_PROPERTY(QColor backgroundColor READ backgroundQColor WRITE setBackgroundColor)
    Q_PROPERTY(bool fitOnLoad READ fitOnLoad WRITE setFitOnLoad)
    Q_PROPERTY(bool autoFit READ autoFit WRITE setAutoFit)
    Q_PROPERTY(bool zoomLocked READ zoomLocked WRITE setZoomLocked)
    Q_PROPERTY(bool panLocked READ panLocked WRITE setPanLocked)
    Q_PROPERTY(int panLimit READ panLimit WRITE setPanLimit)             // lmb::PanLimit
    Q_PROPERTY(int downscaleFilter READ downscaleFilter WRITE setDownscaleFilter) // lmb::DownscaleFilter
    Q_PROPERTY(bool controlPanelEnabled READ controlPanelEnabled WRITE setControlPanelEnabled)
    Q_PROPERTY(bool markersEnabled READ markersEnabled WRITE setMarkersEnabled)
    Q_PROPERTY(bool minimapVisible READ minimapVisible WRITE setMinimapVisible)
    Q_PROPERTY(bool editingEnabled READ editingEnabled WRITE setEditingEnabled)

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

    // ---- the Qt properties ----
    QColor backgroundQColor() const;
    void setBackgroundColor(const QColor& color);
    bool fitOnLoad() const { return core_->zoom.fitOnLoad.get(); }
    void setFitOnLoad(bool on) { core_->zoom.fitOnLoad = on; }
    bool autoFit() const { return core_->zoom.autoFit.get(); }
    void setAutoFit(bool on) { core_->zoom.autoFit = on; }
    bool zoomLocked() const { return core_->zoom.zoomLocked.get(); }
    void setZoomLocked(bool on) { core_->zoom.zoomLocked = on; }
    bool panLocked() const { return core_->zoom.panLocked.get(); }
    void setPanLocked(bool on) { core_->zoom.panLocked = on; }
    int panLimit() const { return static_cast<int>(core_->zoom.panLimit.get()); }
    void setPanLimit(int v) { core_->zoom.panLimit = static_cast<lmb::PanLimit>(v); }
    int downscaleFilter() const { return static_cast<int>(core_->zoom.downscaleFilter.get()); }
    void setDownscaleFilter(int v) { core_->zoom.downscaleFilter = static_cast<lmb::DownscaleFilter>(v); }
    bool controlPanelEnabled() const { return core_->controlPanel.enabled.get(); }
    void setControlPanelEnabled(bool on) { core_->controlPanel.enabled = on; }
    bool markersEnabled() const { return core_->markers.enabled.get(); }
    void setMarkersEnabled(bool on) { core_->markers.enabled = on; }
    bool minimapVisible() const { return core_->minimap.visible.get(); }
    void setMinimapVisible(bool on) { core_->minimap.visible = on; }
    bool editingEnabled() const { return core_->editing.enabled.get(); }
    void setEditingEnabled(bool on) { core_->editing.enabled = on; }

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
    // editing.textInput turns the input method on and off like a text field does (attribute
    // + QInputMethod::update); turned on silently, Wayland's text input swallows the keys
    void syncInputMethod();
    QPointF typingAt_;  // the last press (logical): where the input method puts its window without a caret
    QRectF imeCursor_;  // the caret told to the input method last (logical)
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
    QPointer<QWidget> docks_[4];
    int focusDock_ = -1;

    QImage frame_;
    QTimer* tickTimer_ = nullptr; // drives box().tick() while playing
    bool altGrDown_ = false;
    bool rightClickUsed_ = false; // the last right press went to the core (e.g. removed a marker)
    // fullscreen: a child widget becomes its own window and comes back to its place
    bool fsActive_ = false;
    bool fsWasWindow_ = false;
    Qt::WindowFlags fsFlags_;
    QRect fsGeometry_;
    QPointer<QWidget> fsHost_;       // the window the box sat in (its menu bar shows on Alt)
    QMenuBar* fsMenu_ = nullptr;     // that menu bar's menus, over the fullscreen box
    void toggleFullscreenMenu();
    void hideFullscreenMenu();
    std::vector<lmb::ScopedConnection> connections_;
};

} // namespace lmb::qt
