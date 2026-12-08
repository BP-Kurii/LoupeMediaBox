// Tests for the Qt6 adapter. They run headless (QT_QPA_PLATFORM=offscreen)
// and send real Qt events to the widget.

#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <cstdio>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QWheelEvent>

#include "lmb/qt/loupe_media_box_widget.h"
#include <QVBoxLayout>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QKeyEvent>
#include "lmbtest.h"

using lmb::qt::LoupeMediaBoxWidget;

namespace {

void sendMouse(QWidget& w, QEvent::Type type, QPointF pos, Qt::MouseButton button, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QMouseEvent e(type, pos, w.mapToGlobal(pos), button, buttons, mods);
    QCoreApplication::sendEvent(&w, &e);
}

void sendWheel(QWidget& w, QPointF pos, int angle, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QWheelEvent e(pos, w.mapToGlobal(pos), QPoint(), QPoint(0, angle), Qt::NoButton, mods, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&w, &e);
}

lmb::Image solid(int w, int h, lmb::Color c) {
    lmb::Image img(w, h);
    img.fill(c);
    return img;
}

// Widget with one layer, shown, view at factor 1 / offset 0.
struct Shown {
    LoupeMediaBoxWidget w;
    explicit Shown(lmb::Image img, QSize size = {200, 100}) {
        w.zoom.fitOnLoad = false;
        w.layers.add().setImage(std::move(img));
        w.resize(size);
        w.show();
        QCoreApplication::processEvents();
    }
    double dpr() const { return w.devicePixelRatioF(); }
};

} // namespace

TEST_CASE("qt: the core viewport follows the widget size (device pixels)") {
    Shown s(solid(10, 10, lmb::Color::fromRgb(1, 2, 3)), {300, 200});
    const lmb::Size vp = s.w.box().viewportSize();
    CHECK_EQ(vp.width, static_cast<int>(300 * s.dpr()));
    CHECK_EQ(vp.height, static_cast<int>(200 * s.dpr()));
    s.w.resize(120, 90);
    QCoreApplication::processEvents();
    CHECK_EQ(s.w.box().viewportSize().width, static_cast<int>(120 * s.dpr()));
}

TEST_CASE("qt: the spec-style shortcuts reach the core") {
    LoupeMediaBoxWidget w;
    w.zoom.offsetX = 10.0;
    CHECK_EQ(w.box().zoom.offsetX.get(), 10.0);
    w.backgroundColor = lmb::Color::fromHex(0x123456);
    CHECK(w.box().backgroundColor.get() == lmb::Color::fromHex(0x123456));
}

TEST_CASE("qt: the wheel zooms and respects the configured modifiers") {
    Shown s(solid(50, 40, lmb::Color::fromRgb(200, 0, 0)));
    int zoomSignals = 0;
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onZoomChange, [&](double) { ++zoomSignals; });

    sendWheel(s.w, {20, 20}, 120);
    CHECK_NEAR(s.w.zoom.factor.get(), 1.25, 1e-12);
    CHECK_EQ(zoomSignals, 1);

    s.w.zoom.wheelModifiers = lmb::Modifiers::Ctrl;
    sendWheel(s.w, {20, 20}, 120);
    CHECK_NEAR(s.w.zoom.factor.get(), 1.25, 1e-12);
    sendWheel(s.w, {20, 20}, -120, Qt::ControlModifier);
    CHECK_NEAR(s.w.zoom.factor.get(), 1.0, 1e-12);
    CHECK_EQ(zoomSignals, 2);
}

