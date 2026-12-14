#!/usr/bin/env python3
"""lmb_py_example: PySide6 example of the LoupeMediaBox widget (Python adapter).

usage: lmb_py_example.py [--screenshot out.png] [image ...]

Run from the repository root with the venv that has PySide6:
    PYTHONPATH=adapters/python .venv/bin/python examples/python/lmb_py_example.py image.png
The core library is found in build/*/bin automatically (or set LMB_CORE_LIBRARY).
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "adapters" / "python"))

from PySide6.QtCore import QDateTime, Qt, QTimer
from PySide6.QtGui import QAction, QKeySequence
from PySide6.QtWidgets import (QApplication, QCheckBox, QComboBox, QDockWidget, QFileDialog, QFormLayout, QHBoxLayout,
                               QLabel, QListWidget, QListWidgetItem, QMainWindow, QMessageBox, QPlainTextEdit,
                               QPushButton, QSlider, QVBoxLayout, QWidget)

import loupemediabox as lmb
from loupemediabox.qt import LoupeMediaBoxWidget

MODIFIER_CHOICES = [
    ("none", lmb.Modifiers.None_), ("Ctrl", lmb.Modifiers.Ctrl), ("Shift", lmb.Modifiers.Shift),
    ("Alt", lmb.Modifiers.Alt), ("AltGr", lmb.Modifiers.AltGr),
    ("Ctrl+Alt", lmb.Modifiers.Ctrl | lmb.Modifiers.Alt), ("Shift+Alt", lmb.Modifiers.Shift | lmb.Modifiers.Alt),
]


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle(f"LoupeMediaBox – Python demo (core {lmb.version()})")
        self.box = LoupeMediaBoxWidget()
        self.setCentralWidget(self.box)
        self._createToolBar()
        self._createSettingsDock()
        self._createLayerDock()
        self._createEventDock()
        self.zoomLabel = QLabel("100 %")
        self.posLabel = QLabel()
        self.statusBar().addPermanentWidget(self.posLabel)
        self.statusBar().addPermanentWidget(self.zoomLabel)
        self._connectEvents()
        self.resize(1280, 800)

    def openFiles(self, files):
        for f in files:
            self.box.addLayerFromFile(f)

    # ---- UI ----
    def _createToolBar(self):
        tb = self.addToolBar("Main")
        tb.setMovable(False)

        def add(text, key, fn, checkable=False):
            a = QAction(text, self)
            a.setShortcut(QKeySequence(key))
            a.setCheckable(checkable)
            a.triggered.connect(fn)
            tb.addAction(a)
            return a

        add("Open…", QKeySequence.Open, lambda: self.openFiles(
            QFileDialog.getOpenFileNames(self, "Open images", "", "Images (*.png *.bmp);;All files (*)")[0]))
        add("Save composite…", QKeySequence.Save, self._saveComposite)
        tb.addSeparator()
        z = self.box.zoom
        add("Fit", Qt.Key_F, z.zoomFit)
        add("Fill", Qt.Key_G, z.zoomFill)
        add("100 %", Qt.Key_1, z.zoomOriginal)
        add("Zoom in", Qt.Key_Plus, z.zoomIn)
        add("Zoom out", Qt.Key_Minus, z.zoomOut)
        tb.addSeparator()
        add("Pan mode", Qt.Key_P, lambda on: z.enterPanMode() if on else z.exitPanMode(), True)
        add("Zoom mode", Qt.Key_Z, lambda on: z.enterZoomMode() if on else z.exitZoomMode(), True)

    def _saveComposite(self):
        path, _ = QFileDialog.getSaveFileName(self, "Save composite", "composite.png", "PNG (*.png)")
        if path:
            try:
                self.box.box.save(path)
            except OSError as e:
                QMessageBox.warning(self, "Save", str(e))

    def _modifierCombo(self, apply):
        c = QComboBox()
        for label, value in MODIFIER_CHOICES:
            c.addItem(label, int(value))
        c.currentIndexChanged.connect(lambda: apply(lmb.Modifiers(c.currentData())))
        return c

    def _createSettingsDock(self):
        z = self.box.zoom
        w = QWidget()
        form = QFormLayout(w)
        form.addRow("Wheel zoom keys", self._modifierCombo(lambda m: setattr(z, "wheelModifiers", m)))
        form.addRow("Pan keys", self._modifierCombo(lambda m: setattr(z, "panModifiers", m)))

        button = QComboBox()
        for b in (lmb.MouseButton.Left, lmb.MouseButton.Middle, lmb.MouseButton.Right):
            button.addItem(b.name, int(b))
        button.currentIndexChanged.connect(lambda: setattr(z, "panButton", button.currentData()))
        form.addRow("Pan button", button)

        axis = QComboBox()
        axis.addItems(["Both", "Horizontal only", "Vertical only"])
        axis.currentIndexChanged.connect(lambda i: setattr(z, "panAxis", i))
        form.addRow("Pan axis", axis)

        lockZoom = QCheckBox("Lock zoom")
        lockZoom.toggled.connect(lambda on: setattr(z, "zoomLocked", on))
        lockPan = QCheckBox("Lock pan")
        lockPan.toggled.connect(lambda on: setattr(z, "panLocked", on))
        form.addRow(lockZoom)
        form.addRow(lockPan)

        interp = QComboBox()
        interp.addItems(["Auto", "Nearest", "Bilinear"])
        interp.currentIndexChanged.connect(lambda i: setattr(z, "interpolation", i))
        form.addRow("Interpolation", interp)

        transparency = QComboBox()
        transparency.addItems(["Checkerboard", "Solid color"])
        transparency.currentIndexChanged.connect(lambda i: setattr(self.box, "transparencyBackground", i))
        form.addRow("Transparency", transparency)

        dock = QDockWidget("View settings")
        dock.setWidget(w)
        self.addDockWidget(Qt.RightDockWidgetArea, dock)

    def _createLayerDock(self):
        w = QWidget()
        v = QVBoxLayout(w)
        self.layerList = QListWidget()
        self.layerList.setMinimumHeight(140)
        v.addWidget(self.layerList)
        row = QHBoxLayout()
        row.addWidget(QLabel("Opacity"))
        self.opacity = QSlider(Qt.Horizontal)
        self.opacity.setRange(0, 100)
        row.addWidget(self.opacity)
        v.addLayout(row)
        buttons = QHBoxLayout()
        for text, fn in (("Up", lambda: self._moveSelected(+1)), ("Down", lambda: self._moveSelected(-1)),
                         ("Remove", self._removeSelected)):
            b = QPushButton(text)
            b.clicked.connect(fn)
            buttons.addWidget(b)
        v.addLayout(buttons)

        self.layerList.itemChanged.connect(self._itemChanged)
        self.layerList.currentRowChanged.connect(self._selectionChanged)
        self.opacity.valueChanged.connect(self._opacityChanged)

        dock = QDockWidget("Layers")
        dock.setWidget(w)
        self.addDockWidget(Qt.RightDockWidgetArea, dock)

    def _createEventDock(self):
        self.log = QPlainTextEdit()
        self.log.setReadOnly(True)
        self.log.setMaximumBlockCount(500)
        dock = QDockWidget("Events")
        dock.setWidget(self.log)
        self.addDockWidget(Qt.BottomDockWidgetArea, dock)

    # ---- events ----
    def _connectEvents(self):
        b = self.box
        b.onZoomChange.connect(lambda f: (self.zoomLabel.setText(f"{f * 100:.1f} %"), self._log(f"onZoomChange({f:.4f})")))
        b.onPan.connect(lambda x, y: self._log(f"onPan({x:.1f}, {y:.1f})", coalesce=True))
        b.onMouseMove.connect(lambda _w, img, inside: self.posLabel.setText(
            f"x {int(img.x())}  y {int(img.y())}" if inside else ""))
        b.onLayerAdd.connect(lambda i: (self._log(f"onLayerAdd({i})"), self._refreshLayers()))
        b.onLayerRemove.connect(lambda i: (self._log(f"onLayerRemove({i})"), QTimer.singleShot(0, self._refreshLayers)))
        b.onLayerReorder.connect(lambda i: (self._log(f"onLayerReorder({i})"), self._refreshLayers(i)))
        b.onLayerVisibilityChange.connect(lambda i, v: self._log(f"onLayerVisibilityChange({i}, {v})"))
        b.onMediaLoaded.connect(lambda i: (self._log(f"onMediaLoaded({i})"), self._refreshLayers(i)))
        b.onMediaError.connect(lambda i, m: (self._log(f'onMediaError({i}, "{m}")'), self.statusBar().showMessage(m, 5000),
                                             self._refreshLayers()))

    _lastCoalesced = False

    def _log(self, text, coalesce=False):
        line = QDateTime.currentDateTime().toString("HH:mm:ss.zzz  ") + text
        if coalesce and self._lastCoalesced:
            c = self.log.textCursor()
            c.movePosition(c.MoveOperation.End)
            c.select(c.SelectionType.BlockUnderCursor)
            c.removeSelectedText()
        self.log.appendPlainText(line)
        self._lastCoalesced = coalesce

    # ---- layer list (top layer first; the core has index 0 at the bottom) ----
    def _refreshLayers(self, select=-1):
        self.layerList.blockSignals(True)
        self.layerList.clear()
        layers = list(self.box.layers)
        for i in range(len(layers) - 1, -1, -1):
            l = layers[i]
            text = Path(l.name).name or f"Layer {i}"
            if l.hasError():
                text += f"  ({l.errorMessage()})"
            else:
                w, h = l.size()
                if w > 0:
                    text += f"  {w}×{h}"
            item = QListWidgetItem(text, self.layerList)
            item.setFlags(item.flags() | Qt.ItemIsUserCheckable)
            item.setCheckState(Qt.Checked if l.visible else Qt.Unchecked)
            item.setData(Qt.UserRole, i)
            if i == select:
                self.layerList.setCurrentItem(item)
        self.layerList.blockSignals(False)
        self.opacity.setEnabled(self._selected() >= 0)

    def _selected(self):
        item = self.layerList.currentItem()
        return item.data(Qt.UserRole) if item else -1

    def _itemChanged(self, item):
        self.box.layers[item.data(Qt.UserRole)].visible = item.checkState() == Qt.Checked

    def _selectionChanged(self):
        i = self._selected()
        self.opacity.setEnabled(i >= 0)
        if i >= 0:
            self.opacity.blockSignals(True)
            self.opacity.setValue(round(self.box.layers[i].opacity * 100))
            self.opacity.blockSignals(False)

    def _opacityChanged(self, value):
        i = self._selected()
        if i >= 0:
            self.box.layers[i].opacity = value / 100

    def _moveSelected(self, delta):
        i = self._selected()
        if i >= 0 and 0 <= i + delta < len(self.box.layers):
            self.box.layers.move(i, i + delta)

    def _removeSelected(self):
        i = self._selected()
        if i >= 0:
            self.box.layers.remove(i)


def main():
    app = QApplication(sys.argv)
    args = sys.argv[1:]
    screenshot = None
    if "--screenshot" in args:
        i = args.index("--screenshot")
        screenshot = args[i + 1]
        del args[i:i + 2]
    w = MainWindow()
    w.show()
    w.openFiles(args)
    if screenshot:
        QTimer.singleShot(300, lambda: app.exit(0 if w.grab().save(screenshot) else 1))
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
