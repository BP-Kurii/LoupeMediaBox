#!/usr/bin/env python3
"""LoupeMediaBox demo: an image editor like GIMP/Photoshop, in Python with PySide6.

Tools left and the layers panel right in the box's dock areas (pinned; Tab hides both):
layers and groups, styles, masks, transforms, effects, the document, .lmb open/save,
export, and brush / eraser / mask painting with undo (../editor_core.py).

    python3 imageeditor_qt.py [images...]
    python3 imageeditor_qt.py --selftest out-dir     (headless: QT_QPA_PLATFORM=offscreen)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import editor_core as ec  # noqa: E402  (also puts loupemediabox on the path)
import ui_actions  # noqa: E402  (demo/python/ui_actions.py)
import style_dialog  # noqa: E402  (demo/python/style_dialog.py)

try:
    from PySide6.QtCore import Qt, QTimer  # noqa: E402
except ImportError:
    print("PySide6 is needed: pip install PySide6")
    sys.exit(77)  # (CTest: skipped)
from PySide6.QtGui import QColor, QKeySequence  # noqa: E402
from PySide6.QtWidgets import (QApplication, QCheckBox, QColorDialog, QComboBox, QDialog, QDoubleSpinBox, QFileDialog,  # noqa: E402
                               QFormLayout, QGroupBox, QHBoxLayout, QInputDialog, QLabel, QLineEdit, QMainWindow,
                               QPushButton, QSlider, QToolButton, QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget)

import loupemediabox as lmb  # noqa: E402
from loupemediabox.qt import LoupeMediaBoxWidget  # noqa: E402


class Editor(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("LoupeMediaBox Image Editor")
        self.view = LoupeMediaBoxWidget()
        self.setCentralWidget(self.view)
        self._refresh_pending = False
        self._updating = False
        self.core = ec.EditorCore(self.view.box, self.schedule_refresh)
        b = self.view.box
        for s in (b.onLayerAdd, b.onLayerRemove, b.onLayerReorder, b.onLayerVisibilityChange):
            s.connect(lambda *_: self.schedule_refresh())
        self.build_tools()
        self.build_layers()
        self.build_menus()
        self.resize(1300, 820)
        self.refresh()

    @property
    def box(self):
        return self.view.box

    # ---- panels ----
    def build_tools(self):
        panel = QWidget()
        panel.setAutoFillBackground(True)
        v = QVBoxLayout(panel)
        v.setContentsMargins(6, 6, 6, 6)
        self.tool_buttons = {}
        for tool in ec.TOOLS:
            btn = QToolButton()
            btn.setText(ec.TOOL_LABELS[tool])
            btn.setCheckable(True)
            btn.setSizePolicy(btn.sizePolicy().horizontalPolicy().Expanding, btn.sizePolicy().verticalPolicy())
            btn.clicked.connect(lambda _=False, t=tool: self.core.set_tool(t))
            self.tool_buttons[tool] = btn
            v.addWidget(btn)
        self.color_button = QPushButton("Color")
        self.color_button.clicked.connect(self.pick_color)
        v.addWidget(self.color_button)
        v.addWidget(QLabel("Size"))
        size = QSlider(Qt.Horizontal)
        size.setRange(0, 200)
        size.setValue(8)
        size.valueChanged.connect(lambda r: setattr(self.box.editing, "brushRadius", float(r)))
        v.addWidget(size)
        v.addWidget(QLabel("Strength"))
        strength = QSlider(Qt.Horizontal)
        strength.setRange(1, 100)
        strength.setValue(100)
        strength.valueChanged.connect(lambda s: setattr(self.core, "strength", s / 100.0))
        v.addWidget(strength)
        v.addStretch(1)
        self.view.setDockWidget(lmb.DockSide.Left, panel)
        self.box.docks.left.mode = lmb.DockMode.Pinned
        self.box.docks.left.size = 140
        self.update_color_button()

    def pick_color(self):
        r, g, b_, a = self.core.color
        c = QColorDialog.getColor(QColor(r, g, b_, a), self, "Brush color", QColorDialog.ShowAlphaChannel)
        if c.isValid():
            self.core.color = (c.red(), c.green(), c.blue(), c.alpha())
            self.update_color_button()

    def update_color_button(self):
        r, g, b_, a = self.core.color
        self.color_button.setStyleSheet(f"background: rgba({r},{g},{b_},{a})")

    def build_layers(self):
        panel = QWidget()
        panel.setAutoFillBackground(True)
        v = QVBoxLayout(panel)
        v.setContentsMargins(6, 6, 6, 6)
        self.tree = QTreeWidget()
        self.tree.setColumnCount(3)
        self.tree.setHeaderLabels(["Layer", "Style", ""])
        self.tree.currentItemChanged.connect(self.item_selected)
        self.tree.itemChanged.connect(self.item_changed)
        v.addWidget(self.tree, 1)
        row = QHBoxLayout()

        def button(text, tip, action):
            btn = QToolButton()
            btn.setText(text)
            btn.setToolTip(tip)
            btn.clicked.connect(lambda _=False: action())
            row.addWidget(btn)

        button("+", "New layer", self.core.add_empty_layer)
        button("G", "New group", self.core.add_group)
        button("Open", "Open an image as a layer", self.import_layer)
        button("↑", "Up", lambda: self.core.move_current(+1))
        button("↓", "Down", lambda: self.core.move_current(-1))
        button("→G", "Into the group below", self.core.into_group_below)
        button("G←", "Out of the group", self.core.out_of_group)
        button("✕", "Delete", self.core.remove_current)
        v.addLayout(row)
        self.props = QGroupBox("Layer")
        form = QFormLayout(self.props)
        self.name = QLineEdit()
        self.name.editingFinished.connect(lambda: self.set_prop("name", self.name.text()))
        form.addRow("Name", self.name)
        self.opacity = QSlider(Qt.Horizontal)
        self.opacity.setRange(0, 100)
        self.opacity.valueChanged.connect(lambda val: self.set_prop("opacity", val / 100.0))
        form.addRow("Opacity", self.opacity)
        self.blend = QComboBox()
        self.blend.addItems([m.name for m in ec.BLEND_MODES])
        self.blend.currentIndexChanged.connect(lambda i: self.set_prop("blendMode", ec.BLEND_MODES[i]))
        form.addRow("Blend", self.blend)
        self.scope = QComboBox()
        self.scope.addItems(["Global", "Within group", "Layer below only"])
        self.scope.currentIndexChanged.connect(lambda i: self.set_prop("blendScope", ec.SCOPES[i]))
        form.addRow("Scope", self.scope)
        mask_row = QHBoxLayout()
        add_mask = QPushButton("Add mask")
        add_mask.clicked.connect(lambda: self.core.add_mask())
        mask_row.addWidget(add_mask)
        clear_mask = QPushButton("Remove")
        clear_mask.clicked.connect(lambda: self.core.current is not None and (self.core.current.clearMask(), self.refresh()))
        mask_row.addWidget(clear_mask)
        self.mask_on = QCheckBox("on")
        self.mask_on.toggled.connect(lambda on: self.set_prop("maskEnabled", on))
        mask_row.addWidget(self.mask_on)
        self.mask_inv = QCheckBox("inverted")
        self.mask_inv.toggled.connect(lambda on: self.set_prop("maskInverted", on))
        mask_row.addWidget(self.mask_inv)
        form.addRow("Mask", mask_row)

        def spin(lo, hi, step):
            s = QDoubleSpinBox()
            s.setRange(lo, hi)
            s.setSingleStep(step)
            s.setDecimals(1)
            s.valueChanged.connect(lambda _v: self.apply_transform())
            return s

        self.tx, self.ty = spin(-100000, 100000, 1), spin(-100000, 100000, 1)
        self.tscale, self.tangle = spin(1, 10000, 5), spin(-180, 180, 5)
        pos = QHBoxLayout()
        pos.addWidget(self.tx)
        pos.addWidget(self.ty)
        form.addRow("Position", pos)
        form.addRow("Scale %", self.tscale)
        form.addRow("Angle °", self.tangle)
        flips = QHBoxLayout()
        self.flip_h, self.flip_v = QCheckBox("mirror ↔"), QCheckBox("mirror ↕")
        for c in (self.flip_h, self.flip_v):
            c.toggled.connect(lambda _on: self.apply_transform())
            flips.addWidget(c)
        form.addRow("", flips)
        extra = QHBoxLayout()
        reset = QPushButton("Reset transform")
        reset.clicked.connect(lambda: self.core.current is not None and (self.core.current.transform.reset(), self.refresh()))
        extra.addWidget(reset)
        effects = QPushButton("Effects…")
        effects.clicked.connect(self.show_effects)
        extra.addWidget(effects)
        layer_style = QPushButton("Layer Style…")
        layer_style.setToolTip("Drop shadow, glows, bevel & emboss, stroke, overlays (drawn by the library)")
        layer_style.clicked.connect(lambda: style_dialog.edit_layer_style_qt(self.core, self))
        extra.addWidget(layer_style)
        form.addRow(extra)
        v.addWidget(self.props)
        self.view.setDockWidget(lmb.DockSide.Right, panel)
        self.box.docks.right.mode = lmb.DockMode.Pinned
        self.box.docks.right.size = 340

    def item_selected(self, item, _previous):
        # (refresh() sets the current item itself: no select() and no new refresh for that)
        if item is None or self._updating:
            return
        layer = item.data(0, Qt.UserRole)
        if layer is not self.core.current:
            self.core.select(layer)

    def item_changed(self, item, column):
        if column == 0 and not self._updating:
            layer = item.data(0, Qt.UserRole)
            if layer is not None:
                layer.visible = item.checkState(0) == Qt.Checked

    def set_prop(self, name, value):
        c = self.core.current
        if c is None or self._updating:
            return
        setattr(c, name, value)
        if name in ("name", "opacity", "blendMode"):
            self.schedule_refresh()

    def apply_transform(self):
        c = self.core.current
        if c is None or self._updating or c.isGroup():
            return
        t = c.transform
        t.x, t.y = self.tx.value(), self.ty.value()
        t.scaleX = t.scaleY = self.tscale.value() / 100.0
        t.angle = self.tangle.value()
        t.flipHorizontal, t.flipVertical = self.flip_h.isChecked(), self.flip_v.isChecked()

    def show_effects(self):
        layer = self.core.current
        if layer is None:
            return
        dlg = QDialog(self)
        dlg.setAttribute(Qt.WA_DeleteOnClose)
        dlg.setWindowTitle("Effects: " + layer.name)
        form = QFormLayout(dlg)
        for label, attr, lo, hi in ec.EFFECTS:
            s = QSlider(Qt.Horizontal)
            s.setRange(0, 1000)
            s.setValue(round((getattr(layer.adjustments, attr) - lo) / (hi - lo) * 1000))
            s.valueChanged.connect(lambda val, attr=attr, lo=lo, hi=hi: self.core.set_effect(attr, lo + (hi - lo) * val / 1000.0))
            form.addRow(label, s)
        reset = QPushButton("Reset")
        reset.clicked.connect(lambda: (layer.adjustments.reset(), dlg.close()))
        form.addRow(reset)
        dlg.show()

    # ---- refresh ----
    def schedule_refresh(self):
        if not self._refresh_pending:
            self._refresh_pending = True
            QTimer.singleShot(0, self.refresh)

    refresh_count = 0

    def refresh(self):
        self._refresh_pending = False
        self.refresh_count += 1
        self._updating = True
        for tool, btn in self.tool_buttons.items():
            btn.setChecked(tool == self.core.tool)
        self.tree.clear()
        parents = {}
        for layer, depth in self.core.walk():
            parent = parents.get(depth - 1)
            item = QTreeWidgetItem(parent) if parent is not None else QTreeWidgetItem(self.tree)
            item.setText(0, layer.name or ("(group)" if layer.isGroup() else "(layer)"))
            item.setText(1, f"{lmb.BlendMode(layer.blendMode).name} {round(layer.opacity * 100)} %")
            item.setText(2, "mask" if layer.hasMask() else "")
            item.setCheckState(0, Qt.Checked if layer.visible else Qt.Unchecked)
            item.setData(0, Qt.UserRole, layer)
            item.setExpanded(True)
            parents[depth] = item
            if layer is self.core.current:
                self.tree.setCurrentItem(item)
        c = self.core.current
        self.props.setEnabled(c is not None)
        if c is not None:
            self.name.setText(c.name)
            self.opacity.setValue(round(c.opacity * 100))
            self.blend.setCurrentIndex(ec.BLEND_MODES.index(lmb.BlendMode(c.blendMode)))
            self.scope.setCurrentIndex(ec.SCOPES.index(lmb.BlendScope(c.blendScope)))
            self.mask_on.setChecked(c.maskEnabled)
            self.mask_inv.setChecked(c.maskInverted)
            t = c.transform
            self.tx.setValue(t.x)
            self.ty.setValue(t.y)
            self.tscale.setValue(t.scaleX * 100)
            self.tangle.setValue(t.angle)
            self.flip_h.setChecked(t.flipHorizontal)
            self.flip_v.setChecked(t.flipVertical)
        self._updating = False

    # ---- menus ----
    def build_menus(self):
        b = self.box

        def action(menu, text, key, slot):
            a = menu.addAction(text)
            if key:
                a.setShortcut(QKeySequence(key))
            a.triggered.connect(lambda _=False: slot())
            return a

        f = self.menuBar().addMenu("&File")
        action(f, "&New…", QKeySequence.New, self.new_dialog)
        action(f, "&Open image…", QKeySequence.Open, self.open_image)
        action(f, "Open .&lmb…", "Ctrl+Shift+O", self.open_lmb)
        action(f, "&Save .lmb…", QKeySequence.Save, self.save_lmb)
        f.addSeparator()
        action(f, "Import as layer…", "Ctrl+I", self.import_layer)
        action(f, "&Export picture…", "Ctrl+E", self.export)
        action(f, "Export &layer…", None, self.export_layer)
        f.addSeparator()
        action(f, "&Quit", QKeySequence.Quit, self.close)
        e = self.menuBar().addMenu("&Edit")
        action(e, "&Undo", QKeySequence.Undo, self.core.undo)
        ui_actions.add_qt_actions(self.core.actions(), {"Edit": e, "Select": self.menuBar().addMenu("&Select"),
                                                   "Text": self.menuBar().addMenu("&Text")})
        d = self.menuBar().addMenu("&Document")
        action(d, "Size…", None, self.size_dialog)
        action(d, "Turn 90° clockwise", None, lambda: b.document.turn(1))
        action(d, "Turn 90° counter-clockwise", None, lambda: b.document.turn(-1))
        action(d, "Automatic size", None, b.document.reset)
        w = self.menuBar().addMenu("&View")
        ui_actions.add_qt_actions(self.core.actions(), {"View": w})  # (fullscreen with the panels at the edges)
        action(w, "Fit", "Ctrl+0", b.zoom.zoomFit)
        action(w, "100 %", "Ctrl+1", b.zoom.zoomOriginal)
        for text, on, slot in (("Pixel grid (from 800 %)", True, lambda v: setattr(b.editing, "pixelGrid", v)),
                               ("Minimap", False, lambda v: setattr(b.minimap, "visible", v)),
                               ("Pixel-exact zoom (nearest)", False,
                                lambda v: setattr(b.zoom, "interpolation", lmb.Interpolation.Nearest if v else lmb.Interpolation.Auto))):
            a = w.addAction(text)
            a.setCheckable(True)
            a.setChecked(on)
            a.toggled.connect(slot)
        action(w, "Hide / show the panels (Tab)", None, b.docks.toggleAll)

    def new_dialog(self):
        text, ok = QInputDialog.getText(self, "New document", "Width x height", QLineEdit.Normal, "1920x1080")
        wh = text.split("x")
        if ok and len(wh) == 2 and wh[0].strip().isdigit() and wh[1].strip().isdigit():
            self.core.new_document(min(30000, max(1, int(wh[0]))), min(30000, max(1, int(wh[1]))))

    def size_dialog(self):
        w, h = self.box.document.size()
        text, ok = QInputDialog.getText(self, "Document size", "Width x height", QLineEdit.Normal, f"{w}x{h}")
        wh = text.split("x")
        if ok and len(wh) == 2 and wh[0].strip().isdigit() and wh[1].strip().isdigit():
            self.box.document.setSize(min(30000, max(1, int(wh[0]))), min(30000, max(1, int(wh[1]))))

    def open_image(self):
        path = QFileDialog.getOpenFileName(self, "Open image (PSD/TIFF with layers)")[0]
        if path:
            err = self.core.open_image(path)
            if err:
                self.statusBar().showMessage(err, 8000)

    def import_layer(self):
        path = QFileDialog.getOpenFileName(self, "Open as layer")[0]
        if path:
            err = self.core.import_layer(path)
            if err:
                self.statusBar().showMessage(err, 8000)

    def open_lmb(self):
        path = QFileDialog.getOpenFileName(self, "Open document", "", "LoupeMediaBox (*.lmb)")[0]
        if path:
            try:
                self.core.open_lmb(path)
            except OSError as e:
                self.statusBar().showMessage(str(e), 8000)

    def save_lmb(self):
        path = QFileDialog.getSaveFileName(self, "Save document", "picture.lmb", "LoupeMediaBox (*.lmb)")[0]
        if path:
            try:
                self.core.save_lmb(path)
            except OSError as e:
                self.statusBar().showMessage(str(e), 8000)

    def export(self):
        path = QFileDialog.getSaveFileName(self, "Export", "picture.png", "Images (*.png *.jpg *.webp *.tif *.bmp *.gif *.qoi *.tga)")[0]
        if path:
            try:
                self.box.save(path)
            except OSError as e:
                self.statusBar().showMessage(str(e), 8000)

    def export_layer(self):
        c = self.core.current
        if c is None:
            return
        path = QFileDialog.getSaveFileName(self, "Export layer", (c.name or "layer") + ".png")[0]
        if path:
            try:
                c.save(path)
            except OSError as e:
                self.statusBar().showMessage(str(e), 8000)


def main():
    app = QApplication(sys.argv)
    editor = Editor()
    editor.show()
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--selftest":
        rc = ec.self_test(editor.core, args[1], QApplication.processEvents, lambda: editor.refresh_count)
        # the Layer Style dialog (not shown): its list's checkbox switches an effect live, Cancel undoes it
        from PySide6.QtCore import Qt
        core = editor.core
        core.add_empty_layer()
        core.style_begin()
        d = style_dialog.QtStyleDialog(core, editor)
        items = [d.list.item(i) for i in range(d.list.count())]
        stroke = next(i for i in items if i.text() == "Stroke")
        stroke.setCheckState(Qt.Checked)
        live = core.current.style().stroke.enabled
        # "Add another" on the stroke's page: a second stroke with its own entry
        from PySide6.QtWidgets import QPushButton
        rows = d.list.count()
        d.list.setCurrentItem(stroke)
        add = next(b for b in d.pages.currentWidget().findChildren(QPushButton) if b.text() == "Add another")
        add.click()
        app.processEvents()
        live = live and d.list.count() == rows + 1 and len(core.current.style().moreStrokes) == 1
        live = live and d.list.currentItem().text() == "Stroke 2" and any(
            b.text() == "Remove" for b in d.pages.currentWidget().findChildren(QPushButton))
        core.style_cancel()
        if not (live and not core.current.style().stroke.enabled):
            print("FAILED: the Layer Style dialog")
            rc = 1
        return rc
    if not args:
        editor.core.new_document(1600, 1000)
    elif editor.core.open_image(args[0]) is None:
        for path in args[1:]:
            editor.core.import_layer(path)
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