TEST_CASE("qt: dragging pans and switches the cursor") {
    Shown s(solid(50, 40, lmb::Color::fromRgb(0, 200, 0)));
    sendMouse(s.w, QEvent::MouseButtonPress, {10, 10}, Qt::LeftButton, Qt::LeftButton);
    CHECK(s.w.cursor().shape() == Qt::ClosedHandCursor);
    sendMouse(s.w, QEvent::MouseMove, {30, 25}, Qt::NoButton, Qt::LeftButton);
    CHECK_NEAR(s.w.zoom.offsetX.get(), 20.0 * s.dpr(), 1e-9);
    CHECK_NEAR(s.w.zoom.offsetY.get(), 15.0 * s.dpr(), 1e-9);
    sendMouse(s.w, QEvent::MouseButtonRelease, {30, 25}, Qt::LeftButton, Qt::NoButton);
    CHECK(s.w.cursor().shape() == Qt::ArrowCursor);
}

TEST_CASE("qt: onMouseMove reports logical widget and image coordinates") {
    Shown s(solid(50, 40, lmb::Color::fromRgb(0, 0, 200)));
    QPointF widgetPos, imagePos;
    bool inside = false;
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onMouseMove, [&](QPointF w, QPointF i, bool in) {
        widgetPos = w;
        imagePos = i;
        inside = in;
    });
    sendMouse(s.w, QEvent::MouseMove, {12, 7}, Qt::NoButton, Qt::NoButton);
    CHECK_NEAR(widgetPos.x(), 12.0, 1e-9);
    CHECK_NEAR(imagePos.x(), 12.0 * s.dpr(), 1e-9);
    CHECK_NEAR(imagePos.y(), 7.0 * s.dpr(), 1e-9);
    CHECK(inside);
}

TEST_CASE("qt: edit events and the pixel change as signals (logical widget position)") {
    Shown s(solid(50, 40, lmb::Color::fromRgb(0, 0, 200)));
    s.w.box().editing.enabled = true;
    std::vector<lmb::EditEvent> presses;
    int releases = 0, changedIndex = -1;
    QRect changed;
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onEditPress, [&](const lmb::EditEvent& e) { presses.push_back(e); });
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onEditRelease, [&](const lmb::EditEvent&) { ++releases; });
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onLayerPixelsChange, [&](int i, QRect r) {
        changedIndex = i;
        changed = r;
    });
    sendMouse(s.w, QEvent::MouseButtonPress, {12, 7}, Qt::LeftButton, Qt::LeftButton);
    sendMouse(s.w, QEvent::MouseButtonRelease, {12, 7}, Qt::LeftButton, Qt::NoButton);
    REQUIRE(presses.size() == 1);
    CHECK_NEAR(presses[0].widget.x, 12.0, 1e-9);
    CHECK_NEAR(presses[0].image.x, 12.0 * s.dpr(), 1e-9);
    CHECK(releases == 1);
    CHECK_EQ(s.w.zoom.offsetX.get(), 0.0); // (no pan while editing)
    lmb::Layer& l = s.w.layers[0];
    REQUIRE(l.lockPixels() != nullptr);
    l.unlockPixels({2, 3, 4, 5});
    CHECK(changedIndex == 0 && changed == QRect(2, 3, 4, 5));
}

TEST_CASE("qt: the widget paints the rendered view") {
    Shown s(solid(50, 50, lmb::Color::fromRgb(255, 0, 0)), {100, 100});
    s.w.backgroundColor = lmb::Color::fromHex(0x0000FF);
    const QImage shot = s.w.grab().toImage();
    REQUIRE(!shot.isNull());
    const double r = s.dpr();
    CHECK(shot.pixelColor(static_cast<int>(10 * r), static_cast<int>(10 * r)) == QColor(255, 0, 0));
    CHECK(shot.pixelColor(static_cast<int>(80 * r), static_cast<int>(80 * r)) == QColor(0, 0, 255));
}

