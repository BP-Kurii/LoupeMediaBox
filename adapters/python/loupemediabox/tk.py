"""Tkinter widget for the LoupeMediaBox core (no Qt needed):

    import tkinter as tk
    from loupemediabox.tk import LoupeMediaBoxWidget
    root = tk.Tk()
    w = LoupeMediaBoxWidget(root, width=800, height=600)
    w.pack(fill="both", expand=True)
    w.layers.add().load("image.png")
    w.box.onZoomChange.connect(lambda f: print(f))
    root.mainloop()

The events are the core's (`w.box.on...`, Python Signals). The view is
rendered by the core as RGB and shown through a PhotoImage (binary PPM data,
no Pillow needed). Fullscreen opens a borderless Toplevel showing the same
box (Tk can't move a widget into another window); box.fullscreenScreen is
not supported here (Tk can't list monitors): fullscreen is on the monitor
the widget is on.

Dock areas (box.docks, lmb/docks.h): setDockWidget(side, content) shows a
Tk widget at that edge (sliding in when the cursor touches it, by default).
`content` is a widget whose master is this LoupeMediaBoxWidget, or a
factory `content(master) -> widget`. Tk can't move a widget into another
window, so only a factory's areas are there in fullscreen too: it is called
again for the fullscreen window (bind both copies to the same tk.Variables).
"""
import sys
import tkinter as tk
import tkinter.font as tkfont

from .core import CursorShape, DockRole, DockSide, FocusReason, Key, LoupeMediaBox, Modifiers, MouseButton

_KEYS = {
    "space": Key.Space, "plus": Key.Plus, "KP_Add": Key.Plus, "comma": Key.Comma, "minus": Key.Minus, "KP_Subtract": Key.Minus,
    "period": Key.Period, "Escape": Key.Escape, "Tab": Key.Tab, "ISO_Left_Tab": Key.Tab, "BackSpace": Key.Backspace,
    "Return": Key.Enter, "KP_Enter": Key.Enter, "Insert": Key.Insert, "Delete": Key.Delete, "Pause": Key.Pause,
    "Home": Key.Home, "End": Key.End, "Left": Key.Left, "Up": Key.Up, "Right": Key.Right, "Down": Key.Down,
    "Prior": Key.PageUp, "Next": Key.PageDown, "Alt_L": Key.Alt,  # (Alt_R is AltGr on many layouts)
    "XF86AudioPlay": Key.MediaPlayPause, "XF86AudioPause": Key.MediaPlayPause, "XF86AudioStop": Key.MediaStop,
    "XF86AudioNext": Key.MediaNext, "XF86AudioPrev": Key.MediaPrevious, "XF86AudioRaiseVolume": Key.VolumeUp,
    "XF86AudioLowerVolume": Key.VolumeDown, "XF86AudioMute": Key.VolumeMute,
}

_CURSORS = {
    CursorShape.Arrow: "",
    CursorShape.OpenHand: "hand2",
    CursorShape.ClosedHand: "fleur",
    CursorShape.ZoomIn: "plus",
    CursorShape.Crosshair: "crosshair",
    CursorShape.Hidden: "none",
}

_MAC = sys.platform == "darwin"
_WIN = sys.platform.startswith("win")


def _toKey(keysym: str) -> Key:
    if len(keysym) == 1 and keysym.isascii() and keysym.isalnum():
        return Key(ord(keysym.upper()))
    if keysym.startswith("F") and keysym[1:].isdigit() and 1 <= int(keysym[1:]) <= 12:
        return Key(300 + int(keysym[1:]) - 1)
    return _KEYS.get(keysym, Key.Unknown)


def _modifiers(state: int, keysym: str = "") -> Modifiers:
    m = Modifiers.None_
    if state & 0x0001:
        m |= Modifiers.Shift
    if state & 0x0004:
        m |= Modifiers.Ctrl
    if _WIN:
        if state & 0x20000:
            m |= Modifiers.Alt
    elif _MAC:
        if state & 0x0010:
            m |= Modifiers.Alt  # Option
    else:
        if state & 0x0008:
            m |= Modifiers.Alt  # Mod1
        if state & 0x0080:
            m |= Modifiers.AltGr  # Mod5 (ISO_Level3_Shift)
    if keysym == "ISO_Left_Tab":
        m |= Modifiers.Shift
    return m


