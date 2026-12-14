// LoupeMediaBoxWidget: the Qt 6 adapter. Forwards size, mouse, wheel, keyboard and focus to
// the core in device pixels, paints its frames, draws the core's messages, and maps the
// core's events to Qt signals. Also fullscreen, dock widgets, the menu bar in fullscreen,
// and the input method's caret position.

#include "lmb/qt/loupe_media_box_widget.h"

#include <cmath>
#include <cstring>

#include <QBitmap>
#include <QContextMenuEvent>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QInputMethod>
#include <QMainWindow>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#include <QWheelEvent>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace lmb::qt {

namespace {

lmb::MouseButton toButton(Qt::MouseButton b) {
    switch (b) {
    case Qt::LeftButton: return lmb::MouseButton::Left;
    case Qt::RightButton: return lmb::MouseButton::Right;
    case Qt::MiddleButton: return lmb::MouseButton::Middle;
    case Qt::BackButton: return lmb::MouseButton::X1;
    case Qt::ForwardButton: return lmb::MouseButton::X2;
    default: return lmb::MouseButton::None;
    }
}

// Qt has no magnifier cursor; draw one.
QCursor zoomCursor() {
    static const QCursor cursor = [] {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        for (const auto& [color, width] : {std::pair{QColor(Qt::white), 4.0}, std::pair{QColor(Qt::black), 2.0}}) {
            p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
            p.drawEllipse(QRectF(3, 3, 17, 17));
            p.drawLine(QPointF(18, 18), QPointF(28, 28));
        }
        p.setPen(QPen(Qt::black, 2));
        p.drawLine(QPointF(8, 11.5), QPointF(15, 11.5));
        p.drawLine(QPointF(11.5, 8), QPointF(11.5, 15));
        return QCursor(pm, 11, 11);
    }();
    return cursor;
}

QCursor toQCursor(lmb::CursorShape s) {
    switch (s) {
    case lmb::CursorShape::OpenHand: return Qt::OpenHandCursor;
    case lmb::CursorShape::ClosedHand: return Qt::ClosedHandCursor;
    case lmb::CursorShape::ZoomIn: return zoomCursor();
    case lmb::CursorShape::Crosshair: return Qt::CrossCursor;
    case lmb::CursorShape::Hidden: return Qt::BlankCursor;
    case lmb::CursorShape::Arrow: break;
    }
    return Qt::ArrowCursor;
}

} // namespace

struct LoupeMediaBoxWidget::Private {
    QPointF typingAt_;  // the last press (logical): where the input method puts its window without a caret
    QRectF imeCursor_;  // the caret told to the input method last (logical)
    QPointer<QWidget> docks_[4];
    int focusDock_ = -1;
    QImage frame_;
    QTimer* tickTimer_ = nullptr; // drives box().tick() while playing
    bool altGrDown_ = false;
    bool rightClickUsed_ = false; // the last right press went to the core (e.g. removed a marker)
    bool fsActive_ = false;
    bool fsWasWindow_ = false;
    Qt::WindowFlags fsFlags_;
    QRect fsGeometry_;
    QPointer<QWidget> fsHost_;       // the window the box sat in (its menu bar shows on Alt)
    QMenuBar* fsMenu_ = nullptr;     // that menu bar's menus, over the fullscreen box
    std::vector<lmb::ScopedConnection> connections_;
    // designer content (layerDefinitions, documentFile, ...)
    QString layerDefinitions_, documentFile_, layerBaseDirectory_, syncWith_, defaultBase_;
    QStringList contentWarnings_;
    bool contentPending_ = false, contentApplied_ = false, syncedByProperty_ = false;
};

// Part of every program built against the widget (and of its subclasses): QWidget plus 23
// pointer-sized slots (core_, the references, p_, reserved_) for all of 1.x.
static_assert(sizeof(LoupeMediaBoxWidget) == sizeof(QWidget) + 23 * sizeof(void*),
              "LoupeMediaBoxWidget must keep its size: take a new reference's slot from reserved_");