TEST_CASE("qt: layer signals carry the layer index") {
    LoupeMediaBoxWidget w;
    int added = -1, failed = -1;
    QString message;
    QObject::connect(&w, &LoupeMediaBoxWidget::onLayerAdd, [&](int i) { added = i; });
    QObject::connect(&w, &LoupeMediaBoxWidget::onMediaError, [&](int i, const QString& m) {
        failed = i;
        message = m;
    });
    w.layers.add();
    CHECK_EQ(added, 0);
    CHECK(!w.addLayerFromFile(QStringLiteral("/no/such/file.png")));
    CHECK_EQ(added, 1);
    CHECK_EQ(failed, 1);
    CHECK(message.startsWith(QStringLiteral("cannot open file")));
}

TEST_CASE("qt: cancelable signals stop the action") {
    Shown s(solid(50, 40, lmb::Color::fromRgb(1, 2, 3)));
    QObject::connect(&s.w, &LoupeMediaBoxWidget::onBeforeZoomChange, [](double f, lmb::Cancelable* c) {
        if (f > 1.0)
            c->cancel();
    });
    sendWheel(s.w, {20, 20}, 120);
    CHECK_EQ(s.w.zoom.factor.get(), 1.0);
    sendWheel(s.w, {20, 20}, -120); // zooming out is allowed
    CHECK_NEAR(s.w.zoom.factor.get(), 0.8, 1e-12);

    QObject::connect(&s.w, &LoupeMediaBoxWidget::onBeforeLayerRemove, [](int, lmb::Cancelable* c) { c->cancel(); });
    CHECK(!s.w.layers.remove(0));
    CHECK_EQ(s.w.layers.count(), std::size_t{1});
}

TEST_CASE("qt: load errors are drawn as a message box in the view") {
    LoupeMediaBoxWidget w;
    w.backgroundColor = lmb::Color::fromHex(0x0000FF);
    w.resize(300, 120);
    w.show();
    w.addLayerFromFile(QStringLiteral("/no/such/Grüße.png"));
    QCoreApplication::processEvents();
    const QImage shot = w.grab().toImage();
    const double r = w.devicePixelRatioF();
    // the center row crosses the dark message box with white text; the corner is background
    int nonBlue = 0;
    for (int x = 0; x < shot.width(); ++x)
        if (shot.pixelColor(x, static_cast<int>(60 * r)) != QColor(0, 0, 255))
            ++nonBlue;
    CHECK(nonBlue > 50);
    CHECK(shot.pixelColor(2, 2) == QColor(0, 0, 255));
    w.box().showMessages = false;
    const QImage clean = w.grab().toImage();
    CHECK(clean.pixelColor(clean.width() / 2, static_cast<int>(60 * r)) == QColor(0, 0, 255));
}

TEST_CASE("qt: QImage conversion round trip") {
    QImage q(3, 2, QImage::Format_ARGB32);
    q.fill(QColor(10, 20, 30, 255));
    q.setPixelColor(1, 1, QColor(200, 100, 50, 128));
    const lmb::Image img = LoupeMediaBoxWidget::fromQImage(q);
    REQUIRE(img.size() == (lmb::Size{3, 2}));
    CHECK(img.pixelColor(0, 0) == lmb::Color::fromRgb(10, 20, 30));
    const QImage back = LoupeMediaBoxWidget::toQImage(img);
    CHECK(back.pixelColor(0, 0) == QColor(10, 20, 30));
    const QColor half = back.pixelColor(1, 1);
    CHECK_EQ(half.alpha(), 128);
    CHECK_NEAR(half.red(), 200, 2);
}

int main(int argc, char** argv) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    return lmbtest::runAll(argc, argv);
}

TEST_CASE("qt: playback runs on the widget's timer and emits the Qt signals") {
    lmb::qt::LoupeMediaBoxWidget w;
    w.resize(200, 150);
    REQUIRE(w.addLayerFromFile(QString::fromUtf8(LMB_TEST_DATA_DIR "/gif/anim_keep.gif")));
    int plays = 0, updates = 0, ends = 0;
    QObject::connect(&w, &lmb::qt::LoupeMediaBoxWidget::onPlay, [&] { ++plays; });
    QObject::connect(&w, &lmb::qt::LoupeMediaBoxWidget::onTimeUpdate, [&](double) { ++updates; });
    QObject::connect(&w, &lmb::qt::LoupeMediaBoxWidget::onMediaEnd, [&] { ++ends; });
    w.controlPanel.play();
    CHECK_EQ(plays, 1);
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 300)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(w.controlPanel.currentTime > 0.1);
    CHECK(updates > 3);
    while (w.controlPanel.isPlaying() && timer.elapsed() < 3000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK_EQ(ends, 1); // 0.6 s animation, no repeat
}

