"""Tests for the Tkinter widget (loupemediabox.tk). The root window stays
withdrawn (nothing appears on screen); events are fed to the handlers as Tk
would deliver them. Skipped without a display."""
import os
import time
import unittest

import loupemediabox as lmb

try:
    import tkinter as tk
except ImportError:  # Python without Tk
    tk = None

DATA = os.path.join(os.path.dirname(__file__), "..", "data")


class Ev:
    def __init__(self, **kw):
        self.__dict__.update(dict(x=0, y=0, num=0, state=0, delta=0, keysym="", width=0, height=0, widget=None))
        self.__dict__.update(kw)


def solid(w, h, r, g, b):
    return bytes([b, g, r, 255]) * (w * h)


@unittest.skipIf(tk is None, "no tkinter")
class TkWidgetTests(unittest.TestCase):
    def setUp(self):
        try:
            self.root = tk.Tk()
        except tk.TclError as e:
            self.skipTest(f"no display: {e}")
        self.root.withdraw()
        from loupemediabox.tk import LoupeMediaBoxWidget
        self.w = LoupeMediaBoxWidget(self.root, width=200, height=100)
        self.w.pack()
        self.w._onConfigure(Ev(widget=self.w._canvas, width=200, height=100))  # as when shown
        self.w.zoom.fitOnLoad = False

    def tearDown(self):
        self.w.box.close()
        self.root.destroy()

    def pump(self, seconds=0.0):
        end = time.monotonic() + seconds
        while True:
            self.root.update()
            if time.monotonic() >= end:
                break
            time.sleep(0.005)

    def test_shows_the_rendered_view(self):
        self.w.layers.add().setImage(50, 40, solid(50, 40, 200, 30, 10))
        self.pump()
        photo = self.w._photo
        self.assertEqual((photo.width(), photo.height()), (200, 100))
        self.assertEqual(tuple(photo.get(10, 10)), (200, 30, 10))   # the image at 100 %
        self.assertEqual(tuple(photo.get(150, 80)), (43, 43, 43))   # the background (#2b2b2b)
        ppm = self.w.box.renderPpm()
        self.assertTrue(ppm.startswith(b"P6 200 100 255\n"))
        self.assertEqual(len(ppm), len(b"P6 200 100 255\n") + 200 * 100 * 3)

    def test_mouse_wheel_drag_and_markers(self):
        self.w.layers.add().setImage(100, 80, solid(100, 80, 1, 2, 3))
        c = self.w._canvas
        self.assertEqual(self.w._onWheel(Ev(widget=c, x=50, y=50, num=4)), "break")  # X11 wheel up
        self.assertAlmostEqual(self.w.zoom.factor, 1.25)
        self.w._onWheel(Ev(widget=c, x=50, y=50, num=5))
        self.assertAlmostEqual(self.w.zoom.factor, 1.0)
        # Tk 9.0 sends <MouseWheel> on X11 too (delta 120 per notch, no button number), Tk 8.6 buttons
        # 4/5: both are bound (a withdrawn window gets no generated events, so the bindings are checked)
        self.assertIn("<MouseWheel>", c.bind())
        if c.tk.call("tk", "windowingsystem") == "x11":
            self.assertIn("<Button-4>", c.bind())
        self.assertEqual(self.w._onWheel(Ev(widget=c, x=50, y=50, num="??", delta=120)), "break")
        self.assertAlmostEqual(self.w.zoom.factor, 1.25)
        self.w._onWheel(Ev(widget=c, x=50, y=50, num="??", delta=-120))
        self.assertAlmostEqual(self.w.zoom.factor, 1.0)
        x0 = self.w.zoom.offsetX
        self.assertEqual(self.w._onPress(Ev(widget=c, x=10, y=10, num=1)), "break")
        self.w._onMotion(Ev(widget=c, x=30, y=10))
        self.w._onRelease(Ev(widget=c, x=30, y=10, num=1))
        self.assertAlmostEqual(self.w.zoom.offsetX, x0 + 20)
        # markers: Ctrl+click (state bit 0x4), Ctrl+right click removes without a host context menu
        self.w.markers.enabled = True
        self.w._onPress(Ev(widget=c, x=40, y=40, num=1, state=0x4))
        self.assertEqual(len(self.w.markers), 1)
        self.assertEqual(self.w._onPress(Ev(widget=c, x=40, y=40, num=3, state=0x4)), "break")
        self.assertEqual(len(self.w.markers), 0)
        self.assertIsNone(self.w._onPress(Ev(widget=c, x=40, y=40, num=3)))  # unused: the host may show its menu

    def test_keys_cursor_and_messages(self):
        self.w.layers.add().setImage(100, 80, solid(100, 80, 1, 2, 3))
        c = self.w._canvas
        self.assertEqual(self.w._onKey(Ev(widget=c, keysym="plus")), "break")
        self.assertAlmostEqual(self.w.zoom.factor, 1.25)
        self.assertIsNone(self.w._onKey(Ev(widget=c, keysym="q")))  # not a hotkey: Tk goes on with it
        self.assertIsNone(self.w._onKey(Ev(widget=c, keysym="eacute")))
        self.w.zoom.enterPanMode()
        self.assertEqual(str(c.cget("cursor")), "hand2")
        self.w.zoom.exitPanMode()
        self.assertEqual(str(c.cget("cursor")), "")
        # a load error is shown as a message on the canvas
        self.w.layers.add().load("/no/such/file.png")
        self.pump()
        self.assertTrue(c.find_withtag("lmb_message"))

    def test_text_input(self):
        c = self.w._canvas
        typed, keys = [], []
        self.w.box.onEditText.connect(typed.append)
        self.w.box.onEditKey.connect(lambda k, m, r: keys.append(k))
        self.assertIsNone(self.w._onKey(Ev(widget=c, keysym="adiaeresis", char="ä")))  # (off)
        self.w.box.editing.textInput = True
        self.assertEqual(self.w._onKey(Ev(widget=c, keysym="adiaeresis", char="ä")), "break")
        self.assertEqual(self.w._onKey(Ev(widget=c, keysym="plus", char="+")), "break")
        self.assertEqual(self.w._onKey(Ev(widget=c, keysym="BackSpace", char="\b")), "break")
        self.assertEqual(self.w._onKey(Ev(widget=c, keysym="c", char="\x03", state=0x4)), "break")
        self.assertEqual("".join(typed), "ä+")
        self.assertEqual(keys, [lmb.Key.Plus, lmb.Key.Backspace, lmb.Key.C])
        self.assertAlmostEqual(self.w.zoom.factor, 1.0)

    def test_key_and_modifier_mapping(self):
        from loupemediabox import tk as ltk
        self.assertEqual(ltk._toKey("a"), lmb.Key.A)
        self.assertEqual(ltk._toKey("7"), lmb.Key.Digit7)
        self.assertEqual(ltk._toKey("F11"), lmb.Key(300 + 10))
        self.assertEqual(ltk._toKey("Prior"), lmb.Key.PageUp)
        self.assertEqual(ltk._toKey("XF86AudioPlay"), lmb.Key.MediaPlayPause)
        self.assertEqual(ltk._toKey("F13"), lmb.Key.Unknown)
        self.assertEqual(ltk._modifiers(0x1 | 0x4), lmb.Modifiers.Shift | lmb.Modifiers.Ctrl)
        self.assertEqual(ltk._modifiers(0, "ISO_Left_Tab"), lmb.Modifiers.Shift)

    def test_playback_runs_on_after_timers(self):
        self.assertTrue(self.w.layers.add().load(os.path.join(DATA, "gif", "anim_keep.gif")))
        self.w.controlPanel.play()
        self.pump(0.3)
        self.assertGreater(self.w.controlPanel.currentTime, 0.1)
        self.w.controlPanel.pause()

    # ---- dock areas ----
    def place(self, widget):
        info = widget.place_info()
        return tuple(int(info[k]) for k in ("x", "y", "width", "height")) if info else None

    def test_dock_widget_slides_in_at_the_edge_and_keeps_open_while_used(self):
        w = self.w
        w.box.setDevicePixelRatio(1.0)
        tools = tk.Frame(w, width=60, height=10)
        button = tk.Button(tools, text="x")
        button.place(x=0, y=0)
        w.setDockWidget(lmb.DockSide.Left, tools)
        d = w.docks.left
        self.assertTrue(d.enabled)
        self.assertEqual(d.size, 60.0)  # the requested width
        self.assertIs(w.dockWidget(lmb.DockSide.Left), tools)
        self.assertIsNone(self.place(tools))
        d.hideDelay = 0.05
        w._onMotion(Ev(widget=w._canvas, x=2, y=50))  # the left edge
        self.pump(0.3)
        self.assertEqual(d.progress(), 1.0)
        self.assertEqual(self.place(tools), (0, 0, 60, 100))
        # the pointer goes into the area: the canvas gets a leave, the poll finds the widget under the pointer
        w._pointerWidget = lambda: button
        w.box.processMouseLeave()
        self.pump(0.4)
        self.assertEqual(d.progress(), 1.0)
        w._pointerWidget = lambda: None  # out of everything
        self.pump(0.5)
        self.assertFalse(d.isShown())
        self.assertIsNone(self.place(tools))
        # keyboard focus inside keeps it open
        d.show()
        self.pump(0.3)
        d.hide()
        w._focusWidget = lambda: button
        self.pump(0.4)
        self.assertEqual(d.progress(), 1.0)
        w._focusWidget = lambda: None
        self.pump(0.5)
        self.assertFalse(d.isShown())
        # pinned: the view gets the rest
        d.mode = lmb.DockMode.Pinned
        self.pump(0.1)
        self.assertEqual(w.docks.freeArea(), (60.0, 0.0, 140.0, 100.0))
        self.assertEqual(self.place(tools), (0, 0, 60, 100))
        # removed: the host's widget stays, hidden
        w.setDockWidget(lmb.DockSide.Left, None)
        self.assertFalse(d.enabled)
        self.assertIsNone(self.place(tools))
        self.assertTrue(tools.winfo_exists())
        with self.assertRaises(ValueError):  # Tk can't place a widget of another master here
            w.setDockWidget(lmb.DockSide.Left, tk.Frame(self.root))

    def test_alt_shows_the_toplevel_menu_in_fullscreen(self):
        from loupemediabox import tk as lmb_tk
        w = self.w
        menu = tk.Menu(self.root, tearoff=0)
        menu.add_cascade(label="File", menu=tk.Menu(menu, tearoff=0))
        self.root.config(menu=menu)
        posted = []
        menu.tk_popup = lambda x, y, entry="": posted.append((x, y))  # (no real popup in a test)
        w._showHostMenu()  # not fullscreen: nothing
        self.assertEqual(posted, [])
        top = tk.Toplevel(self.root)
        top.withdraw()
        w._fsWindow = top
        w._showHostMenu()
        self.assertEqual(len(posted), 1)
        w._fsWindow = None
        top.destroy()
        self.assertEqual(lmb_tk._toKey("Alt_L"), lmb.Key.Alt)
        self.assertEqual(lmb_tk._toKey("Alt_R"), lmb.Key.Unknown)  # (AltGr)

    def test_factory_docks_and_custom_panel_in_fullscreen(self):
        w = self.w
        w.box.setDevicePixelRatio(1.0)
        made = []

        def panel(master):
            f = tk.Frame(master, height=30)
            made.append(f)
            return f

        self.assertTrue(w.layers.add().load(os.path.join(DATA, "gif", "anim_keep.gif")))
        w.setCustomControlPanel(panel)
        b = w.docks.bottom
        self.assertEqual(b.role, lmb.DockRole.ControlPanel)
        self.assertEqual(b.size, 30.0)
        plain = tk.Frame(w, width=40)
        w.setDockWidget(lmb.DockSide.Right, plain)
        w.docks.right.mode = lmb.DockMode.Pinned
        self.pump(0.3)
        self.assertFalse(w.controlPanel.isShown())  # the built-in panel steps back
        self.assertEqual(self.place(made[0]), (0, 70, 160, 30))
        # fullscreen, as _fullscreenChanged does it but with a withdrawn window
        top = tk.Toplevel(self.root)
        top.withdraw()
        canvas = w._makeCanvas(top)
        w._fsWindow, w._active = top, canvas
        w._moveDocks(True)
        self.assertEqual(len(made), 2)  # built again in the fullscreen window
        self.assertIs(w.dockWidget(lmb.DockSide.Bottom), made[1])
        self.assertEqual(made[1].master, top)
        self.assertFalse(w.docks.right.enabled)  # a plain widget can't go along
        self.assertEqual(w.docks.freeArea(), (0.0, 0.0, 200.0, 100.0))
        self.assertIsNone(self.place(made[0]))
        # back
        w._fsWindow, w._active = None, w._canvas
        w._moveDocks(False)
        top.destroy()
        self.assertFalse(made[1].winfo_exists())
        self.assertIs(w.dockWidget(lmb.DockSide.Bottom), made[0])
        self.assertTrue(w.docks.right.enabled)
        self.pump(0.3)
        self.assertEqual(self.place(made[0]), (0, 70, 160, 30))


if __name__ == "__main__":
    unittest.main()