LoupeMediaBoxWidget::LoupeMediaBoxWidget(QWidget* parent)
    : QWidget(parent),
      core_(std::make_unique<lmb::LoupeMediaBox>()),
      zoom(core_->zoom),
      layers(core_->layers),
      controlPanel(core_->controlPanel),
      markers(core_->markers),
      sync(core_->sync),
      minimap(core_->minimap),
      hotkeys(core_->hotkeys),
      docks(core_->docks),
      document(core_->document),
      editing(core_->editing),
      overlays(core_->overlays),
      backgroundColor(core_->backgroundColor),
      transparencyBackground(core_->transparencyBackground),
      p_(std::make_unique<Private>()) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    if (QCoreApplication::instance())
        QCoreApplication::instance()->installEventFilter(this); // hotkeys.windowWide (cheap when off)
    setAttribute(Qt::WA_OpaquePaintEvent); // render() fills every pixel

    lmb::LoupeMediaBox& b = *core_;
    p_->connections_.emplace_back(b.onUpdateRequest.connect([this] { update(); }));
    p_->connections_.emplace_back(b.onCursorChange.connect([this](lmb::CursorShape s) { setCursor(toQCursor(s)); }));
    p_->connections_.emplace_back(b.onZoomChange.connect([this](double f) { emit onZoomChange(f); }));
    p_->connections_.emplace_back(b.onPan.connect([this](double x, double y) {
        const double r = dpr();
        emit onPan(x / r, y / r);
    }));
    p_->connections_.emplace_back(b.onMouseMove.connect([this](const lmb::PointerInfo& p) {
        const double r = dpr();
        emit onMouseMove(QPointF(p.widgetPosition.x / r, p.widgetPosition.y / r),
                         QPointF(p.imagePosition.x, p.imagePosition.y), p.insideImage);
    }));
    p_->connections_.emplace_back(b.onLayerAdd.connect([this](lmb::Layer& l) { emit onLayerAdd(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerRemove.connect([this](lmb::Layer& l) { emit onLayerRemove(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerReorder.connect([this](lmb::Layer& l) { emit onLayerReorder(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerVisibilityChange.connect(
        [this](lmb::Layer& l) { emit onLayerVisibilityChange(indexOf(l), l.visible); }));
    p_->connections_.emplace_back(b.onLayerStyleChange.connect([this](lmb::Layer& l) { emit onLayerStyleChange(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerAdjustmentChange.connect([this](lmb::Layer& l) { emit onLayerAdjustmentChange(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerRotationChange.connect([this](lmb::Layer& l) { emit onLayerRotationChange(indexOf(l)); }));
    p_->connections_.emplace_back(b.onLayerTransformChange.connect([this](lmb::Layer& l) { emit onLayerTransformChange(indexOf(l)); }));
    p_->connections_.emplace_back(b.onMediaLoaded.connect([this](lmb::Layer& l) { emit onMediaLoaded(indexOf(l)); }));
    p_->connections_.emplace_back(b.onMediaError.connect([this](lmb::Layer& l, const std::string& msg) {
        emit onMediaError(indexOf(l), QString::fromStdString(msg));
    }));

    p_->connections_.emplace_back(b.onBeforeZoomChange.connect([this](double f, lmb::Cancelable& c) { emit onBeforeZoomChange(f, &c); }));
    p_->connections_.emplace_back(b.onBeforePan.connect([this](double x, double y, lmb::Cancelable& c) {
        const double r = dpr();
        emit onBeforePan(x / r, y / r, &c);
    }));
    p_->connections_.emplace_back(b.onBeforeLayerRemove.connect(
        [this](lmb::Layer& l, lmb::Cancelable& c) { emit onBeforeLayerRemove(indexOf(l), &c); }));
    p_->connections_.emplace_back(b.onBeforeLayerReorder.connect([this](lmb::Layer& l, std::size_t to, lmb::Cancelable& c) {
        emit onBeforeLayerReorder(indexOf(l), static_cast<int>(to), &c);
    }));
    p_->connections_.emplace_back(b.onBeforeLayerVisibilityChange.connect(
        [this](lmb::Layer& l, bool v, lmb::Cancelable& c) { emit onBeforeLayerVisibilityChange(indexOf(l), v, &c); }));
    p_->connections_.emplace_back(b.onBeforeMediaLoad.connect([this](lmb::Layer& l, const std::string& path, lmb::Cancelable& c) {
        emit onBeforeMediaLoad(indexOf(l), QString::fromUtf8(path.c_str()), &c);
    }));

    // playback: a timer calls tick() while the core needs it (about 100 Hz, precise timer)
    p_->tickTimer_ = new QTimer(this);
    p_->tickTimer_->setTimerType(Qt::PreciseTimer);
    p_->tickTimer_->setInterval(10);
    connect(p_->tickTimer_, &QTimer::timeout, this, [this] {
        core_->tick();
        if (!core_->needsTick())
            p_->tickTimer_->stop();
    });
    p_->connections_.emplace_back(b.onTickRequest.connect([this] {
        if (!p_->tickTimer_->isActive())
            p_->tickTimer_->start();
    }));
    p_->connections_.emplace_back(b.onPlay.connect([this] { emit onPlay(); }));
    p_->connections_.emplace_back(b.onPause.connect([this] { emit onPause(); }));
    p_->connections_.emplace_back(b.onTimeSkip.connect([this](double a, double t) { emit onTimeSkip(a, t); }));
    p_->connections_.emplace_back(b.onFrameSkip.connect([this](int d) { emit onFrameSkip(d); }));
    p_->connections_.emplace_back(b.onTimeUpdate.connect([this](double t) { emit onTimeUpdate(t); }));
    p_->connections_.emplace_back(b.onMediaEnd.connect([this] { emit onMediaEnd(); }));
    p_->connections_.emplace_back(b.onRepeat.connect([this] { emit onRepeat(); }));
    p_->connections_.emplace_back(b.onDurationChange.connect([this](double d) { emit onDurationChange(d); }));
    p_->connections_.emplace_back(b.onVolumeChange.connect([this](double v) { emit onVolumeChange(v); }));
    p_->connections_.emplace_back(b.onMuteChange.connect([this](bool m) { emit onMuteChange(m); }));
    p_->connections_.emplace_back(b.onSpeedChange.connect([this](double s) { emit onSpeedChange(s); }));
    p_->connections_.emplace_back(b.onRepeatChange.connect([this](bool r) { emit onRepeatChange(r); }));
    p_->connections_.emplace_back(b.onTimeRangeEnter.connect([this](std::size_t i) { emit onTimeRangeEnter(static_cast<int>(i)); }));
    p_->connections_.emplace_back(b.onTimeRangeLeave.connect([this](std::size_t i) { emit onTimeRangeLeave(static_cast<int>(i)); }));
    p_->connections_.emplace_back(b.onTimeRangesChange.connect([this] { emit onTimeRangesChange(); }));
    p_->connections_.emplace_back(b.onTimeRangeSelect.connect([this](int i) { emit onTimeRangeSelect(i); }));
    p_->connections_.emplace_back(b.onBeforePlay.connect([this](lmb::Cancelable& c) { emit onBeforePlay(&c); }));
    p_->connections_.emplace_back(b.onBeforePause.connect([this](lmb::Cancelable& c) { emit onBeforePause(&c); }));
    p_->connections_.emplace_back(b.onBeforeTimeSkip.connect([this](double a, double t, lmb::Cancelable& c) { emit onBeforeTimeSkip(a, t, &c); }));
    p_->connections_.emplace_back(b.onBeforeFrameSkip.connect([this](int d, lmb::Cancelable& c) { emit onBeforeFrameSkip(d, &c); }));
    p_->connections_.emplace_back(b.onBeforeFullscreenChange.connect([this](bool on, lmb::Cancelable& c) { emit onBeforeFullscreenChange(on, &c); }));
    p_->connections_.emplace_back(b.onDockGeometryChange.connect([this](lmb::DockSide s) { placeDock(s); }));
    p_->connections_.emplace_back(b.onDockVisibilityChange.connect([this](lmb::DockSide s, bool on) { emit onDockVisibilityChange(s, on); }));
    p_->connections_.emplace_back(b.onBeforeDockShow.connect([this](lmb::DockSide s, lmb::Cancelable& c) { emit onBeforeDockShow(s, &c); }));
    auto logical = [this](lmb::EditEvent e) {
        const double r = dpr();
        e.widget = {e.widget.x / r, e.widget.y / r};
        return e;
    };
    p_->connections_.emplace_back(b.onEditPress.connect([this, logical](const lmb::EditEvent& e) { emit onEditPress(logical(e)); }));
    p_->connections_.emplace_back(b.onEditMove.connect([this, logical](const lmb::EditEvent& e) { emit onEditMove(logical(e)); }));
    p_->connections_.emplace_back(b.onEditRelease.connect([this, logical](const lmb::EditEvent& e) { emit onEditRelease(logical(e)); }));
    p_->connections_.emplace_back(b.onEditHover.connect([this, logical](const lmb::EditEvent& e) { emit onEditHover(logical(e)); }));
    p_->connections_.emplace_back(b.onEditLeave.connect([this] { emit onEditLeave(); }));
    p_->connections_.emplace_back(b.onDoubleClick.connect([this, logical](const lmb::EditEvent& e) { emit onDoubleClick(logical(e)); }));
    p_->connections_.emplace_back(b.onEditKey.connect([this](const lmb::KeyEvent& e) { emit onEditKey(e); }));
    p_->connections_.emplace_back(b.onEditText.connect([this](const std::string& t) { emit onEditText(QString::fromStdString(t)); }));
    p_->connections_.emplace_back(b.onLayerPixelsChange.connect([this](lmb::Layer& l, lmb::Rect r) {
        emit onLayerPixelsChange(indexOf(l), QRect(r.x, r.y, r.width, r.height));
    }));
    p_->connections_.emplace_back(b.onStillEnhanced.connect([this](lmb::Layer& l) { emit onStillEnhanced(indexOf(l)); }));
    p_->connections_.emplace_back(b.onBeforeStillEnhance.connect([this](lmb::StillEnhanceEvent& e, lmb::Cancelable& c) { emit onBeforeStillEnhance(&e, &c); }));
    p_->connections_.emplace_back(b.onStillEnhance.connect([this](lmb::StillEnhanceEvent& e) { emit onStillEnhance(&e); }));
    p_->connections_.emplace_back(b.onStillEnhancingChange.connect([this](bool busy) { emit onStillEnhancingChange(busy); }));
    p_->connections_.emplace_back(b.onDocumentSizeChange.connect([this](lmb::Size s) { emit onDocumentSizeChange(s.width, s.height); }));
    p_->connections_.emplace_back(b.onFullscreenScreenChange.connect([this](int s) {
        if (p_->fsActive_)
            moveFullscreenTo(fullscreenTarget()); // already fullscreen: over to the new monitor
        emit onFullscreenScreenChange(s);
    }));
    p_->connections_.emplace_back(b.onHotkey.connect([this](lmb::HotkeyAction a) { emit onHotkey(a); }));
    p_->connections_.emplace_back(b.onBeforeHotkey.connect([this](lmb::HotkeyAction a, lmb::Cancelable& c) { emit onBeforeHotkey(a, &c); }));
    p_->connections_.emplace_back(b.onMinimapVisibilityChange.connect([this](bool v) { emit onMinimapVisibilityChange(v); }));
    auto markerIndex = [](const lmb::Marker& m) { return static_cast<int>(m.index()); };
    p_->connections_.emplace_back(b.onMarkerAdd.connect([this, markerIndex](lmb::Marker& m) { emit onMarkerAdd(markerIndex(m)); }));
    p_->connections_.emplace_back(b.onMarkerRemove.connect([this, markerIndex](lmb::Marker& m) { emit onMarkerRemove(markerIndex(m)); }));
    p_->connections_.emplace_back(b.onMarkerMove.connect([this, markerIndex](lmb::Marker& m) { emit onMarkerMove(markerIndex(m)); }));
    p_->connections_.emplace_back(
        b.onBeforeMarkerAdd.connect([this](double x, double y, lmb::Cancelable& c) { emit onBeforeMarkerAdd(x, y, &c); }));
    p_->connections_.emplace_back(b.onBeforeMarkerRemove.connect(
        [this, markerIndex](lmb::Marker& m, lmb::Cancelable& c) { emit onBeforeMarkerRemove(markerIndex(m), &c); }));
    p_->connections_.emplace_back(b.onBeforeMarkerMove.connect(
        [this, markerIndex](lmb::Marker& m, double x, double y, lmb::Cancelable& c) { emit onBeforeMarkerMove(markerIndex(m), x, y, &c); }));
    p_->connections_.emplace_back(b.onFullscreenChange.connect([this](bool on) {
        applyFullscreen(on);
        emit onFullscreenChange(on);
    }));
    p_->connections_.emplace_back(b.onFullscreenMenuRequest.connect([this] {
        toggleFullscreenMenu();
        emit onFullscreenMenuRequest();
    }));
    p_->connections_.emplace_back(b.onControlPanelVisibilityChange.connect([this](bool s) { emit onControlPanelVisibilityChange(s); }));
}

void LoupeMediaBoxWidget::applyFullscreen(bool on) {
    if (on == p_->fsActive_)
        return;
    p_->fsActive_ = on;
    if (on) {
        p_->fsWasWindow_ = isWindow();
        p_->fsHost_ = p_->fsWasWindow_ ? nullptr : window(); // (before the box becomes a window itself)
        p_->fsFlags_ = windowFlags();
        p_->fsGeometry_ = geometry();
        QScreen* s = fullscreenTarget();
        if (!p_->fsWasWindow_)
            setWindowFlags(p_->fsFlags_ | Qt::Window); // keeps the parent (ownership, layout slot)
        moveFullscreenTo(s);
        activateWindow();
        setFocus(Qt::OtherFocusReason);
    } else if (p_->fsWasWindow_) {
        hideFullscreenMenu();
        showNormal();
    } else {
        hideFullscreenMenu();
        setWindowState(Qt::WindowNoState);
        setWindowFlags(p_->fsFlags_); // back into the parent's layout
        setGeometry(p_->fsGeometry_);
        show();
    }
}

// the host window's menus over the fullscreen box (Alt tapped), the same QActions
void LoupeMediaBoxWidget::toggleFullscreenMenu() {
    if (p_->fsMenu_ && p_->fsMenu_->isVisible()) {
        hideFullscreenMenu();
        return;
    }
    if (!p_->fsActive_ || !p_->fsHost_)
        return;
    QMenuBar* source = nullptr;
    if (auto* main = qobject_cast<QMainWindow*>(p_->fsHost_.data()))
        source = main->menuWidget() ? qobject_cast<QMenuBar*>(main->menuWidget()) : nullptr;
    if (!source)
        source = p_->fsHost_->findChild<QMenuBar*>();
    if (!source || source->actions().isEmpty())
        return;
    if (!p_->fsMenu_) {
        p_->fsMenu_ = new QMenuBar(this);
        connect(p_->fsMenu_, &QMenuBar::triggered, this, [this] { hideFullscreenMenu(); });
    }
    for (QAction* a : p_->fsMenu_->actions())
        p_->fsMenu_->removeAction(a); // (not owned: the host's actions)
    for (QAction* a : source->actions())
        p_->fsMenu_->addAction(a);
    p_->fsMenu_->setGeometry(0, 0, width(), p_->fsMenu_->sizeHint().height());
    p_->fsMenu_->raise();
    p_->fsMenu_->show();
}

void LoupeMediaBoxWidget::hideFullscreenMenu() {
    if (p_->fsMenu_ && p_->fsMenu_->isVisible()) {
        p_->fsMenu_->hide();
        setFocus(Qt::OtherFocusReason);
    }
}

// ---- dock areas -------------------------------------------------------------------

void LoupeMediaBoxWidget::setDockWidget(lmb::DockSide side, QWidget* widget) {
    const int i = static_cast<int>(side);
    if (p_->docks_[i] == widget)
        return;
    if (QWidget* old = p_->docks_[i]) {
        old->removeEventFilter(this);
        old->hide();
        old->setParent(nullptr);
    }
    p_->docks_[i] = widget;
    lmb::Dock& d = core_->docks[side];
    if (!widget) {
        d.enabled = false;
        return;
    }
    widget->setParent(this);
    widget->installEventFilter(this);
    widget->setAutoFillBackground(true);
    const QSize hint = widget->sizeHint();
    const int extent = side == lmb::DockSide::Left || side == lmb::DockSide::Right ? hint.width() : hint.height();
    if (extent > 0)
        d.size = extent;
    widget->hide();
    d.enabled = true;
    placeDock(side);
}

QWidget* LoupeMediaBoxWidget::dockWidget(lmb::DockSide side) const { return p_->docks_[static_cast<int>(side)]; }

void LoupeMediaBoxWidget::setCustomControlPanel(QWidget* panel) {
    core_->docks.bottom.role = lmb::DockRole::ControlPanel;
    setDockWidget(lmb::DockSide::Bottom, panel);
}

void LoupeMediaBoxWidget::placeDock(lmb::DockSide side) {
    QWidget* w = p_->docks_[static_cast<int>(side)];
    if (!w)
        return;
    const lmb::RectF g = core_->docks[side].geometry(); // device pixels
    if (g.isEmpty()) {
        if (w->isVisible()) {
            if (w->isAncestorOf(QApplication::focusWidget()))
                setFocus(Qt::OtherFocusReason); // the focus doesn't stay in a hidden area
            w->hide();
        }
        return;
    }
    const double r = dpr();
    w->setGeometry(QRect(qRound(g.x / r), qRound(g.y / r), qRound(g.width / r), qRound(g.height / r)));
    if (!w->isVisible())
        w->show();
    w->raise();
}

int LoupeMediaBoxWidget::dockOf(const QObject* o) const {
    for (int i = 0; i < 4; ++i)
        for (const QObject* p = o; p; p = p->parent())
            if (p_->docks_[i] && p == p_->docks_[i])
                return i;
    return -1;
}

QScreen* LoupeMediaBoxWidget::fullscreenTarget() const {
    const QList<QScreen*> screens = QGuiApplication::screens();
    const int i = core_->fullscreenScreen;
    if (i >= 0 && i < screens.size())
        return screens[i];
    return screen(); // the monitor the box is on
}

void LoupeMediaBoxWidget::moveFullscreenTo(QScreen* s) {
    if (s) {
        if (isWindow() && windowState() & Qt::WindowFullScreen)
            setWindowState(windowState() & ~Qt::WindowFullScreen); // window managers move a normal window only
        if (QWindow* h = windowHandle())
            h->setScreen(s);
        setGeometry(s->geometry());
    }
    showFullScreen();
}

LoupeMediaBoxWidget::~LoupeMediaBoxWidget() {
    p_->connections_.clear(); // before core_ goes away
}

bool LoupeMediaBoxWidget::addLayerFromFile(const QString& path) {
    lmb::Layer& layer = core_->layers.add();
    layer.name = path.toStdString();
    return layer.load(path.toUtf8().toStdString());
}

QImage LoupeMediaBoxWidget::toQImage(const lmb::Image& image) {
    if (image.isNull())
        return {};
    QImage out(image.width(), image.height(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(out.scanLine(y), image.scanLine(y), static_cast<std::size_t>(image.stride()));
    return out;
}

lmb::Image LoupeMediaBoxWidget::fromQImage(const QImage& image) {
    if (image.isNull())
        return {};
    const QImage src = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    lmb::Image out(src.width(), src.height());
    if (out.isNull())
        return out;
    for (int y = 0; y < src.height(); ++y)
        std::memcpy(out.scanLine(y), src.constScanLine(y), static_cast<std::size_t>(out.stride()));
    return out;
}

double LoupeMediaBoxWidget::dpr() const { return devicePixelRatioF(); }

lmb::PointF LoupeMediaBoxWidget::toCore(QPointF p) const {
    const double r = dpr();
    return {p.x() * r, p.y() * r};
}

lmb::Modifiers LoupeMediaBoxWidget::toModifiers(Qt::KeyboardModifiers m) const {
    lmb::Modifiers out = lmb::Modifiers::None;
    bool ctrl = m.testFlag(Qt::ControlModifier);
    bool alt = m.testFlag(Qt::AltModifier);
    bool altGr = p_->altGrDown_ || m.testFlag(Qt::GroupSwitchModifier);
#ifdef Q_OS_WIN
    // Windows reports AltGr as Ctrl+Alt; the right Alt key tells them apart.
    if (ctrl && alt && (GetKeyState(VK_RMENU) & 0x8000) != 0) {
        altGr = true;
        ctrl = alt = false;
    }
#endif
    if (m.testFlag(Qt::ShiftModifier)) out |= lmb::Modifiers::Shift;
    if (ctrl) out |= lmb::Modifiers::Ctrl;
    if (alt) out |= lmb::Modifiers::Alt;
    if (altGr) out |= lmb::Modifiers::AltGr;
    return out;
}

int LoupeMediaBoxWidget::indexOf(const lmb::Layer& layer) const {
    const auto i = layer.index(); // position within its own group
    return i ? static_cast<int>(*i) : -1;
}

void LoupeMediaBoxWidget::syncViewport() {
    const double r = dpr();
    core_->setDevicePixelRatio(r); // scales the built-in panel
    core_->setViewportSize({static_cast<int>(std::lround(width() * r)), static_cast<int>(std::lround(height() * r))});
}

void LoupeMediaBoxWidget::syncInputMethod() {
    const bool on = core_->editing.textInput.get();
    if (testAttribute(Qt::WA_InputMethodEnabled) == on)
        return;
    setAttribute(Qt::WA_InputMethodEnabled, on);
    if (hasFocus())
        QGuiApplication::inputMethod()->update(Qt::ImEnabled | Qt::ImHints | Qt::ImCursorRectangle);
}

// the host's caret (editing.setTextCursor), else the last press
QRectF LoupeMediaBoxWidget::imeCursorRect() const {
    const lmb::RectF c = core_->editing.textCursorInWidget();
    if (c.isEmpty())
        return QRectF(p_->typingAt_.x(), p_->typingAt_.y() - 10, 1, 20);
    const double r = dpr();
    return QRectF(c.x / r, c.y / r, c.width / r, c.height / r);
}

QVariant LoupeMediaBoxWidget::inputMethodQuery(Qt::InputMethodQuery query) const {
    switch (query) {
    case Qt::ImEnabled: return core_->editing.textInput.get();
    case Qt::ImHints: return static_cast<int>(Qt::ImhMultiLine | Qt::ImhNoPredictiveText);
    case Qt::ImCursorRectangle: return imeCursorRect();
    case Qt::ImSurroundingText: return QString();
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition: return 0;
    default: return QWidget::inputMethodQuery(query);
    }
}

void LoupeMediaBoxWidget::paintEvent(QPaintEvent*) {
    syncInputMethod(); // (also when the host turned textInput on or off from elsewhere)
    if (core_->editing.textInput.get() && hasFocus()) { // the caret moved (typed, the view changed): the IME windows follow
        const QRectF c = imeCursorRect();
        if (c != p_->imeCursor_) {
            p_->imeCursor_ = c;
            QGuiApplication::inputMethod()->update(Qt::ImCursorRectangle);
        }
    }
    syncViewport(); // the DPR may have changed (window moved to another screen)
    const lmb::Size vp = core_->viewportSize();
    if (vp.isEmpty())
        return;
    if (p_->frame_.width() != vp.width || p_->frame_.height() != vp.height)
        p_->frame_ = QImage(vp.width, vp.height, QImage::Format_ARGB32_Premultiplied);
    p_->frame_.setDevicePixelRatio(dpr());
    core_->render({p_->frame_.bits(), p_->frame_.width(), p_->frame_.height(), static_cast<int>(p_->frame_.bytesPerLine())});
    QPainter p(this);
    p.drawImage(QPointF(0, 0), p_->frame_);
    drawMessages(p);
}

void LoupeMediaBoxWidget::drawMessages(QPainter& p) {
    const std::vector<lmb::StatusMessage> msgs = core_->messages();
    if (msgs.empty())
        return;
    p.setRenderHint(QPainter::Antialiasing);
    const QFontMetrics fm(font());
    const int pad = 8, gap = 6;
    const int lineH = fm.height() + 2 * pad;
    const int total = static_cast<int>(msgs.size()) * lineH + (static_cast<int>(msgs.size()) - 1) * gap;
    int y = (height() - total) / 2;
    for (const lmb::StatusMessage& m : msgs) {
        const QString text = fm.elidedText(QString::fromUtf8(m.text.c_str()), Qt::ElideMiddle, std::max(40, width() - 40));
        const int w = fm.horizontalAdvance(text) + 2 * pad;
        const QRectF box((width() - w) / 2.0, y, w, lineH);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 190));
        p.drawRoundedRect(box, 6, 6);
        p.setPen(QColor(255, 255, 255));
        p.drawText(box, Qt::AlignCenter, text);
        y += lineH + gap;
    }
}

void LoupeMediaBoxWidget::resizeEvent(QResizeEvent* event) {
    syncViewport();
    QWidget::resizeEvent(event);
}

void LoupeMediaBoxWidget::mousePressEvent(QMouseEvent* e) {
    hideFullscreenMenu(); // (a click into the picture closes the host's menus)
    const bool used = core_->processMousePress({toCore(e->position()), toButton(e->button()), toModifiers(e->modifiers())});
    p_->typingAt_ = e->position();
    syncInputMethod(); // (a text tool may have started typing)
    if (e->button() == Qt::RightButton)
        p_->rightClickUsed_ = used;
    if (used)
        e->accept();
    else
        QWidget::mousePressEvent(e);
}

void LoupeMediaBoxWidget::mouseDoubleClickEvent(QMouseEvent* e) {
    // Qt sends this instead of the second press
    const bool used = core_->processMouseDoubleClick({toCore(e->position()), toButton(e->button()), toModifiers(e->modifiers())});
    if (e->button() == Qt::RightButton)
        p_->rightClickUsed_ = used;
    if (used)
        e->accept();
    else
        QWidget::mouseDoubleClickEvent(e);
}

void LoupeMediaBoxWidget::contextMenuEvent(QContextMenuEvent* e) {
    // a right click that removed a marker must not open a context menu (of the host or a parent)
    if (e->reason() == QContextMenuEvent::Mouse && p_->rightClickUsed_) {
        p_->rightClickUsed_ = false;
        e->accept();
        return;
    }
    QWidget::contextMenuEvent(e);
}

void LoupeMediaBoxWidget::mouseMoveEvent(QMouseEvent* e) {
    if (core_->processMouseMove({toCore(e->position()), lmb::MouseButton::None, toModifiers(e->modifiers())}))
        e->accept();
    else
        QWidget::mouseMoveEvent(e);
}

void LoupeMediaBoxWidget::mouseReleaseEvent(QMouseEvent* e) {
    const bool used = core_->processMouseRelease({toCore(e->position()), toButton(e->button()), toModifiers(e->modifiers())});
    syncInputMethod();
    if (used)
        e->accept();
    else
        QWidget::mouseReleaseEvent(e);
}

void LoupeMediaBoxWidget::wheelEvent(QWheelEvent* e) {
    // Prefer the vertical wheel; Qt turns Shift+wheel into a horizontal delta on some platforms.
    const QPoint a = e->angleDelta();
    const double notches = (a.y() != 0 ? a.y() : a.x()) / 120.0;
    if (core_->processWheel({toCore(e->position()), notches, toModifiers(e->modifiers())}))
        e->accept();
    else
        QWidget::wheelEvent(e);
}

void LoupeMediaBoxWidget::leaveEvent(QEvent* e) {
    core_->processMouseLeave();
    QWidget::leaveEvent(e);
}

lmb::Key LoupeMediaBoxWidget::toKey(int k) {
    using K = lmb::Key;
    if ((k >= Qt::Key_A && k <= Qt::Key_Z) || (k >= Qt::Key_0 && k <= Qt::Key_9))
        return static_cast<K>(k); // same ASCII codes
    if (k >= Qt::Key_F1 && k <= Qt::Key_F12)
        return static_cast<K>(static_cast<int>(K::F1) + (k - Qt::Key_F1));
    switch (k) {
    case Qt::Key_Space: return K::Space;
    case Qt::Key_Plus: return K::Plus;
    case Qt::Key_Comma: return K::Comma;
    case Qt::Key_Minus: return K::Minus;
    case Qt::Key_Period: return K::Period;
    case Qt::Key_Escape: return K::Escape;
    case Qt::Key_Alt: return K::Alt;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return K::Tab;
    case Qt::Key_Backspace: return K::Backspace;
    case Qt::Key_Return:
    case Qt::Key_Enter: return K::Enter;
    case Qt::Key_Insert: return K::Insert;
    case Qt::Key_Delete: return K::Delete;
    case Qt::Key_Pause: return K::Pause;
    case Qt::Key_Home: return K::Home;
    case Qt::Key_End: return K::End;
    case Qt::Key_Left: return K::Left;
    case Qt::Key_Up: return K::Up;
    case Qt::Key_Right: return K::Right;
    case Qt::Key_Down: return K::Down;
    case Qt::Key_PageUp: return K::PageUp;
    case Qt::Key_PageDown: return K::PageDown;
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaPause:
    case Qt::Key_MediaTogglePlayPause: return K::MediaPlayPause;
    case Qt::Key_MediaStop: return K::MediaStop;
    case Qt::Key_MediaNext: return K::MediaNext;
    case Qt::Key_MediaPrevious: return K::MediaPrevious;
    case Qt::Key_VolumeUp: return K::VolumeUp;
    case Qt::Key_VolumeDown: return K::VolumeDown;
    case Qt::Key_VolumeMute: return K::VolumeMute;
    default: return K::Unknown;
    }
}

lmb::KeyEvent LoupeMediaBoxWidget::toKeyEvent(const QKeyEvent* e) const {
    lmb::KeyEvent k{toKey(e->key()), toModifiers(e->modifiers()), e->isAutoRepeat()};
    if (e->key() == Qt::Key_Backtab)
        k.modifiers |= lmb::Modifiers::Shift;
    return k;
}

bool LoupeMediaBoxWidget::event(QEvent* e) {
    if (e->type() == QEvent::Show && p_->contentPending_)
        applyContent(); // (shown before the event loop ran: the content is there at once)
    if (e->type() == QEvent::ShortcutOverride) {
        // a key the box uses goes to keyPressEvent instead of a shortcut of the window
        // (while the host's text tool types: every key but Tab, Ctrl+C and letters too)
        const lmb::KeyEvent k = toKeyEvent(static_cast<QKeyEvent*>(e));
        const bool typing = core_->editing.textInput.get() && static_cast<QKeyEvent*>(e)->key() != Qt::Key_Tab &&
                            static_cast<QKeyEvent*>(e)->key() != Qt::Key_Backtab;
        if (typing || (k.key != lmb::Key::Unknown && k.key != lmb::Key::Tab && core_->wantsKey(k))) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

bool LoupeMediaBoxWidget::eventFilter(QObject* watched, QEvent* e) {
    // dock area content: the pointer in it keeps the area open (the box gets no mouse events there)
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave) {
        for (int i = 0; i < 4; ++i)
            if (p_->docks_[i] && watched == p_->docks_[i])
                core_->processDockHover(static_cast<lmb::DockSide>(i), e->type() == QEvent::Enter);
    }
    if (e->type() == QEvent::FocusIn || e->type() == QEvent::FocusOut) {
        const int now = dockOf(QApplication::focusWidget());
        if (now != p_->focusDock_) {
            if (p_->focusDock_ >= 0)
                core_->processDockFocus(static_cast<lmb::DockSide>(p_->focusDock_), false);
            if (now >= 0)
                core_->processDockFocus(static_cast<lmb::DockSide>(now), true);
            p_->focusDock_ = now;
        }
    }
    // hotkeys.windowWide: keys of other widgets in this window, except text input
    if ((e->type() == QEvent::KeyPress || e->type() == QEvent::ShortcutOverride) && core_->hotkeys.windowWide && isVisible() &&
        !core_->editing.textInput.get()) { // (typing belongs to the box's own focus only)
        auto* w = qobject_cast<QWidget*>(watched);
        if (w && w != this && w->window() == window() && !w->testAttribute(Qt::WA_InputMethodEnabled) && w->isActiveWindow()) {
            const lmb::KeyEvent k = toKeyEvent(static_cast<QKeyEvent*>(e));
            if (k.key != lmb::Key::Unknown && k.key != lmb::Key::Tab && core_->wantsKey(k)) {
                if (e->type() == QEvent::ShortcutOverride) {
                    e->accept(); // the KeyPress follows (to w, filtered here)
                    return false;
                }
                core_->processKeyPress(k);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, e);
}

void LoupeMediaBoxWidget::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_AltGr)
        p_->altGrDown_ = true;
    const lmb::KeyEvent k = toKeyEvent(e);
    syncInputMethod();
    const bool typing = core_->editing.textInput.get();
    bool used = k.key != lmb::Key::Unknown && core_->processKeyPress(k);
    syncInputMethod(); // (Escape may have ended the typing)
    // (Ctrl or Alt alone: a shortcut, not text; Ctrl+Alt is AltGr on Windows)
    const bool ctrl = e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier), alt = e->modifiers() & Qt::AltModifier;
    if (typing && ctrl == alt && !e->text().isEmpty() && core_->processTextInput(e->text().toStdString()))
        used = true;
    if (used) {
        e->accept();
        return;
    }
    QWidget::keyPressEvent(e);
}

void LoupeMediaBoxWidget::inputMethodEvent(QInputMethodEvent* e) {
    if (!e->commitString().isEmpty() && core_->processTextInput(e->commitString().toStdString())) {
        e->accept();
        return;
    }
    QWidget::inputMethodEvent(e);
}

void LoupeMediaBoxWidget::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_AltGr)
        p_->altGrDown_ = false;
    const lmb::KeyEvent k{toKey(e->key()), toModifiers(e->modifiers()), e->isAutoRepeat()};
    if (k.key != lmb::Key::Unknown && core_->processKeyRelease(k)) {
        e->accept();
        return;
    }
    QWidget::keyReleaseEvent(e);
}

bool LoupeMediaBoxWidget::focusNextPrevChild(bool next) {
    // Qt asks here on Tab / Shift+Tab before keyPressEvent: the panel's controls come first
    if (hasFocus() && core_->processKeyPress({lmb::Key::Tab, next ? lmb::Modifiers::None : lmb::Modifiers::Shift, false}))
        return true;
    return QWidget::focusNextPrevChild(next);
}

void LoupeMediaBoxWidget::focusInEvent(QFocusEvent* e) {
    syncInputMethod();
    switch (e->reason()) {
    case Qt::TabFocusReason: core_->processFocusIn(lmb::FocusReason::Tab); break;
    case Qt::BacktabFocusReason: core_->processFocusIn(lmb::FocusReason::Backtab); break;
    case Qt::MouseFocusReason: core_->processFocusIn(lmb::FocusReason::Mouse); break;
    default: core_->processFocusIn(lmb::FocusReason::Other); break;
    }
    QWidget::focusInEvent(e);
}

void LoupeMediaBoxWidget::focusOutEvent(QFocusEvent* e) {
    p_->altGrDown_ = false;
    core_->processFocusOut();
    QWidget::focusOutEvent(e);
}

// ---- designer content ----

namespace {
// a property changed: build the content when the event loop runs (all properties are set then)
void schedule(LoupeMediaBoxWidget* w, bool& pending) {
    if (pending)
        return;
    pending = true;
    QTimer::singleShot(0, w, [w, flag = &pending] { // (the flag lives in the widget's Private, as long as w)
        if (*flag) // (else applyContent() ran meanwhile)
            w->applyContent();
    });
}
} // namespace

QString LoupeMediaBoxWidget::layerDefinitions() const { return p_->layerDefinitions_; }
void LoupeMediaBoxWidget::setLayerDefinitions(const QString& json) {
    p_->layerDefinitions_ = json;
    schedule(this, p_->contentPending_);
}
QString LoupeMediaBoxWidget::documentFile() const { return p_->documentFile_; }
void LoupeMediaBoxWidget::setDocumentFile(const QString& path) {
    p_->documentFile_ = path;
    schedule(this, p_->contentPending_);
}
QString LoupeMediaBoxWidget::layerBaseDirectory() const { return p_->layerBaseDirectory_; }
void LoupeMediaBoxWidget::setLayerBaseDirectory(const QString& directory) {
    p_->layerBaseDirectory_ = directory;
    schedule(this, p_->contentPending_);
}
QString LoupeMediaBoxWidget::syncWithName() const { return p_->syncWith_; }
void LoupeMediaBoxWidget::setSyncWithName(const QString& objectName) {
    p_->syncWith_ = objectName;
    schedule(this, p_->contentPending_);
}
void LoupeMediaBoxWidget::setDefaultBaseDirectory(const QString& directory) {
    p_->defaultBase_ = directory;
    if (p_->contentApplied_)
        schedule(this, p_->contentPending_);
}
QStringList LoupeMediaBoxWidget::contentWarnings() const { return p_->contentWarnings_; }

void LoupeMediaBoxWidget::applyContent() {
    p_->contentPending_ = false;
    QStringList warnings;
    auto add = [&](const std::vector<std::string>& lines) {
        for (const std::string& l : lines)
            warnings << QString::fromStdString(l);
    };
    const QDir fallback(p_->defaultBase_.isEmpty() ? QCoreApplication::applicationDirPath() : p_->defaultBase_);
    const QString base = p_->layerBaseDirectory_.isEmpty() ? fallback.absolutePath() : fallback.absoluteFilePath(p_->layerBaseDirectory_);
    const QString definitions = p_->layerDefinitions_.trimmed();
    if (definitions.isEmpty() && p_->documentFile_.isEmpty()) {
        if (p_->contentApplied_) // (emptied: its layers go)
            core_->layers.clear();
        p_->contentApplied_ = false;
    } else {
        if (!p_->documentFile_.isEmpty()) {
            const QString path = QDir(base).absoluteFilePath(p_->documentFile_);
            std::string error;
            std::vector<std::string> lines;
            bool ok = false;
            if (QFileInfo(path).suffix().compare(QStringLiteral("json"), Qt::CaseInsensitive) == 0) {
                QFile f(path);
                if (f.open(QIODevice::ReadOnly))
                    ok = core_->document.loadDescription(f.readAll().toStdString(), QFileInfo(path).absolutePath().toStdString(),
                                                         &error, &lines);
                else
                    error = path.toStdString() + ": " + f.errorString().toStdString();
            } else {
                ok = core_->document.load(path.toStdString(), &error, &lines);
            }
            add(lines);
            if (!ok)
                warnings << QString::fromStdString(error);
        }
        if (!definitions.isEmpty()) {
            const QString json = definitions.startsWith(u'[') ? QStringLiteral("{\"layers\": ") + definitions + u'}' : definitions;
            std::string error;
            std::vector<std::string> lines;
            if (!core_->document.loadDescription(json.toStdString(), base.toStdString(), &error, &lines))
                warnings << QStringLiteral("layerDefinitions: ") + QString::fromStdString(error);
            add(lines);
        }
        p_->contentApplied_ = true;
    }
    // the sync: another box of the window by its name
    LoupeMediaBoxWidget* other = nullptr;
    if (!p_->syncWith_.isEmpty()) {
        QWidget* top = window();
        other = top->objectName() == p_->syncWith_ ? qobject_cast<LoupeMediaBoxWidget*>(top)
                                                    : top->findChild<LoupeMediaBoxWidget*>(p_->syncWith_);
        if (!other || other == this) {
            warnings << QStringLiteral("syncWithName: no other LoupeMediaBoxWidget named \"%1\" in the window").arg(p_->syncWith_);
            other = nullptr;
        }
    }
    if (other) {
        core_->syncWith(*other->core_);
        p_->syncedByProperty_ = true;
    } else if (p_->syncedByProperty_) { // (only what this property did: a sync made in code stays)
        core_->unsync();
        p_->syncedByProperty_ = false;
    }
    p_->contentWarnings_ = warnings;
}

} // namespace lmb::qt