TEST_CASE("qt: the built-in panel fades in and its play button works") {
    lmb::qt::LoupeMediaBoxWidget w;
    w.resize(640, 400);
    w.show();
    int shown = 0, plays = 0;
    QObject::connect(&w, &lmb::qt::LoupeMediaBoxWidget::onControlPanelVisibilityChange, [&](bool s) { shown += s ? 1 : -1; });
    QObject::connect(&w, &lmb::qt::LoupeMediaBoxWidget::onPlay, [&] { ++plays; });
    REQUIRE(w.addLayerFromFile(QString::fromUtf8(LMB_TEST_DATA_DIR "/gif/anim_keep.gif")));
    CHECK_EQ(shown, 1);
    CHECK(w.box().devicePixelRatio() == w.devicePixelRatioF());
    QElapsedTimer timer;
    timer.start();
    while (w.box().needsTick() && timer.elapsed() < 2000) // the fade runs on the widget's timer
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    CHECK(!w.box().needsTick());
    // the play button: centered, 45 px below the panel top (68 px high, 8 px margin)
    const QPointF play(320, 400 - 8 - 68 + 45);
    QMouseEvent press(QEvent::MouseButtonPress, play, w.mapToGlobal(play), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, play, w.mapToGlobal(play), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&w, &press);
    QCoreApplication::sendEvent(&w, &release);
    CHECK_EQ(plays, 1);
    w.controlPanel.pause();
}

TEST_CASE("qt: fullscreen makes a child its own window and puts it back") {
    QWidget parent;
    auto* layout = new QVBoxLayout(&parent);
    auto* w = new lmb::qt::LoupeMediaBoxWidget;
    layout->addWidget(w);
    parent.resize(400, 300);
    parent.show();
    QCoreApplication::processEvents();
    int changes = 0;
    QObject::connect(w, &lmb::qt::LoupeMediaBoxWidget::onFullscreenChange, [&](bool) { ++changes; });
    w->box().enterFullscreen();
    QCoreApplication::processEvents();
    CHECK(w->isWindow());
    CHECK(w->parentWidget() == &parent);
    // Escape leaves it
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &esc);
    QCoreApplication::processEvents();
    CHECK(!w->box().fullscreen);
    CHECK(!w->isWindow());
    CHECK(w->isVisible());
    CHECK(layout->indexOf(w) == 0);
    CHECK_EQ(changes, 2);
}