def _button(num: int) -> MouseButton:
    if num == 1:
        return MouseButton.Left
    if num == 2:
        return MouseButton.Right if _MAC else MouseButton.Middle
    if num == 3:
        return MouseButton.Middle if _MAC else MouseButton.Right
    if num == 8:
        return MouseButton.X1
    if num == 9:
        return MouseButton.X2
    return MouseButton.None_


class LoupeMediaBoxWidget(tk.Frame):
    """A Tk widget showing a LoupeMediaBox. `box` is the complete core API;
    `zoom`, `layers`, `controlPanel`, ... are shortcuts in the spec's style."""

    def __init__(self, master=None, box: LoupeMediaBox = None, **kw):
        kw.setdefault("highlightthickness", 0)
        kw.setdefault("borderwidth", 0)
        kw.setdefault("takefocus", 0)
        super().__init__(master, **kw)
        self.box = box if box is not None else LoupeMediaBox()
        b = self.box
        self.zoom, self.layers, self.controlPanel = b.zoom, b.layers, b.controlPanel
        self.markers, self.minimap, self.hotkeys, self.sync = b.markers, b.minimap, b.hotkeys, b.sync
        self.docks = b.docks
        self.document = b.document
        self._dockContent = [None] * 4   # what the host gave: a widget or a factory
        self._dockNormal = [None] * 4    # its widget in the normal window
        self._dockFull = [None] * 4      # a factory's copy in the fullscreen window
        self._dockHover = [False] * 4
        self._focusDock = -1
        self._pollId = None              # pending hover / focus poll
        self._photo = tk.PhotoImage(master=self)
        self._font = tkfont.nametofont("TkDefaultFont")
        self._redrawId = None   # pending after_idle redraw
        self._tickId = None     # pending tick timer
        self._focusFromClick = False
        self._fsWindow = None
        self._canvas = self._makeCanvas(self)
        self._canvas.pack(fill="both", expand=True)
        self._active = self._canvas  # the canvas showing the box (the fullscreen one while fullscreen)
        self._connections = [
            b.onUpdateRequest.connect(self._scheduleRedraw),
            b.onCursorChange.connect(self._setCursor),
            b.onTickRequest.connect(self._startTicking),
            b.onFullscreenChange.connect(self._fullscreenChanged),
            b.onFullscreenMenuRequest.connect(self._showHostMenu),
            b.onDockGeometryChange.connect(self._placeDock),
        ]
        b.setDevicePixelRatio(self._dpr())
        self.bind("<Destroy>", self._onDestroy, add="+")

    # ---- spec-style display properties ----
    @property
    def backgroundColor(self):
        return self.box.backgroundColor

    @backgroundColor.setter
    def backgroundColor(self, value):
        self.box.backgroundColor = value

    def syncWith(self, other: "LoupeMediaBoxWidget"):
        """Zoom, pan and markers follow the other widget's (box.syncWith)."""
        self.box.syncWith(other.box)

    def unsync(self):
        self.box.unsync()

    # ---- dock areas (lmb/docks.h) ----
    def setDockWidget(self, side, content):
        """Shows `content` at that edge of the box: a widget created with this
        LoupeMediaBoxWidget as master, or a factory(master) -> widget (also
        available in fullscreen). Its requested width (left/right) or height
        (top/bottom) becomes docks[side].size. None removes it."""
        i = int(side)
        if content is self._dockContent[i]:
            return
        if isinstance(content, tk.Misc) and content.master is not self:
            raise ValueError("a dock widget needs the LoupeMediaBoxWidget as master (or pass a factory)")
        self._dropDock(i, self._dockNormal, keep=isinstance(self._dockContent[i], tk.Misc))
        self._dropDock(i, self._dockFull, keep=False)
        self._dockContent[i] = content
        dock = self.box.docks[i]
        if content is None:
            dock.enabled = False
            return
        widget = content if isinstance(content, tk.Misc) else content(self)
        self._dockNormal[i] = widget
        widget.update_idletasks()
        extent = widget.winfo_reqwidth() if i in (int(DockSide.Left), int(DockSide.Right)) else widget.winfo_reqheight()
        if extent > 1:
            dock.size = extent / self.box.devicePixelRatio()
        if self._fsWindow is not None:
            self._enterDock(i)
        dock.enabled = self._current(i) is not None
        self._placeDock(i)

    def dockWidget(self, side):
        """The widget shown in that area now (in fullscreen the factory's copy), or None."""
        return self._current(int(side))

    def setCustomControlPanel(self, content):
        """The host's own control panel: the bottom area with the ControlPanel role
        (shown and hidden like the built-in panel, which steps back)."""
        self.box.docks.bottom.role = DockRole.ControlPanel
        self.setDockWidget(DockSide.Bottom, content)

    def _current(self, i):
        return self._dockFull[i] if self._fsWindow is not None else self._dockNormal[i]

    def _dropDock(self, i, slots, keep):
        """Takes the widget out of the area (hidden; destroyed unless it is the host's own)."""
        w = slots[i]
        slots[i] = None
        if w is None:
            return
        self._setDockHover(i, False)
        if self._focusDock == i:
            self.box.processDockFocus(i, False)
            self._focusDock = -1
        try:
            w.place_forget() if keep else w.destroy()
        except tk.TclError:
            pass

    def _enterDock(self, i):
        """Fullscreen on: a factory builds the area again in the fullscreen window."""
        content = self._dockContent[i]
        normal = self._dockNormal[i]
        if normal is not None:
            try:
                normal.place_forget()
            except tk.TclError:
                pass
        if content is not None and not isinstance(content, tk.Misc):
            self._dockFull[i] = content(self._fsWindow)

    def _placeDock(self, side):
        i = int(side)
        w = self._current(i)
        if w is None:
            return
        x, y, gw, gh = self.box.docks[i].geometry()  # device pixels = Tk pixels
        try:
            if gw <= 0 or gh <= 0:
                if w.winfo_manager() == "place":
                    if self._dockOfWidget(self._focusWidget()) == i:
                        self._active.focus_set()  # the focus doesn't stay in a hidden area
                    w.place_forget()
                return
            w.place(in_=self._active, x=round(x), y=round(y), width=round(gw), height=round(gh))
            w.tk.call("raise", w._w)  # above the canvas
        except tk.TclError:  # destroyed by the host
            self._dockNormal[i] = self._dockFull[i] = self._dockContent[i] = None
            self.box.docks[i].enabled = False
            return
        if self._pollId is None:
            self._pollId = self.after(50, self._pollDocks)

    def _dockOfWidget(self, widget):
        if widget is None:
            return -1
        path = str(widget)
        for i in range(4):
            w = self._current(i)
            if w is not None and (path == str(w) or path.startswith(str(w) + ".")):
                return i
        return -1

    # the pointer and the keyboard focus: the dock content's events don't reach the canvas
    def _pointerWidget(self):
        try:
            return self.winfo_containing(*self.winfo_pointerxy())
        except (tk.TclError, KeyError):  # e.g. a menu's internal widget
            return None

    def _focusWidget(self):
        try:
            return self.focus_get()
        except (tk.TclError, KeyError):
            return None

    def _setDockHover(self, i, inside):
        if self._dockHover[i] != inside:
            self._dockHover[i] = inside
            self.box.processDockHover(i, inside)

    def _pollDocks(self):
        self._pollId = None
        try:
            under = self._dockOfWidget(self._pointerWidget())
            for i in range(4):
                self._setDockHover(i, under == i)
            now = self._dockOfWidget(self._focusWidget())
            if now != self._focusDock:
                if self._focusDock >= 0:
                    self.box.processDockFocus(self._focusDock, False)
                if now >= 0:
                    self.box.processDockFocus(now, True)
                self._focusDock = now
            shown = any(self._current(i) is not None and self._current(i).winfo_manager() == "place" for i in range(4))
        except Exception:  # the box is closed
            return
        if shown or self._focusDock >= 0 or any(self._dockHover):
            self._pollId = self.after(50, self._pollDocks)

    # ---- internals ----
    def _makeCanvas(self, parent):
        c = tk.Canvas(parent, highlightthickness=0, borderwidth=0, takefocus=1, background="#2b2b2b",
                      width=self.cget("width") or 1, height=self.cget("height") or 1)
        c._lmbImage = c.create_image(0, 0, anchor="nw", image=self._photo)
        c.bind("<Configure>", self._onConfigure)
        # all buttons (Tk 8.6 names only 1..5); the X11 wheel buttons 4/5 have their own, more specific bindings
        c.bind("<ButtonPress>", self._onPress)
        c.bind("<Double-ButtonPress>", self._onDoublePress)  # (Tk sends it instead of the second press)
        c.bind("<ButtonRelease>", self._onRelease)
        c.bind("<Motion>", self._onMotion)
        c.bind("<Leave>", lambda e: self.box.processMouseLeave())
        # the wheel: <MouseWheel> everywhere (on X11 since Tk 9.0); Tk 8.6 on X11 sends buttons 4/5
        # instead (Tk 9 no longer does, so nothing arrives twice)
        c.bind("<MouseWheel>", self._onWheel)
        if not (_WIN or _MAC):
            c.bind("<Button-4>", self._onWheel)
            c.bind("<Button-5>", self._onWheel)
        c.bind("<KeyPress>", self._onKey)
        c.bind("<KeyRelease>", self._onKeyRelease)
        c.bind("<FocusIn>", self._onFocusIn)
        c.bind("<FocusOut>", lambda e: self.box.processFocusOut())
        return c

    def _dpr(self) -> float:
        # Tk works in physical pixels; the DPI setting tells how large the panel and markers should be
        try:
            dpi = self.winfo_fpixels("1i")
        except tk.TclError:
            return 1.0
        return max(1.0, round(dpi / 96.0 * 4) / 4)

    def _onConfigure(self, e):
        if e.widget is self._active:
            self.box.setViewportSize(max(0, e.width), max(0, e.height))
            self._scheduleRedraw()

    def _scheduleRedraw(self):
        if self._redrawId is None:
            self._redrawId = self.after_idle(self._redraw)

    def _redraw(self):
        self._redrawId = None
        c = self._active
        data = self.box.renderPpm()
        if data is None:
            return
        self._photo.configure(data=data, format="PPM")
        c.itemconfigure(c._lmbImage, image=self._photo)
        self._drawMessages(c)

    def _drawMessages(self, c):
        c.delete("lmb_message")
        msgs = self.box.messages()
        if not msgs:
            return
        w, h = self.box.viewportSize()
        pad, gap = 8, 6
        lineH = self._font.metrics("linespace") + 2 * pad
        y = (h - (len(msgs) * lineH + (len(msgs) - 1) * gap)) // 2
        for m in msgs:
            tw = min(self._font.measure(m), max(40, w - 40))
            bw = tw + 2 * pad
            x0 = (w - bw) / 2
            r = 6
            pts = [x0 + r, y, x0 + bw - r, y, x0 + bw, y, x0 + bw, y + r, x0 + bw, y + lineH - r, x0 + bw, y + lineH,
                   x0 + bw - r, y + lineH, x0 + r, y + lineH, x0, y + lineH, x0, y + lineH - r, x0, y + r, x0, y]
            c.create_polygon(pts, smooth=True, fill="#1e1e1e", outline="", tags="lmb_message")
            c.create_text(w / 2, y + lineH / 2, text=m, fill="white", font=self._font, width=max(40, w - 40),
                          tags="lmb_message")
            y += lineH + gap

    def _setCursor(self, shape):
        try:
            self._active.configure(cursor=_CURSORS.get(shape, ""))
        except tk.TclError:
            pass

    def _startTicking(self):
        if self._tickId is None:
            self._tickId = self.after(10, self._tick)

    def _tick(self):
        self._tickId = None
        try:
            self.box.tick()
            again = self.box.needsTick()
        except Exception:  # the box is closed
            return
        if again:  # (armed after the redraw this tick asked for: a slow frame can't keep Tk busy forever)
            self._tickId = self.after_idle(self._armTick)

    def _armTick(self):
        self._tickId = self.after(10, self._tick)

    # ---- input ----
    def _onPress(self, e):
        if _button(e.num) == MouseButton.None_:
            return None
        self._focusFromClick = True
        e.widget.focus_set()
        used = self.box.processMousePress(e.x, e.y, _button(e.num), _modifiers(e.state))
        return "break" if used else None  # a used right click: no context menu of the host

    def _onDoublePress(self, e):
        if not (_WIN or _MAC) and e.num in (4, 5):  # X11: fast wheel notches are buttons 4/5
            return self._onWheel(e)
        if _button(e.num) == MouseButton.None_:
            return None
        used = self.box.processMouseDoubleClick(e.x, e.y, _button(e.num), _modifiers(e.state))
        return "break" if used else None

    def _onRelease(self, e):
        if _button(e.num) == MouseButton.None_:
            return None
        return "break" if self.box.processMouseRelease(e.x, e.y, _button(e.num), _modifiers(e.state)) else None

    def _onMotion(self, e):
        return "break" if self.box.processMouseMove(e.x, e.y, _modifiers(e.state)) else None

    def _onWheel(self, e):
        if e.num == 4:
            delta = 1.0
        elif e.num == 5:
            delta = -1.0
        else:
            delta = e.delta if _MAC else e.delta / 120.0
        return "break" if self.box.processWheel(e.x, e.y, delta, _modifiers(e.state)) else None

    def _onKey(self, e):
        key = _toKey(e.keysym)
        mods = _modifiers(e.state, e.keysym)
        used = key != Key.Unknown and self.box.processKeyPress(key, mods)
        # editing.textInput: the typed character (Ctrl or Alt alone: a shortcut, not text)
        char = getattr(e, "char", "")
        if char and isinstance(char, str) and self.box.editing.textInput:
            ctrl, alt = bool(mods & Modifiers.Ctrl), bool(mods & Modifiers.Alt)
            if ctrl == alt and self.box.processTextInput(char):
                used = True
        return "break" if used else None  # (not used, e.g. Tab out of the panel: Tk moves the focus on)

    def _onKeyRelease(self, e):
        key = _toKey(e.keysym)
        if key != Key.Unknown and self.box.processKeyRelease(key, _modifiers(e.state, e.keysym)):
            return "break"
        return None

    def _onFocusIn(self, _e):
        self.box.processFocusIn(FocusReason.Mouse if self._focusFromClick else FocusReason.Other)
        self._focusFromClick = False

    # ---- fullscreen: a borderless Toplevel showing the box ----
    def _fullscreenChanged(self, on):
        if on and self._fsWindow is None:
            top = tk.Toplevel(self)
            top.configure(background="black")
            top.geometry(f"+{self.winfo_rootx()}+{self.winfo_rooty()}")  # on the widget's monitor
            canvas = self._makeCanvas(top)
            canvas.pack(fill="both", expand=True)
            self._fsWindow, self._active = top, canvas
            self._moveDocks(True)
            top.protocol("WM_DELETE_WINDOW", self.box.exitFullscreen)
            top.attributes("-fullscreen", True)
            top.update_idletasks()
            canvas.focus_set()
        elif not on and self._fsWindow is not None:
            top, self._fsWindow, self._active = self._fsWindow, None, self._canvas
            self._moveDocks(False)
            top.destroy()
            self.box.setViewportSize(self._canvas.winfo_width(), self._canvas.winfo_height())
            self._canvas.focus_set()
            self._scheduleRedraw()

    def _showHostMenu(self):
        """Alt tapped in fullscreen: the menu of the widget's own toplevel as a popup."""
        if self._fsWindow is None:
            return
        name = self.winfo_toplevel().cget("menu")
        if not name:
            return
        try:
            menu = self.nametowidget(name)
            menu.tk_popup(self._fsWindow.winfo_rootx() + 4, self._fsWindow.winfo_rooty() + 4)
        finally:
            try:
                menu.grab_release()
            except Exception:
                pass

    def _moveDocks(self, entering):
        """Fullscreen on or off: the areas follow into the active window (a plain
        widget can't: its area is off while fullscreen)."""
        for i in range(4):
            self._setDockHover(i, False)
            if self._dockContent[i] is None:
                continue
            if entering:
                self._enterDock(i)
            else:
                self._dropDock(i, self._dockFull, keep=False)
            self.box.docks[i].enabled = self._current(i) is not None
            self._placeDock(i)

    def _onDestroy(self, e):
        if e.widget is self:
            for c in self._connections:  # no more updates for a widget that is gone
                c.disconnect()
            self._connections = []
            for pending in (self._redrawId, self._tickId, self._pollId):
                if pending is not None:
                    try:
                        self.after_cancel(pending)
                    except tk.TclError:
                        pass
            self._redrawId = self._tickId = self._pollId = None
