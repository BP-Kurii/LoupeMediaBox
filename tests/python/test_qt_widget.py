"""Tests of the PySide6 widget (headless). Skipped when PySide6 is missing."""
import os
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

try:
    from PySide6.QtCore import QPoint, QPointF, Qt
    from PySide6.QtGui import QColor, QMouseEvent, QWheelEvent
    from PySide6.QtWidgets import QApplication
    HAVE_PYSIDE = True
except ImportError:  # pragma: no cover
    HAVE_PYSIDE = False

import loupemediabox as lmb


def solid(w, h, r, g, b):
    return bytes([b, g, r, 255]) * (w * h)


@unittest.skipUnless(HAVE_PYSIDE, "PySide6 not installed")
class QtWidgetTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from loupemediabox.qt import LoupeMediaBoxWidget
        cls.Widget = LoupeMediaBoxWidget
        cls.app = QApplication.instance() or QApplication([])

    def shown(self, w=50, h=40, size=(200, 100), color=(255, 0, 0)):
        widget = self.Widget()
        widget.zoom.fitOnLoad = False
        widget.layers.add().setImage(w, h, solid(w, h, *color))
        widget.resize(*size)
        widget.show()
        QApplication.processEvents()
        self.addCleanup(widget.close)
        return widget

    def send_mouse(self, w, kind, pos, button, buttons, mods=None):
        # (no Qt default here: without PySide6 the class body must still load to be skipped)
        mods = Qt.NoModifier if mods is None else mods
        p = QPointF(*pos)
        QApplication.sendEvent(w, QMouseEvent(kind, p, w.mapToGlobal(p), button, buttons, mods))

    def send_wheel(self, w, pos, angle, mods=None):
        mods = Qt.NoModifier if mods is None else mods
        p = QPointF(*pos)
        e = QWheelEvent(p, w.mapToGlobal(p), QPoint(), QPoint(0, angle), Qt.NoButton, mods, Qt.NoScrollPhase, False)
        QApplication.sendEvent(w, e)

    def test_viewport_follows_widget(self):
        w = self.shown(size=(300, 200))
        r = w.devicePixelRatioF()
        self.assertEqual(w.box.viewportSize(), (round(300 * r), round(200 * r)))

    def test_spec_style_shortcuts(self):
        w = self.Widget()
        w.zoom.offsetX = 10
        self.assertEqual(w.box.zoom.offsetX, 10.0)
        w.backgroundColor = lmb.Color.fromHex(0x123456)
        self.assertEqual(w.box.backgroundColor, lmb.Color.fromHex(0x123456))

    def test_wheel_zoom_and_modifiers(self):
        w = self.shown()
        got = []
        w.onZoomChange.connect(got.append)
        self.send_wheel(w, (20, 20), 120)
        self.assertAlmostEqual(w.zoom.factor, 1.25)
        w.zoom.wheelModifiers = lmb.Modifiers.Ctrl
        self.send_wheel(w, (20, 20), 120)
        self.assertAlmostEqual(w.zoom.factor, 1.25)
        self.send_wheel(w, (20, 20), -120, Qt.ControlModifier)
        self.assertAlmostEqual(w.zoom.factor, 1.0)
        self.assertEqual(len(got), 2)

    def test_drag_pans_and_sets_cursor(self):
        w = self.shown()
        self.send_mouse(w, QMouseEvent.MouseButtonPress, (10, 10), Qt.LeftButton, Qt.LeftButton)
        self.assertEqual(w.cursor().shape(), Qt.ClosedHandCursor)
        self.send_mouse(w, QMouseEvent.MouseMove, (30, 25), Qt.NoButton, Qt.LeftButton)
        r = w.devicePixelRatioF()
        self.assertAlmostEqual(w.zoom.offsetX, 20 * r)
        self.assertAlmostEqual(w.zoom.offsetY, 15 * r)
        self.send_mouse(w, QMouseEvent.MouseButtonRelease, (30, 25), Qt.LeftButton, Qt.NoButton)
        self.assertEqual(w.cursor().shape(), Qt.ArrowCursor)

    def test_edit_events_as_qt_signals(self):
        w = self.shown()
        w.box.editing.enabled = True
        presses = []
        w.onEditPress.connect(presses.append)
        self.send_mouse(w, QMouseEvent.MouseButtonPress, (12, 7), Qt.LeftButton, Qt.LeftButton)
        self.send_mouse(w, QMouseEvent.MouseButtonRelease, (12, 7), Qt.LeftButton, Qt.NoButton)
        self.assertEqual(len(presses), 1)
        r = w.devicePixelRatioF()
        self.assertAlmostEqual(presses[0].widgetX, 12)
        self.assertAlmostEqual(presses[0].imageX, 12 * r)

    def test_paints_the_view(self):
        w = self.shown(50, 50, (100, 100), (255, 0, 0))
        w.backgroundColor = lmb.Color.fromHex(0x0000FF)
        shot = w.grab().toImage()
        r = w.devicePixelRatioF()
        self.assertEqual(shot.pixelColor(int(10 * r), int(10 * r)), QColor(255, 0, 0))
        self.assertEqual(shot.pixelColor(int(80 * r), int(80 * r)), QColor(0, 0, 255))

    def test_cancelable_signal(self):
        w = self.shown()
        w.onBeforeZoomChange.connect(lambda f, c: c.cancel() if f > 1 else None)
        self.send_wheel(w, (20, 20), 120)
        self.assertEqual(w.zoom.factor, 1.0)
        self.send_wheel(w, (20, 20), -120)
        self.assertAlmostEqual(w.zoom.factor, 0.8)

    def test_layer_signals(self):
        w = self.Widget()
        added, errors = [], []
        w.onLayerAdd.connect(added.append)
        w.onMediaError.connect(lambda i, m: errors.append((i, m)))
        self.assertFalse(w.addLayerFromFile("/no/such/file.png"))
        self.assertEqual(added, [0])
        self.assertEqual(errors[0][0], 0)
        self.assertTrue(errors[0][1].startswith("cannot open file"))

    def test_playback_runs_on_the_widget_timer(self):
        from pathlib import Path
        import time
        data = Path(__file__).resolve().parents[1] / "data"
        w = self.Widget()
        self.addCleanup(w.close)
        ends = []
        w.onMediaEnd.connect(lambda: ends.append(1))
        self.assertTrue(w.layers.add().load(data / "gif" / "anim_keep.gif"))
        w.controlPanel.play()
        start = time.monotonic()
        while w.controlPanel.isPlaying() and time.monotonic() - start < 3:
            QApplication.processEvents()
            time.sleep(0.005)
        self.assertEqual(ends, [1])
        self.assertAlmostEqual(w.controlPanel.currentTime, 0.6)

    def test_dock_widgets_and_custom_control_panel(self):
        from PySide6.QtWidgets import QLabel
        w = self.Widget()
        self.addCleanup(w.close)
        w.resize(600, 400)
        w.show()
        QApplication.processEvents()
        tools = QLabel("tools")
        w.setDockWidget(lmb.DockSide.Right, tools)
        self.assertIs(tools.parentWidget(), w)
        self.assertTrue(w.docks.right.enabled)
        w.docks.right.size = 120
        w.docks.right.slideTime = 0
        w.box.processMouseMove(599 * w.devicePixelRatioF(), 100)  # the right edge
        QApplication.processEvents()
        self.assertTrue(tools.isVisible())
        self.assertEqual(tools.geometry().right(), 599)
        self.assertEqual(tools.geometry().width(), 120)
        w.setDockWidget(lmb.DockSide.Right, None)
        self.assertIsNone(tools.parentWidget())
        panel = QLabel("my panel")
        w.setCustomControlPanel(panel)
        self.assertEqual(w.docks.bottom.role, lmb.DockRole.ControlPanel)

    def test_fullscreen_on_the_chosen_monitor(self):
        from PySide6.QtGui import QGuiApplication
        from PySide6.QtWidgets import QVBoxLayout, QWidget
        screens = QGuiApplication.screens()
        if len(screens) < 2:
            self.skipTest("one monitor only (QT_QPA_PLATFORM=offscreen:configfile=tests/qt/two_screens.json)")
        parent = QWidget()
        self.addCleanup(parent.close)
        layout = QVBoxLayout(parent)
        w = self.Widget()
        layout.addWidget(w)
        parent.show()
        QApplication.processEvents()
        changes = []
        w.onFullscreenScreenChange.connect(changes.append)
        w.box.fullscreenScreen = 1
        self.assertEqual(changes, [1])
        w.box.enterFullscreen()
        QApplication.processEvents()
        self.assertEqual(w.geometry(), screens[1].geometry())
        w.box.fullscreenScreen = 0  # while fullscreen: over to the other monitor
        QApplication.processEvents()
        self.assertEqual(w.geometry(), screens[0].geometry())
        w.box.exitFullscreen()
        QApplication.processEvents()
        self.assertIs(w.parentWidget(), parent)

    def test_alt_in_fullscreen_shows_the_main_windows_menus(self):
        from PySide6.QtCore import QEvent
        from PySide6.QtGui import QKeyEvent
        from PySide6.QtWidgets import QMainWindow, QMenuBar
        main = QMainWindow()
        self.addCleanup(main.close)
        file = main.menuBar().addMenu("File")
        file.addAction("Open")
        w = self.Widget()
        main.setCentralWidget(w)
        main.show()
        QApplication.processEvents()
        requests = []
        w.onFullscreenMenuRequest.connect(lambda: requests.append(1))
        w.box.enterFullscreen()
        QApplication.processEvents()

        def altTap():
            QApplication.sendEvent(w, QKeyEvent(QEvent.KeyPress, Qt.Key_Alt, Qt.AltModifier))
            QApplication.sendEvent(w, QKeyEvent(QEvent.KeyRelease, Qt.Key_Alt, Qt.NoModifier))
            QApplication.processEvents()

        altTap()
        self.assertEqual(requests, [1])
        shown = w.findChild(QMenuBar)
        self.assertIsNotNone(shown)
        self.assertTrue(shown.isVisible())
        self.assertIs(shown.actions()[0], file.menuAction())
        altTap()
        self.assertFalse(shown.isVisible())
        w.box.exitFullscreen()
        QApplication.processEvents()
        self.assertEqual(len(main.menuBar().actions()), 1)

    def test_fullscreen_takes_the_widget_out_of_its_layout_and_back(self):
        from PySide6.QtWidgets import QVBoxLayout, QWidget
        parent = QWidget()
        self.addCleanup(parent.close)
        layout = QVBoxLayout(parent)
        w = self.Widget()
        layout.addWidget(w)
        parent.show()
        QApplication.processEvents()
        changes = []
        w.onFullscreenChange.connect(changes.append)
        w.box.enterFullscreen()
        QApplication.processEvents()
        self.assertTrue(w.isWindow())
        w.box.exitFullscreen()
        QApplication.processEvents()
        self.assertFalse(w.isWindow())
        self.assertEqual(layout.indexOf(w), 0)
        self.assertEqual(changes, [True, False])
        self.assertEqual(w.box.devicePixelRatio(), w.devicePixelRatioF())

    def test_text_input_goes_to_the_host_before_the_window_shortcuts(self):
        from PySide6.QtGui import QAction, QInputMethodEvent, QKeyEvent, QKeySequence
        from PySide6.QtCore import QEvent
        from PySide6.QtWidgets import QVBoxLayout, QWidget
        window = QWidget()
        self.addCleanup(window.close)
        layout = QVBoxLayout(window)
        w = self.Widget()
        layout.addWidget(w)
        hits = []
        action = QAction(window)
        action.setShortcut(QKeySequence("Ctrl+C"))
        action.triggered.connect(lambda: hits.append(1))
        window.addAction(action)
        window.resize(300, 300)
        window.show()
        window.activateWindow()
        QApplication.processEvents()
        w.setFocus()
        typed, keys = [], []
        w.onEditText.connect(typed.append)
        w.onEditKey.connect(lambda k, m, r: keys.append(k))
        w.box.editing.textInput = True
        w.repaint()  # (the input method is on like in a text field, before the first key)
        self.assertTrue(w.testAttribute(Qt.WA_InputMethodEnabled))
        self.assertTrue(w.inputMethodQuery(Qt.ImEnabled))

        def press(key, text="", mods=Qt.NoModifier):
            QApplication.sendEvent(w, QKeyEvent(QEvent.ShortcutOverride, key, mods, text))
            QApplication.sendEvent(w, QKeyEvent(QEvent.KeyPress, key, mods, text))
        press(Qt.Key_A, "a")
        press(Qt.Key_Adiaeresis, "ä")
        press(Qt.Key_Plus, "+")
        press(Qt.Key_Backspace, "\b")
        press(Qt.Key_C, "c", Qt.ControlModifier)
        ime = QInputMethodEvent()
        ime.setCommitString("日本")
        QApplication.sendEvent(w, ime)
        self.assertEqual("".join(typed), "aä+日本")
        self.assertIn(lmb.Key.Backspace, keys)
        self.assertEqual(keys[-1], lmb.Key.C)
        self.assertEqual(hits, [])

    def test_tab_walks_through_the_panel_to_the_next_widget(self):
        from pathlib import Path
        from PySide6.QtGui import QKeyEvent
        from PySide6.QtCore import QEvent
        from PySide6.QtWidgets import QLineEdit, QVBoxLayout, QWidget
        data = Path(__file__).resolve().parents[1] / "data"
        window = QWidget()
        self.addCleanup(window.close)
        layout = QVBoxLayout(window)
        before, w, after = QLineEdit(), self.Widget(), QLineEdit()
        for x in (before, w, after):
            layout.addWidget(x)
        window.resize(640, 480)
        window.show()
        window.activateWindow()
        self.assertTrue(w.layers.add().load(data / "gif" / "anim_keep.gif"))
        QApplication.processEvents()
        before.setFocus(Qt.OtherFocusReason)
        QApplication.processEvents()

        def tab(target):
            QApplication.sendEvent(target, QKeyEvent(QEvent.KeyPress, Qt.Key_Tab, Qt.NoModifier))
            QApplication.processEvents()

        tab(before)
        self.assertTrue(w.hasFocus())
        count = 0
        while w.hasFocus() and count < 20:
            tab(w)
            count += 1
        self.assertEqual(count, 10)  # 10 panel controls (no audio; incl. the time range buttons [ ])
        self.assertTrue(after.hasFocus())


if __name__ == "__main__":
    unittest.main()