TEST_CASE("qt: Tab walks into the panel, through its controls and on to the next widget") {
    QWidget window;
    auto* layout = new QVBoxLayout(&window);
    auto* before = new QLineEdit;
    auto* w = new lmb::qt::LoupeMediaBoxWidget;
    auto* after = new QLineEdit;
    layout->addWidget(before);
    layout->addWidget(w);
    layout->addWidget(after);
    window.resize(640, 480);
    window.show();
    window.activateWindow();
    REQUIRE(w->addLayerFromFile(QString::fromUtf8(LMB_TEST_DATA_DIR "/gif/anim_keep.gif")));
    QCoreApplication::processEvents();
    before->setFocus(Qt::OtherFocusReason);
    QCoreApplication::processEvents();
    auto tab = [](QWidget* target, bool back) {
        QKeyEvent e(QEvent::KeyPress, back ? Qt::Key_Backtab : Qt::Key_Tab, back ? Qt::ShiftModifier : Qt::NoModifier);
        QCoreApplication::sendEvent(target, &e);
        QCoreApplication::processEvents();
    };
    tab(before, false);
    REQUIRE(w->hasFocus());
    // inside the panel: 10 controls (timeline, [, ], stop, prev, play, next, repeat, speed, fullscreen; no
    // audio: no mute/volume) -> 9 more Tabs stay in the box, the 10th leaves
    int inside = 0;
    while (w->hasFocus() && inside < 20) {
        tab(w, false);
        ++inside;
    }
    CHECK_EQ(inside, 10);
    CHECK(after->hasFocus());
    // back: Shift+Tab from the next widget lands on the last control
    tab(after, true);
    CHECK(w->hasFocus());
    // keys reach the core: Escape leaves the panel, Space on the play button plays
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &esc);
    CHECK(esc.isAccepted());
    w->box().processFocusIn(lmb::FocusReason::Tab); // timeline
    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &space);
    CHECK(w->controlPanel.isPlaying());
    w->controlPanel.pause();
}

TEST_CASE("qt: Ctrl+click places a marker, Ctrl+right click removes it without a context menu") {
    // a parent with a context menu policy: it must not see the right click the core used
    QWidget parent;
    int parentMenus = 0;
    struct MenuWatcher : QObject {
        int* count;
        explicit MenuWatcher(int* c) : count(c) {}
        bool eventFilter(QObject*, QEvent* e) override {
            if (e->type() == QEvent::ContextMenu)
                ++*count;
            return false;
        }
    } watcher(&parentMenus);
    parent.installEventFilter(&watcher);
    auto* w = new LoupeMediaBoxWidget(&parent);
    w->zoom.fitOnLoad = false;
    w->layers.add().setImage(solid(100, 80, lmb::Color::fromRgb(90, 90, 90)));
    parent.resize(200, 100);
    w->resize(200, 100);
    parent.show();
    QCoreApplication::processEvents();
    int added = -1, removed = -1;
    QObject::connect(w, &LoupeMediaBoxWidget::onMarkerAdd, [&](int i) { added = i; });
    QObject::connect(w, &LoupeMediaBoxWidget::onMarkerRemove, [&](int i) { removed = i; });
    w->markers.enabled = true;
    const QPointF p(30, 20);
    sendMouse(*w, QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton, Qt::ControlModifier);
    sendMouse(*w, QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton, Qt::ControlModifier);
    REQUIRE(w->markers.count() == 1);
    CHECK_EQ(added, 0);
    CHECK_NEAR(w->markers[0].x.get(), 30 * w->devicePixelRatioF(), 1e-9); // the core works in device pixels
    sendMouse(*w, QEvent::MouseButtonPress, p, Qt::RightButton, Qt::RightButton, Qt::ControlModifier);
    sendMouse(*w, QEvent::MouseButtonRelease, p, Qt::RightButton, Qt::NoButton, Qt::ControlModifier);
    QContextMenuEvent menu(QContextMenuEvent::Mouse, p.toPoint(), w->mapToGlobal(p.toPoint()), Qt::ControlModifier);
    QCoreApplication::sendEvent(w, &menu);
    CHECK_EQ(removed, 0);
    CHECK(w->markers.isEmpty());
    CHECK_EQ(parentMenus, 0);
    // a right click the core didn't use: the parent gets its menu
    sendMouse(*w, QEvent::MouseButtonPress, p, Qt::RightButton, Qt::RightButton);
    sendMouse(*w, QEvent::MouseButtonRelease, p, Qt::RightButton, Qt::NoButton);
    QContextMenuEvent menu2(QContextMenuEvent::Mouse, p.toPoint(), w->mapToGlobal(p.toPoint()));
    QCoreApplication::sendEvent(w, &menu2);
    CHECK_EQ(parentMenus, 1);
}

#ifdef LMB_HAVE_QTEST
#include <QAction>
#include <QPushButton>
#include <QTest>

