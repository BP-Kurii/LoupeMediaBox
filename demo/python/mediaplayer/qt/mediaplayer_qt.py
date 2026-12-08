#!/usr/bin/env python3
"""LoupeMediaBox demo: a media player like VLC, in Python with PySide6.

Playlist (dock on the right, drag & drop, double click), more files at once as layers with
a start delay each (dock "Layers"), the built-in control panel or an own one made of Qt widgets, time ranges, speed, volume, fullscreen, the enhanced still
frame and the layer effects. Everything goes through the public API (widget.box).

    python3 mediaplayer_qt.py [files...]
    python3 mediaplayer_qt.py --selftest file     (headless: QT_QPA_PLATFORM=offscreen)

The loupemediabox package comes from ../bin (tools/demos/stage.py) or the source tree.
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
for candidate in (os.path.join(HERE, "..", "..", "..", "..", "adapters", "python"), os.path.join(HERE, "..", "bin")):  # (the source tree first; bin/ in a shipped demo)
    if os.path.isdir(os.path.join(candidate, "loupemediabox")):
        sys.path.insert(0, os.path.abspath(candidate))
        break

try:
    from PySide6.QtCore import Qt, QTimer  # noqa: E402
except ImportError:
    print("PySide6 is needed: pip install PySide6")
    sys.exit(77)  # (CTest: skipped)
from PySide6.QtGui import QAction, QActionGroup, QKeySequence  # noqa: E402
from PySide6.QtWidgets import (QApplication, QCheckBox, QComboBox, QDialog, QDockWidget, QDoubleSpinBox, QFileDialog, QFormLayout,  # noqa: E402
                               QHBoxLayout, QLabel, QListWidget, QListWidgetItem, QMainWindow, QPushButton, QSlider, QSpinBox,
                               QStyle, QToolButton, QVBoxLayout, QWidget)

import loupemediabox as lmb  # noqa: E402
from loupemediabox.qt import LoupeMediaBoxWidget  # noqa: E402

MEDIA_FILTER = ("Media (*.mp4 *.mkv *.webm *.avi *.mov *.mpg *.mpeg *.m4v *.wmv *.flv *.ts *.mp3 *.wav *.ogg *.flac *.m4a "
                "*.opus *.gif *.webp *.png *.apng *.jpg *.jpeg *.heic *.avif *.tif *.tiff *.bmp *.svg);;All files (*)")

# (label, attribute, slider range, scale): the effects dialog
EFFECTS = [
    ("Brightness", "brightness", (-100, 100), 0.01),
    ("Contrast", "contrast", (0, 300), 0.01),
    ("Gamma", "gamma", (20, 300), 0.01),
    ("Saturation", "saturation", (0, 300), 0.01),
    ("Hue (°)", "hue", (-180, 180), 1.0),
    ("Shadows", "shadows", (0, 100), 0.01),
    ("Highlights", "highlights", (0, 100), 0.01),
    ("Sharpen", "sharpen", (0, 300), 0.01),
    ("Denoise (spatial)", "denoiseLumaSpatial", (0, 100), 0.1),
    ("Denoise (over time)", "denoiseLumaTemporal", (0, 100), 0.1),
    ("Anti-flicker (frames)", "antiFlicker", (0, 50), 1.0),
    ("Deblock", "deblock", (0, 100), 0.01),
    ("Deband", "deband", (0, 100), 0.01),
    ("Deblur (paused)", "deblur", (0, 100), 0.01),
]
DEFAULTS = {"contrast": 1.0, "gamma": 1.0, "saturation": 1.0}


def format_time(s):
    s = max(0.0, s or 0.0)
    total = int(s)
    return f"{total // 3600}:{total // 60 % 60:02d}:{total % 60:02d}.{int((s - total) * 10)}"


class OwnPanel(QWidget):
    """An own control panel of Qt widgets; it drives box.controlPanel like the built-in one."""

    def __init__(self, widget):
        super().__init__()
        self.widget = widget
        self.setAutoFillBackground(True)
        self.setStyleSheet("background: #1e2024; color: white;")
        row = QHBoxLayout(self)
        row.setContentsMargins(8, 4, 8, 4)
        cp = widget.controlPanel

        def button(icon, tip, action):
            b = QToolButton()
            b.setIcon(self.style().standardIcon(icon))
            b.setToolTip(tip)
            b.setAutoRaise(True)
            b.clicked.connect(action)
            row.addWidget(b)
            return b

        self.play = button(QStyle.SP_MediaPlay, "Play / pause (Space)", cp.togglePlay)
        button(QStyle.SP_MediaStop, "Stop", cp.stop)
        button(QStyle.SP_MediaSeekBackward, "Previous frame", cp.prevFrame)
        button(QStyle.SP_MediaSeekForward, "Next frame", cp.nextFrame)
        self.time = QSlider(Qt.Horizontal)
        self.time.setRange(0, 10000)
        self.time.sliderMoved.connect(lambda v: setattr(cp, "currentTime", v / 10000.0 * cp.duration))
        row.addWidget(self.time, 1)
        self.label = QLabel()
        row.addWidget(self.label)
        self.speed = QComboBox()
        for s in (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0):
            self.speed.addItem(f"{s:g}x", s)
        self.speed.setCurrentIndex(3)
        self.speed.activated.connect(lambda i: setattr(cp, "speed", self.speed.itemData(i)))
        row.addWidget(self.speed)
        self.repeat = QCheckBox("Repeat")
        self.repeat.toggled.connect(lambda on: setattr(cp, "repeat", on))
        row.addWidget(self.repeat)
        self.mute = button(QStyle.SP_MediaVolume, "Mute", lambda: setattr(cp, "muted", not cp.muted))
        self.volume = QSlider(Qt.Horizontal)
        self.volume.setRange(0, 100)
        self.volume.setMaximumWidth(100)
        self.volume.valueChanged.connect(lambda v: setattr(cp, "volume", float(v)))
        row.addWidget(self.volume)
        button(QStyle.SP_TitleBarMaxButton, "Fullscreen", lambda: setattr(widget.box, "fullscreen", not widget.box.fullscreen))
        for signal in (widget.onPlay, widget.onPause, widget.onTimeUpdate, widget.onMediaLoaded):
            signal.connect(self.refresh)
        self.refresh()

    def refresh(self, *_):
        cp = self.widget.controlPanel
        playing = cp.isPlaying()
        self.play.setIcon(self.style().standardIcon(QStyle.SP_MediaPause if playing else QStyle.SP_MediaPlay))
        d = cp.duration
        if not self.time.isSliderDown():
            self.time.setValue(int(cp.currentTime / d * 10000) if d > 0 else 0)
        self.label.setText(f"{format_time(cp.currentTime)} / {format_time(d)}")
        self.volume.blockSignals(True)
        self.volume.setValue(int(cp.volume))
        self.volume.blockSignals(False)
        self.repeat.blockSignals(True)
        self.repeat.setChecked(cp.repeat)
        self.repeat.blockSignals(False)
        self.mute.setIcon(self.style().standardIcon(QStyle.SP_MediaVolumeMuted if cp.muted else QStyle.SP_MediaVolume))
        has_audio = cp.hasAudio()
        self.mute.setVisible(has_audio)
        self.volume.setVisible(has_audio)


class Player(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("LoupeMediaBox Media Player")
        self.setAcceptDrops(True)
        self.view = LoupeMediaBoxWidget()
        self.setCentralWidget(self.view)
        box = self.view.box
        box.zoom.autoFit = True
        box.controlPanel.hoverPreview = True
        box.doubleClickAction = lmb.DoubleClickAction.Fullscreen
        box.fullscreenHideCursor = True
        self.effects = {}           # attribute -> value, applied to every file
        self.current = -1
        self.loop_list = False
        self.view.onMediaEnd.connect(lambda: QTimer.singleShot(0, lambda: self.playlist_step(+1, at_end=True)))
        self.view.onMediaLoaded.connect(lambda _i: self.update_status())
        self.view.onMediaError.connect(lambda _i, m: self.statusBar().showMessage(m, 8000))
        self.view.onTimeUpdate.connect(lambda _t: self.update_status())
        self.own_panel = OwnPanel(self.view)
        self.own_panel.hide()
        self.build_playlist()
        self.build_layers()
        self.build_menus()
        self.resize(1100, 680)

    @property
    def box(self):
        return self.view.box

    # ---- playlist --------------------------------------------------------------------
    def add_files(self, files, play_first):
        first = self.list.count()
        for f in files:
            item = QListWidgetItem(os.path.basename(f))
            item.setData(Qt.UserRole, f)
            item.setToolTip(f)
            self.list.addItem(item)
        if play_first and self.list.count() > first:
            self.play_item(first)

    def play_item(self, row):
        if not 0 <= row < self.list.count():
            return False
        self.current = row
        self.list.setCurrentRow(row)
        for i in range(self.list.count()):
            font = self.list.item(i).font()
            font.setBold(i == row)
            self.list.item(i).setFont(font)
        box = self.box
        box.layers.clear()
        box.controlPanel.clearTimeRanges()
        layer = box.layers.add()
        path = self.list.item(row).data(Qt.UserRole)
        layer.name = os.path.basename(path)
        loaded = layer.load(path)
        self.refresh_layers()
        if not loaded:
            return False  # (the box shows the error)
        self.apply_effects_to(layer)
        box.zoom.zoomFit()
        box.controlPanel.play()
        self.setWindowTitle(f"{os.path.basename(path)} - LoupeMediaBox Media Player")
        self.update_status()
        return True

    def playlist_step(self, step, at_end=False):
        """next/previous entry; at the end of a file only when repeat is off"""
        if at_end and self.box.controlPanel.repeat:
            return
        if self.list.count() == 0:
            return
        nxt = self.current + step
        if nxt >= self.list.count():
            if at_end and not self.loop_list:
                return
            nxt = 0
        if nxt < 0:
            nxt = self.list.count() - 1
        self.play_item(nxt)

    def set_own_panel(self, own):
        self.view.setCustomControlPanel(self.own_panel if own else None)
        if own:
            self.own_panel.refresh()

    def apply_effects_to(self, layer):
        for attr, value in self.effects.items():
            setattr(layer.adjustments, attr, value)

    def set_effect(self, attr, value):
        self.effects[attr] = value
        for i in range(self.box.layers.count()):
            setattr(self.box.layers[i].adjustments, attr, value)

    def dragEnterEvent(self, e):
        if e.mimeData().hasUrls():
            e.acceptProposedAction()

    def dropEvent(self, e):
        files = [u.toLocalFile() for u in e.mimeData().urls() if u.isLocalFile()]
        self.add_files(files, self.box.layers.count() == 0)

    def build_playlist(self):
        dock = QDockWidget("Playlist", self)
        dock.setObjectName("playlist")
        w = QWidget()
        v = QVBoxLayout(w)
        v.setContentsMargins(4, 4, 4, 4)
        self.list = QListWidget()
        self.list.setDragDropMode(QListWidget.InternalMove)
        self.list.itemDoubleClicked.connect(lambda it: self.play_item(self.list.row(it)))
        v.addWidget(self.list)
        row = QHBoxLayout()

        def add(text, action):
            b = QPushButton(text)
            b.clicked.connect(action)
            row.addWidget(b)

        add("Add…", lambda: self.add_files(QFileDialog.getOpenFileNames(self, "Add to playlist", "", MEDIA_FILTER)[0], False))
        add("Remove", self.remove_current)
        add("Clear", self.clear_playlist)
        v.addLayout(row)
        loop = QCheckBox("Loop the playlist")
        loop.toggled.connect(lambda on: setattr(self, "loop_list", on))
        v.addWidget(loop)
        dock.setWidget(w)
        self.addDockWidget(Qt.RightDockWidgetArea, dock)
        self.playlist_dock = dock

    # ---- layers: more files at once, each with a start delay -------------------------
    # (the timeline is as long as the latest end: delay + duration of each layer)
    def add_layers(self, files):
        for f in files:
            layer = self.box.layers.add()
            layer.name = os.path.basename(f)
            if layer.load(f):
                self.apply_effects_to(layer)
        self.refresh_layers()
        self.layer_list.setCurrentRow(0)  # (the new top one)
        self.update_status()

    def selected_layer(self):
        # the layer list shows the top layer first
        row, n = self.layer_list.currentRow(), self.box.layers.count()
        return self.box.layers[n - 1 - row] if 0 <= row < n else None

    def refresh_layers(self):
        row = self.layer_list.currentRow()
        self.layer_list.blockSignals(True)
        self.layer_list.clear()
        layers = self.box.layers
        for i in reversed(range(layers.count())):
            layer = layers[i]
            text = layer.name
            if layer.delay > 0:
                text += f"  (+{layer.delay:.1f} s)"
            if not layer.visible:
                text += "  [hidden]"
            self.layer_list.addItem(text)
        self.layer_list.setCurrentRow(min(row, self.layer_list.count() - 1))
        self.layer_list.blockSignals(False)
        self.show_layer()

    def show_layer(self):
        # the selected layer's settings into the editors
        layer = self.selected_layer()
        for w in (self.delay_edit, self.opacity_edit, self.visible_check, self.remove_layer_button):
            w.setEnabled(layer is not None)
        if layer is None:
            return
        for w in (self.delay_edit, self.opacity_edit, self.visible_check):
            w.blockSignals(True)
        self.delay_edit.setValue(layer.delay)
        self.opacity_edit.setValue(round(layer.opacity * 100))
        self.visible_check.setChecked(layer.visible)
        for w in (self.delay_edit, self.opacity_edit, self.visible_check):
            w.blockSignals(False)

    def set_layer(self, attr, value, refresh=False):
        layer = self.selected_layer()
        if layer is not None:
            setattr(layer, attr, value)
            if refresh:
                self.refresh_layers()
                self.update_status()

    def remove_selected_layer(self):
        if self.selected_layer() is not None:
            self.box.layers.remove(self.box.layers.count() - 1 - self.layer_list.currentRow())
            self.refresh_layers()
            self.update_status()

    def build_layers(self):
        dock = QDockWidget("Layers", self)
        dock.setObjectName("layers")
        w = QWidget()
        v = QVBoxLayout(w)
        v.setContentsMargins(4, 4, 4, 4)
        self.layer_list = QListWidget()
        self.layer_list.currentRowChanged.connect(lambda _r: self.show_layer())
        v.addWidget(self.layer_list)
        form = QFormLayout()
        self.delay_edit = QDoubleSpinBox()
        self.delay_edit.setRange(0.0, 36000.0)
        self.delay_edit.setSingleStep(0.1)
        self.delay_edit.setDecimals(2)
        self.delay_edit.setSuffix(" s")
        self.delay_edit.valueChanged.connect(lambda d: self.set_layer("delay", d, True))
        form.addRow("Starts after", self.delay_edit)
        self.opacity_edit = QSpinBox()
        self.opacity_edit.setRange(0, 100)
        self.opacity_edit.setSuffix(" %")
        self.opacity_edit.valueChanged.connect(lambda o: self.set_layer("opacity", o / 100.0))
        form.addRow("Opacity", self.opacity_edit)
        self.visible_check = QCheckBox("Visible")
        self.visible_check.toggled.connect(lambda on: self.set_layer("visible", on, True))
        form.addRow("", self.visible_check)
        v.addLayout(form)
        row = QHBoxLayout()
        add = QPushButton("Add as layer…")
        add.clicked.connect(lambda: self.add_layers(QFileDialog.getOpenFileNames(self, "Add as layer", "", MEDIA_FILTER)[0]))
        row.addWidget(add)
        self.remove_layer_button = QPushButton("Remove")
        self.remove_layer_button.clicked.connect(self.remove_selected_layer)
        row.addWidget(self.remove_layer_button)
        v.addLayout(row)
        dock.setWidget(w)
        self.addDockWidget(Qt.RightDockWidgetArea, dock)
        self.layers_dock = dock
        self.show_layer()

    def remove_current(self):
        r = self.list.currentRow()
        if r < 0:
            return
        self.list.takeItem(r)
        if r == self.current:
            self.current = -1
            self.box.layers.clear()
            self.refresh_layers()
        elif r < self.current:
            self.current -= 1

    def clear_playlist(self):
        self.list.clear()
        self.current = -1
        self.box.layers.clear()
        self.refresh_layers()

    # ---- menus -----------------------------------------------------------------------
    def action(self, menu, text, key, slot):
        a = menu.addAction(text)
        if key:
            a.setShortcut(QKeySequence(key))
        a.triggered.connect(lambda _=False: slot())
        return a

    def toggle(self, menu, text, on, slot):
        a = menu.addAction(text)
        a.setCheckable(True)
        a.setChecked(on)
        a.toggled.connect(slot)
        return a

    def build_menus(self):
        box = self.box
        cp = box.controlPanel
        m = self.menuBar().addMenu("&Media")
        self.action(m, "&Open…", QKeySequence.Open, self.open_files)
        self.action(m, "&Add to playlist…", "Ctrl+Shift+O",
                    lambda: self.add_files(QFileDialog.getOpenFileNames(self, "Add to playlist", "", MEDIA_FILTER)[0], False))
        self.action(m, "Add as &layer…", "Ctrl+L",
                    lambda: self.add_layers(QFileDialog.getOpenFileNames(self, "Add as layer", "", MEDIA_FILTER)[0]))
        self.action(m, "Save &frame as…", "Ctrl+S", self.save_frame)
        m.addSeparator()
        self.action(m, "&Quit", QKeySequence.Quit, self.close)

        p = self.menuBar().addMenu("&Playback")
        self.action(p, "Play / pause", None, cp.togglePlay)
        self.action(p, "Stop", None, cp.stop)
        self.action(p, "Next frame", None, cp.nextFrame)
        self.action(p, "Previous frame", None, cp.prevFrame)
        p.addSeparator()
        self.action(p, "Next in playlist", "Ctrl+PgDown", lambda: self.playlist_step(+1))
        self.action(p, "Previous in playlist", "Ctrl+PgUp", lambda: self.playlist_step(-1))
        p.addSeparator()
        speed = p.addMenu("&Speed")
        group = QActionGroup(self)
        for s in (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0):
            a = self.toggle(speed, f"{s:g}x", s == 1.0, lambda on, s=s: on and setattr(cp, "speed", s))
            group.addAction(a)
        self.toggle(p, "&Repeat", False, lambda on: setattr(cp, "repeat", on))
        self.toggle(p, "Start playing when loaded", True, lambda on: setattr(cp, "autoPlay", on))

        r = self.menuBar().addMenu("&Time ranges")
        self.action(r, "Mark start (I)", None, cp.markTimeRangeStart)
        self.action(r, "Mark end (O)", None, cp.markTimeRangeEnd)
        self.action(r, "Select next (PgDown)", None, cp.selectNextTimeRange)
        self.action(r, "Select previous (PgUp)", None, cp.selectPrevTimeRange)
        self.action(r, "Delete selected (Del)", None, cp.removeSelectedTimeRange)
        self.action(r, "Clear all", None, cp.clearTimeRanges)
        r.addSeparator()
        self.toggle(r, "Play the selected range only", False, lambda on: setattr(cp, "playSelectedTimeRangeOnly", on))
        self.toggle(r, "Time ranges enabled", True, lambda on: setattr(cp, "timeRangesEnabled", on))

        a = self.menuBar().addMenu("&Audio")
        self.toggle(a, "&Mute", False, lambda on: setattr(cp, "muted", on))
        self.action(a, "Volume up", "Ctrl+Up", lambda: setattr(cp, "volume", min(100.0, cp.volume + 10)))
        self.action(a, "Volume down", "Ctrl+Down", lambda: setattr(cp, "volume", max(0.0, cp.volume - 10)))

        v = self.menuBar().addMenu("&Video")
        self.toggle(v, "Enhanced &still frame (paused)", True, lambda on: setattr(cp, "stillEnhancement", on))
        self.action(v, "&Effects…", "Ctrl+E", self.show_effects)
        self.action(v, "Rotate 90°", "Ctrl+R", self.rotate)
        hw = v.addMenu("&Hardware decoding")
        hws = QActionGroup(self)
        hws.addAction(self.toggle(hw, "Off (CPU)", True, lambda on: on and setattr(box, "hardwareDecoding", lmb.HardwareDecoding.Off)))
        hws.addAction(self.toggle(hw, "Automatic (GPU if available)", False,
                                  lambda on: on and setattr(box, "hardwareDecoding", lmb.HardwareDecoding.Auto)))

        w = self.menuBar().addMenu("V&iew")
        self.action(w, "&Fullscreen", "F11", lambda: setattr(box, "fullscreen", not box.fullscreen))
        self.action(w, "Fit", "Ctrl+0", box.zoom.zoomFit)
        self.action(w, "Original size", "Ctrl+1", box.zoom.zoomOriginal)
        w.addSeparator()
        panels = QActionGroup(self)
        panels.addAction(self.toggle(w, "Built-in control panel", True, lambda on: on and self.set_own_panel(False)))
        panels.addAction(self.toggle(w, "Own control panel (Qt widgets)", False, lambda on: on and self.set_own_panel(True)))
        self.toggle(w, "Timeline preview on hover", True, lambda on: setattr(cp, "hoverPreview", on))
        self.toggle(w, "Minimap", False, lambda on: setattr(box.minimap, "visible", on))
        w.addAction(self.playlist_dock.toggleViewAction())
        w.addAction(self.layers_dock.toggleViewAction())

    def open_files(self):
        files = QFileDialog.getOpenFileNames(self, "Open", "", MEDIA_FILTER)[0]
        if files:
            self.list.clear()
            self.add_files(files, True)

    def save_frame(self):
        path = QFileDialog.getSaveFileName(self, "Save frame", "frame.png", "Images (*.png *.jpg *.webp *.tif *.bmp)")[0]
        if path and not self.box.save(path):
            self.statusBar().showMessage("Saving failed", 5000)

    def rotate(self):
        for i in range(self.box.layers.count()):
            layer = self.box.layers[i]
            layer.rotation = lmb.Rotation((int(layer.rotation) + 1) % 4)

    def show_effects(self):
        dlg = QDialog(self)
        dlg.setAttribute(Qt.WA_DeleteOnClose)
        dlg.setWindowTitle("Effects")
        form = QFormLayout(dlg)
        sliders = []
        for label, attr, (lo, hi), scale in EFFECTS:
            s = QSlider(Qt.Horizontal)
            s.setRange(lo, hi)
            value = self.effects.get(attr, DEFAULTS.get(attr, 0.0))
            s.setValue(round(value / scale))
            text = QLabel(f"{value:.3g}")
            text.setMinimumWidth(40)

            def changed(v, attr=attr, scale=scale, text=text):
                text.setText(f"{v * scale:.3g}")
                self.set_effect(attr, v * scale)

            s.valueChanged.connect(changed)
            sliders.append((s, attr, scale))
            row = QHBoxLayout()
            row.addWidget(s, 1)
            row.addWidget(text)
            form.addRow(label, row)
        reset = QPushButton("Reset")
        reset.clicked.connect(lambda: [s.setValue(round(DEFAULTS.get(attr, 0.0) / scale)) for s, attr, scale in sliders])
        form.addRow(reset)
        dlg.show()

    def update_status(self):
        box = self.box
        if box.layers.count() == 0:
            self.statusBar().clearMessage()
            return
        layer = box.layers[0]
        w, h = layer.size()
        cp = box.controlPanel
        text = f"{w} x {h}   {format_time(cp.currentTime)} / {format_time(cp.duration)}   {cp.speed:g}x"
        if layer.isHardwareDecoded():
            text += "   GPU"
        if layer.isStillEnhanced():
            text += "   enhanced still"
        if box.layers.count() > 1:
            text += f"   {box.layers.count()} layers"
        self.statusBar().showMessage(text)


def self_test(player, path):
    """Headless check for CTest: plays the file, uses the panels, ranges, speed and effects."""
    failures = []

    def check(ok, what):
        if not ok:
            print("FAILED:", what)
            failures.append(what)

    def wait(ms):
        end = time.monotonic() + ms / 1000.0
        while time.monotonic() < end:
            QApplication.processEvents()
            time.sleep(0.005)

    box = player.box
    cp = box.controlPanel
    player.add_files([path, path], True)
    check(box.layers.count() == 1 and box.layers[0].isMedia(), "the file loads as media")
    wait(300)
    check(cp.duration > 0, "duration known")
    cp.pause()
    cp.currentTime = 0.4
    wait(100)
    cp.markTimeRangeStart()
    cp.currentTime = 0.8
    wait(100)
    cp.markTimeRangeEnd()
    check(cp.selectedTimeRange == 0, "a time range was made and selected")
    cp.speed = 2.0
    player.set_own_panel(True)
    wait(100)
    player.set_own_panel(False)
    player.set_effect("brightness", 0.1)
    player.set_effect("shadows", 0.3)
    check(abs(box.layers[0].adjustments.brightness - 0.1) < 1e-9, "effects reach the layer")
    cp.clearTimeRanges()  # (else the end of the range ends the file: the playlist moves on by itself)
    cp.currentTime = 0.0
    cp.play()
    wait(300)
    before = player.current
    player.playlist_step(+1)
    check(box.layers.count() == 1 and player.current == (before + 1) % 2, "the next playlist entry plays")
    check(abs(box.layers[0].adjustments.shadows - 0.3) < 1e-9, "effects stay for the next entry")
    # a second file as a layer that starts 0.5 s later: the timeline gets longer by that
    cp.pause()
    alone = cp.duration
    player.add_layers([path])
    check(box.layers.count() == 2 and player.layer_list.count() == 2 and player.layer_list.currentRow() == 0, "added as the top layer")
    player.delay_edit.setValue(0.5)
    check(abs(box.layers[1].delay - 0.5) < 1e-9, "the delay reaches the layer")
    check(abs(cp.duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end")
    player.opacity_edit.setValue(50)
    check(abs(box.layers[1].opacity - 0.5) < 1e-9, "the opacity reaches the layer")
    cp.currentTime = 0.2
    wait(100)
    player.remove_selected_layer()
    check(box.layers.count() == 1 and abs(cp.duration - alone) < 0.05, "removed again")
    box.fullscreen = True
    wait(100)
    box.fullscreen = False
    wait(100)
    print(f"media player self test: {len(failures)} failure(s)" if failures else "media player self test: OK")
    return 1 if failures else 0


def main():
    app = QApplication(sys.argv)
    player = Player()
    args = sys.argv[1:]
    player.show()
    if len(args) == 2 and args[0] == "--selftest":
        return self_test(player, args[1])
    player.add_files(args, True)
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
