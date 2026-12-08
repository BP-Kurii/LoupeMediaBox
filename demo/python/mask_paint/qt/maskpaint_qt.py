#!/usr/bin/env python3
"""LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in Python with PySide6.

A label map over the image (class colors with an opacity), a pixel-exact brush with the
library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG
(../mask_core.py, shared with the Tk version).

    python3 maskpaint_qt.py [image [mask.png]]
    python3 maskpaint_qt.py --selftest out-dir     (headless: QT_QPA_PLATFORM=offscreen)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import mask_core as mc  # noqa: E402  (also puts loupemediabox on the path)
import ui_actions  # noqa: E402  (demo/python/ui_actions.py)

try:
    from PySide6.QtCore import Qt  # noqa: E402
except ImportError:
    print("PySide6 is needed: pip install PySide6")
    sys.exit(77)  # (CTest: skipped)
from PySide6.QtGui import QColor, QIcon, QKeySequence, QPixmap  # noqa: E402
from PySide6.QtWidgets import (QApplication, QCheckBox, QFileDialog, QLabel, QListWidget, QListWidgetItem, QMainWindow,  # noqa: E402
                               QRadioButton, QSlider, QVBoxLayout, QWidget)

import loupemediabox as lmb  # noqa: E402
from loupemediabox.qt import LoupeMediaBoxWidget  # noqa: E402


class MaskPaint(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("LoupeMediaBox Mask Paint")
        self.view = LoupeMediaBoxWidget()
        self.setCentralWidget(self.view)
        self._updating = False
        self.tool_buttons = {}
        self.core = mc.MaskCore(self.view.box, self.refresh, lambda m: self.statusBar().showMessage(m, 6000))
        self.view.box.onEditHover.connect(lambda e: self.show_pixel(e.x, e.y))
        self.view.box.onEditMove.connect(lambda e: self.show_pixel(e.x, e.y))
        self.build_panel()
        self.build_menus()
        self.resize(1200, 800)
        self.refresh()

    def build_panel(self):
        panel = QWidget()
        panel.setAutoFillBackground(True)
        v = QVBoxLayout(panel)
        v.setContentsMargins(6, 6, 6, 6)
        for tool in mc.TOOLS:
            r = QRadioButton(mc.TOOL_LABELS[tool])
            r.toggled.connect(lambda on, t=tool: on and not self._updating and self.core.set_tool(t))
            self.tool_buttons[tool] = r
            v.addWidget(r)
        v.addWidget(QLabel("Classes"))
        self.classes = QListWidget()
        for i, (name, (r_, g, b, a)) in enumerate(mc.CLASSES):
            swatch = QPixmap(14, 14)
            swatch.fill(QColor(r_, g, b, 255 if a else 0))
            self.classes.addItem(QListWidgetItem(QIcon(swatch), f"{i}  {name}"))
        self.classes.currentRowChanged.connect(lambda row: row >= 0 and setattr(self.core, "active_class", row))
        v.addWidget(self.classes, 1)

        def slider(name, lo, hi, value, apply):
            label = QLabel(f"{name}: {value}")
            s = QSlider(Qt.Horizontal)
            s.setRange(lo, hi)
            s.setValue(value)
            s.valueChanged.connect(lambda x: (label.setText(f"{name}: {x}"), apply(x)))
            v.addWidget(label)
            v.addWidget(s)
            return s

        self.size = slider("Brush radius (px)", 0, 100, self.core.radius, self.core.set_radius)
        slider("Fill tolerance", 0, 255, self.core.tolerance, lambda x: setattr(self.core, "tolerance", x))
        slider("Mask opacity %", 0, 100, 60, lambda x: self.core.set_overlay_opacity(x / 100.0))
        show = QCheckBox("Show the mask")
        show.setChecked(True)
        show.toggled.connect(self.core.set_overlay_visible)
        v.addWidget(show)
        self.view.setDockWidget(lmb.DockSide.Right, panel)
        self.view.box.docks.right.mode = lmb.DockMode.Pinned
        self.view.box.docks.right.size = 220

    def build_menus(self):
        b = self.view.box

        def action(menu, text, key, slot):
            a = menu.addAction(text)
            if key:
                a.setShortcut(QKeySequence(key))
            a.triggered.connect(lambda _=False: slot())

        f = self.menuBar().addMenu("&File")
        action(f, "&Open image…", QKeySequence.Open, self.open_image)
        action(f, "&Load mask…", "Ctrl+L", self.load_mask)
        action(f, "&Save mask…", QKeySequence.Save, self.save_mask)
        action(f, "Save the colored &overlay…", None, self.save_overlay)
        f.addSeparator()
        action(f, "&Quit", QKeySequence.Quit, self.close)
        e = self.menuBar().addMenu("&Edit")
        action(e, "&Undo", QKeySequence.Undo, self.core.undo)
        action(e, "&Redo", QKeySequence.Redo, self.core.redo)
        action(e, "Smaller brush", "[", lambda: self.size.setValue(self.size.value() - 1))
        action(e, "Larger brush", "]", lambda: self.size.setValue(self.size.value() + 1))
        ui_actions.add_qt_actions(self.core.actions(), {"Edit": e, "Select": self.menuBar().addMenu("&Select")})
        w = self.menuBar().addMenu("&View")
        action(w, "Fit", "Ctrl+0", b.zoom.zoomFit)
        action(w, "100 %", "Ctrl+1", b.zoom.zoomOriginal)
        grid = w.addAction("Pixel grid")
        grid.setCheckable(True)
        grid.setChecked(True)
        grid.toggled.connect(lambda on: setattr(b.editing, "pixelGrid", on))

    def open_image(self):
        path = QFileDialog.getOpenFileName(self, "Open image")[0]
        if path and self.core.open_image(path):
            self.setWindowTitle(os.path.basename(path) + " - LoupeMediaBox Mask Paint")

    def load_mask(self):
        path = QFileDialog.getOpenFileName(self, "Load mask", "", "Mask (*.png)")[0]
        if path:
            self.core.load_mask(path)

    def save_mask(self):
        path = QFileDialog.getSaveFileName(self, "Save mask", "mask.png", "Mask (*.png)")[0]
        if path:
            self.core.save_mask(path)

    def save_overlay(self):
        path = QFileDialog.getSaveFileName(self, "Save overlay", "overlay.png", "PNG (*.png)")[0]
        if path:
            try:
                self.core.save_overlay(path)
            except OSError as e:
                self.statusBar().showMessage(str(e), 6000)

    def show_pixel(self, x, y):
        c = self.core.label_at(x, y)
        if c >= 0:
            self.statusBar().showMessage(f"x {x}  y {y}   class {c} ({mc.CLASSES[c][0]})")

    def refresh(self):
        self._updating = True
        for tool, r in self.tool_buttons.items():
            r.setChecked(tool == self.core.tool)
        if hasattr(self, "classes") and self.classes.currentRow() != self.core.active_class:
            self.classes.setCurrentRow(self.core.active_class)
        self._updating = False


def main():
    app = QApplication(sys.argv)
    w = MaskPaint()
    w.show()
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--selftest":
        return mc.self_test(w.core, args[1], QApplication.processEvents)
    if args and w.core.open_image(args[0]) and len(args) > 1:
        w.core.load_mask(args[1])
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