TEST_CASE("qt: the box's hotkeys come before the window's shortcuts; windowWide takes the window's keys") {
    QWidget win;
    auto* layout = new QVBoxLayout(&win);
    auto* w = new LoupeMediaBoxWidget;
    auto* button = new QPushButton(QStringLiteral("button"));
    auto* edit = new QLineEdit;
    layout->addWidget(w);
    layout->addWidget(button);
    layout->addWidget(edit);
    int shortcutHits = 0;
    auto* action = new QAction(&win);
    action->setShortcut(QKeySequence(Qt::Key_Plus));
    win.addAction(action);
    QObject::connect(action, &QAction::triggered, [&] { ++shortcutHits; });
    w->zoom.fitOnLoad = false;
    w->layers.add().setImage(solid(100, 80, lmb::Color::fromRgb(5, 5, 5)));
    win.resize(300, 300);
    win.show();
    win.activateWindow();
    QCoreApplication::processEvents();
    // the box has the focus: '+' zooms (the box), the window's shortcut stays quiet
    w->setFocus();
    QTest::keyClick(w, Qt::Key_Plus);
    CHECK_NEAR(w->zoom.factor.get(), 1.25, 1e-12);
    CHECK_EQ(shortcutHits, 0);
    // a key the box doesn't use goes on as usual
    QTest::keyClick(w, Qt::Key_Q);
    // another widget has the focus: the shortcut
    button->setFocus();
    QTest::keyClick(button, Qt::Key_Plus);
    CHECK_EQ(shortcutHits, 1);
    CHECK_NEAR(w->zoom.factor.get(), 1.25, 1e-12);
    // windowWide: the box takes it, but not from a text field
    w->hotkeys.windowWide = true;
    QTest::keyClick(button, Qt::Key_Plus);
    CHECK_NEAR(w->zoom.factor.get(), 1.25 * 1.25, 1e-12);
    CHECK_EQ(shortcutHits, 1);
    edit->setFocus();
    QTest::keyClick(edit, Qt::Key_Plus);
    CHECK_NEAR(w->zoom.factor.get(), 1.25 * 1.25, 1e-12);
    CHECK(edit->text() == QStringLiteral("+"));
}

TEST_CASE("qt: editing.textInput sends the keys and the typed text to the host, before the window's shortcuts") {
    QWidget win;
    auto* layout = new QVBoxLayout(&win);
    auto* w = new LoupeMediaBoxWidget;
    auto* button = new QPushButton(QStringLiteral("button"));
    layout->addWidget(w);
    layout->addWidget(button);
    int shortcutHits = 0;
    auto* action = new QAction(&win);
    action->setShortcut(QKeySequence(QStringLiteral("Ctrl+C")));
    win.addAction(action);
    QObject::connect(action, &QAction::triggered, [&] { ++shortcutHits; });
    w->layers.add().setImage(solid(100, 80, lmb::Color::fromRgb(5, 5, 5)));
    win.resize(300, 300);
    win.show();
    win.activateWindow();
    QCoreApplication::processEvents();
    w->setFocus();
    QString typed;
    std::vector<lmb::Key> keys;
    QObject::connect(w, &LoupeMediaBoxWidget::onEditText, [&](const QString& t) { typed += t; });
    QObject::connect(w, &LoupeMediaBoxWidget::onEditKey, [&](const lmb::KeyEvent& e) { keys.push_back(e.key); });
    w->box().editing.textInput = true;
    w->repaint(); // (the widget turns the input method on like a text field: before the first key)
    CHECK(w->testAttribute(Qt::WA_InputMethodEnabled));
    CHECK(static_cast<QWidget*>(w)->inputMethodQuery(Qt::ImEnabled).toBool());
    const double zoom = w->zoom.factor.get();
    QTest::keyClicks(w, QStringLiteral("H"));
    QKeyEvent umlaut(QEvent::KeyPress, Qt::Key_Adiaeresis, Qt::NoModifier, QStringLiteral("ä")); // (keyClicks is ASCII only)
    QCoreApplication::sendEvent(w, &umlaut);
    QTest::keyClicks(w, QStringLiteral(" +"));
    CHECK(typed == QStringLiteral("Hä +"));
    CHECK_NEAR(w->zoom.factor.get(), zoom, 1e-12); // ('+' is text now, not zoom in)
    QTest::keyClick(w, Qt::Key_Backspace);
    QTest::keyClick(w, Qt::Key_C, Qt::ControlModifier);
    CHECK_EQ(shortcutHits, 0); // (the host's text tool gets Ctrl+C)
    REQUIRE(keys.size() >= 2);
    CHECK(keys[keys.size() - 2] == lmb::Key::Backspace);
    CHECK(keys.back() == lmb::Key::C);
    CHECK(typed == QStringLiteral("Hä +")); // (no control characters)
    // the input method (composed text)
    QInputMethodEvent ime;
    ime.setCommitString(QStringLiteral("日本"));
    QCoreApplication::sendEvent(w, &ime);
    CHECK(typed == QStringLiteral("Hä +日本"));
    // windowWide never types from other widgets
    w->hotkeys.windowWide = true;
    button->setFocus();
    QTest::keyClick(button, Qt::Key_C, Qt::ControlModifier);
    CHECK_EQ(shortcutHits, 1);
    // off again: the hotkeys
    w->box().editing.textInput = false;
    w->repaint();
    CHECK(!w->testAttribute(Qt::WA_InputMethodEnabled));
    w->setFocus();
    QTest::keyClick(w, Qt::Key_Plus);
    CHECK(w->zoom.factor.get() > zoom);
    CHECK(typed == QStringLiteral("Hä +日本"));
}
#endif

TEST_CASE("qt: fullscreen goes to the chosen monitor, and moves when the choice changes") {
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.size() < 2) {
        std::printf("    (one monitor only: run with QT_QPA_PLATFORM=offscreen:configfile=tests/qt/two_screens.json)\n");
        return;
    }
    QWidget parent;
    auto* w = new LoupeMediaBoxWidget(&parent);
    parent.setGeometry(screens[0]->geometry().adjusted(50, 50, -400, -300));
    parent.show();
    QCoreApplication::processEvents();
    int changes = -2;
    QObject::connect(w, &LoupeMediaBoxWidget::onFullscreenScreenChange, [&](int s) { changes = s; });
    w->box().fullscreenScreen = 1;
    CHECK_EQ(changes, 1);
    w->box().fullscreen = true;
    QCoreApplication::processEvents();
    CHECK(w->geometry() == screens[1]->geometry());
    w->box().fullscreenScreen = 0; // while fullscreen: over to the other monitor
    QCoreApplication::processEvents();
    CHECK(w->geometry() == screens[0]->geometry());
    w->box().fullscreen = false;
    QCoreApplication::processEvents();
    CHECK(w->parentWidget() == &parent && !w->isWindow());
    w->box().fullscreenScreen = 7; // no such monitor: the widget's own
    w->box().fullscreen = true;
    QCoreApplication::processEvents();
    CHECK(w->geometry() == w->screen()->geometry());
    w->box().fullscreen = false;
    w->box().fullscreenScreen = -5;
    CHECK_EQ(w->box().fullscreenScreen.get(), -1);
}

#include <QLabel>

TEST_CASE("qt: dock widgets slide in at the edge, stay while hovered, and a custom control panel replaces the built-in one") {
    LoupeMediaBoxWidget w;
    w.zoom.fitOnLoad = false;
    w.layers.add().setImage(solid(100, 80, lmb::Color::fromRgb(5, 5, 5)));
    w.resize(600, 400);
    w.show();
    QCoreApplication::processEvents();
    const double r = w.devicePixelRatioF();
    auto* tools = new QLabel(QStringLiteral("tools"));
    tools->setMinimumWidth(150);
    tools->resize(150, 100);
    w.setDockWidget(lmb::DockSide::Left, tools);
    CHECK(tools->parentWidget() == &w);
    CHECK(w.docks.left.enabled);
    CHECK(!tools->isVisible());
    w.docks.left.size = 150;
    auto spin = [&](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    };
    sendMouse(w, QEvent::MouseMove, QPointF(2, 200), Qt::NoButton, Qt::NoButton); // at the left edge
    spin(300);
    CHECK(tools->isVisible());
    CHECK(tools->geometry() == QRect(0, 0, qRound(150 * r / r), 400));
    // into the tool window: the box gets a leave, the widget an enter
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(&w, &leave);
    QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(10, 10));
    QCoreApplication::sendEvent(tools, &enter);
    spin(900);
    CHECK(tools->isVisible()); // hovered: stays
    QEvent leaveTools(QEvent::Leave);
    QCoreApplication::sendEvent(tools, &leaveTools);
    spin(900);
    CHECK(!tools->isVisible()); // gone after the delay
    // pinned: always visible, fit uses the rest
    w.docks.left.mode = lmb::DockMode::Pinned;
    QCoreApplication::processEvents();
    CHECK(tools->isVisible());
    w.zoom.zoomFit();
    CHECK(w.zoom.offsetX.get() >= 150 * r);
    w.setDockWidget(lmb::DockSide::Left, nullptr);
    CHECK(!w.docks.left.enabled);
    CHECK(tools->parentWidget() == nullptr);
    delete tools;

    // a custom control panel with media
    auto* panel = new QLabel(QStringLiteral("my panel"));
    panel->resize(600, 50);
    w.setCustomControlPanel(panel);
    CHECK(w.docks.bottom.role == lmb::DockRole::ControlPanel);
    REQUIRE(w.addLayerFromFile(QString::fromUtf8(LMB_TEST_DATA_DIR "/gif/anim_keep.gif")));
    spin(400);
    CHECK(panel->isVisible());
    CHECK(panel->geometry().bottom() == 399);
    CHECK(!w.controlPanel.isShown()); // the built-in one stepped back
}

#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>

TEST_CASE("qt: Alt tapped in fullscreen shows the main window's menus over the box (the same actions)") {
    QMainWindow main;
    QMenu* file = main.menuBar()->addMenu(QStringLiteral("File"));
    QAction* open = file->addAction(QStringLiteral("Open"));
    auto* w = new LoupeMediaBoxWidget;
    main.setCentralWidget(w);
    main.resize(400, 300);
    main.show();
    QCoreApplication::processEvents();
    int requests = 0;
    QObject::connect(w, &LoupeMediaBoxWidget::onFullscreenMenuRequest, [&] { ++requests; });
    w->box().enterFullscreen();
    QCoreApplication::processEvents();
    REQUIRE(w->isWindow());
    auto altTap = [&] {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Alt, Qt::AltModifier);
        QCoreApplication::sendEvent(w, &press);
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &release);
        QCoreApplication::processEvents();
    };
    altTap();
    CHECK_EQ(requests, 1);
    QMenuBar* shown = w->findChild<QMenuBar*>();
    REQUIRE(shown != nullptr);
    CHECK(shown->isVisible());
    REQUIRE(shown->actions().size() == 1);
    CHECK(shown->actions()[0]->menu() == file);
    CHECK(file->actions().contains(open)); // (still the host's menu)
    altTap(); // again: away
    CHECK(!shown->isVisible());
    altTap();
    CHECK(shown->isVisible());
    w->box().exitFullscreen(); // leaving fullscreen hides it too
    QCoreApplication::processEvents();
    CHECK(!shown->isVisible());
    CHECK(main.menuBar()->actions().size() == 1); // the host's menu bar is untouched
}
