"""The toolkit-independent part of the mask painting demo (PySide6 and Tk use it), after the
user's "Mask Paint": a label map (one class index per pixel) over the image, shown as a layer
of class colors with an opacity. Tools: a pixel-exact brush (hard edges, snapped to the pixel
grid, the library's brush cursor), an eraser (class 0) and a fill by the image's color with a
tolerance. Undo/redo; the mask is saved as a gray PNG (value = class index) and loaded back."""
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
for candidate in (os.path.join(HERE, "..", "..", "..", "adapters", "python"), os.path.join(HERE, "bin")):  # (the source tree first; bin/ in a shipped demo)
    if os.path.isdir(os.path.join(candidate, "loupemediabox")):
        sys.path.insert(0, os.path.abspath(candidate))
        break

import loupemediabox as lmb  # noqa: E402

sys.path.insert(0, os.path.join(HERE, ".."))
import selection as sel_mod  # noqa: E402  (demo/python/selection.py, shared with the image editor)

# class 0 is "unlabeled" (transparent)
CLASSES = [("(none)", (0, 0, 0, 0)), ("person", (230, 60, 60, 255)), ("hair", (150, 90, 40, 255)), ("skin", (250, 190, 150, 255)),
           ("clothes", (60, 110, 230, 255)), ("background", (60, 180, 90, 255)), ("object", (240, 200, 40, 255)),
           ("sky", (120, 200, 240, 255))]
TOOLS = ["Hand", "Brush", "Eraser", "Fill", "SelectRect", "SelectEllipse", "SelectLasso", "SelectWand"]
TOOL_LABELS = {"Hand": "Hand (pan)", "Brush": "Brush (pixel-exact)", "Eraser": "Eraser", "Fill": "Fill (by color)",
               "SelectRect": "Select: rectangle", "SelectEllipse": "Select: ellipse", "SelectLasso": "Select: lasso",
               "SelectWand": "Select: magic wand (by color)"}
SELECT_SHAPES = {"SelectRect": "Rectangle", "SelectEllipse": "Ellipse", "SelectLasso": "Lasso"}


def write_gray_png(path, width, height, values):
    """A minimal 8-bit gray PNG (the mask: value = class index)."""
    raw = b"".join(b"\0" + bytes(values[y * width:(y + 1) * width]) for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class MaskCore:
    def __init__(self, box: lmb.LoupeMediaBox, on_change=None, on_message=None):
        self.box = box
        self.on_change = on_change or (lambda: None)
        self.on_message = on_message or (lambda m: None)
        self.image = None
        self.overlay = None
        self.width = self.height = 0
        self.labels = bytearray()
        self.undo_steps, self.redo_steps = [], []
        self.active_class = 1
        self.tolerance = 24
        self.tool = "Brush"
        self._painting = False
        self._last = (0, 0)
        self._stroke = None          # (x0, y0, x1, y1) inclusive
        self._before = None
        self.selection = sel_mod.Selection(box)
        self.clip = None   # (x, y, w, h, labels bytes, mask bytes)
        box.zoom.interpolation = lmb.Interpolation.Nearest  # pixel-exact
        box.editing.pixelGrid = True
        box.editing.brushRadius = 4
        box.editing.brushExactMinZoom = 4
        box.onEditPress.connect(lambda e: self.press(e.x, e.y, e.imageX, e.imageY, e.modifiers))
        box.onEditMove.connect(lambda e: self.move(e.x, e.y, e.imageX, e.imageY))
        box.onEditRelease.connect(lambda _e: self.release())
        self.set_tool("Brush")

    # ---- setup ----
    def set_tool(self, tool):
        self.tool = tool
        self.box.editing.enabled = tool != "Hand"
        self.box.editing.brushCursor = tool in ("Brush", "Eraser")
        self.on_change()

    @property
    def radius(self):
        return int(round(self.box.editing.brushRadius))

    def set_radius(self, r):
        self.box.editing.brushRadius = float(max(0, min(200, r)))

    def open_image(self, path):
        self.box.layers.clear()
        self.box.document.reset()
        self.image = self.box.layers.add()
        if not self.image.load(path):
            self.on_message(self.image.errorMessage())
            self.box.layers.clear()
            self.image = None
            return False
        self.image.name = "Image"
        self._start()
        return True

    def set_image(self, width, height, data):
        self.box.layers.clear()
        self.box.document.reset()
        self.image = self.box.layers.add()
        self.image.name = "Image"
        self.image.setImage(width, height, data)
        self._start()

    def _start(self):
        img = self.image.image()
        self.width, self.height = img.width, img.height
        self.labels = bytearray(self.width * self.height)
        self.selection.resize(self.width, self.height)
        self.undo_steps.clear()
        self.redo_steps.clear()
        self.overlay = self.box.layers.add()
        self.overlay.name = "Mask"
        self.overlay.opacity = 0.6
        self.overlay.setImage(self.width, self.height, bytes(self.width * self.height * 4))
        self.box.zoom.zoomFit()
        self.on_change()

    def label_at(self, x, y):
        if 0 <= x < self.width and 0 <= y < self.height:
            return self.labels[y * self.width + x]
        return -1

    def set_overlay_opacity(self, o):
        if self.overlay is not None:
            self.overlay.opacity = max(0.0, min(1.0, o))

    def set_overlay_visible(self, on):
        if self.overlay is not None:
            self.overlay.visible = on

    # ---- the overlay ----
    def _show(self, x0, y0, x1, y1):
        x0, y0, x1, y1 = max(0, x0), max(0, y0), min(self.width - 1, x1), min(self.height - 1, y1)
        if x1 < x0 or y1 < y0 or self.overlay is None:
            return
        lock = self.overlay.lockPixels()
        if lock is None:
            return
        buf, w = lock.buffer, self.width
        colors = [bytes((c[2], c[1], c[0], c[3])) if c[3] else bytes(4) for _n, c in CLASSES]  # premultiplied BGRA
        for y in range(y0, y1 + 1):
            row = y * lock.stride
            lab = y * w
            for x in range(x0, x1 + 1):
                i = row + x * 4
                buf[i:i + 4] = colors[self.labels[lab + x]]
        lock.changed(x0, y0, x1 - x0 + 1, y1 - y0 + 1)
        lock.unlock()

    # ---- tools ----
    def press(self, x, y, fx=None, fy=None, mods=0):
        if self.image is None or self.tool == "Hand":
            return
        fx, fy = (x + 0.5 if fx is None else fx), (y + 0.5 if fy is None else fy)
        if self.tool == "SelectWand":
            if self.label_at(x, y) < 0:
                return
            data, w, tol = self.image.image().data, self.width, self.tolerance
            i0 = (y * w + x) * 4
            seed = data[i0:i0 + 3]

            def similar(px, py):
                i = (py * w + px) * 4
                return max(abs(data[i] - seed[0]), abs(data[i + 1] - seed[1]), abs(data[i + 2] - seed[2])) <= tol
            self.selection.wand(x, y, mods, similar)
            self.on_change()
            return
        if self.tool in SELECT_SHAPES:
            self.selection.begin(SELECT_SHAPES[self.tool], fx, fy, mods)
            return
        if self.tool == "Fill":
            self.fill(x, y)
            return
        self._painting = True
        self._stroke = None
        self._before = bytes(self.labels)
        self._last = (x, y)
        self._stamp(x, y)

    def move(self, x, y, fx=None, fy=None):
        if self.selection.dragging:
            self.selection.update(x + 0.5 if fx is None else fx, y + 0.5 if fy is None else fy)
            return
        if not self._painting:
            return
        x0, y0 = self._last
        dx, dy = abs(x - x0), -abs(y - y0)
        sx, sy = (1 if x0 < x else -1), (1 if y0 < y else -1)
        err = dx + dy
        while (x0, y0) != (x, y):  # Bresenham: every pixel on the way
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy
            self._stamp(x0, y0)
        self._last = (x, y)

    def release(self):
        if self.selection.dragging:
            self.selection.finish()
            self.on_change()
            return
        if not self._painting:
            return
        self._painting = False
        if self._stroke is None:
            return
        x0, y0, x1, y1 = self._stroke
        self.undo_steps.append(((x0, y0, x1, y1), self._region(self._before, x0, y0, x1, y1)))
        del self.undo_steps[:-50]
        self.redo_steps.clear()
        self._before = None
        self.on_change()

    def _stamp(self, cx, cy):
        r = self.radius
        value = 0 if self.tool == "Eraser" else self.active_class
        x0, y0, x1, y1 = max(0, cx - r), max(0, cy - r), min(self.width - 1, cx + r), min(self.height - 1, cy + r)
        if x1 < x0 or y1 < y0:
            return
        w = self.width
        allows = (lambda _x, _y: True) if self.selection.empty() else self.selection.contains
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if (x - cx) ** 2 + (y - cy) ** 2 <= r * r + r and allows(x, y):  # the usual pixel disk
                    self.labels[y * w + x] = value
        s = self._stroke
        self._stroke = (x0, y0, x1, y1) if s is None else (min(s[0], x0), min(s[1], y0), max(s[2], x1), max(s[3], y1))
        self._show(x0, y0, x1, y1)

    def fill(self, sx, sy):
        if self.label_at(sx, sy) < 0:
            return
        img = self.image.image()
        data, w, h = img.data, self.width, self.height
        i0 = (sy * w + sx) * 4
        seed = data[i0:i0 + 3]
        tol = self.tolerance

        def similar(i):
            return max(abs(data[i] - seed[0]), abs(data[i + 1] - seed[1]), abs(data[i + 2] - seed[2])) <= tol

        seen = bytearray(w * h)
        seen[sy * w + sx] = 1
        todo, region = [(sx, sy)], []
        x0, y0, x1, y1 = sx, sy, sx, sy
        while todo:
            x, y = todo.pop()
            region.append(y * w + x)
            x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
            for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if 0 <= nx < w and 0 <= ny < h and not seen[ny * w + nx] and similar((ny * w + nx) * 4):
                    seen[ny * w + nx] = 1
                    todo.append((nx, ny))
        self._push_undo(x0, y0, x1, y1)
        allows = (lambda _x, _y: True) if self.selection.empty() else self.selection.contains
        for i in region:
            if allows(i % w, i // w):
                self.labels[i] = self.active_class
        self._show(x0, y0, x1, y1)
        self.on_change()

    # ---- the selection's commands (on the labels) ----
    def copy(self):
        b = self.selection.bounds()
        if b is None:
            self.on_message("Nothing selected")
            return False
        x, y, w, h = b
        labels = b"".join(bytes(self.labels[(y + k) * self.width + x:(y + k) * self.width + x + w]) for k in range(h))
        mask = b"".join(bytes(self.selection.rows[y + k][x:x + w]) for k in range(h))
        self.clip = (x, y, w, h, labels, mask)
        return True

    def cut(self):
        if self.copy():
            self.set_selected(0)

    def paste(self):
        """The copied labels back where they were (over the current ones)."""
        if self.clip is None:
            self.on_message("The clipboard is empty")
            return
        x, y, w, h, labels, mask = self.clip
        self._push_undo(x, y, x + w - 1, y + h - 1)
        for k in range(h):
            for j in range(w):
                if mask[k * w + j]:
                    self.labels[(y + k) * self.width + x + j] = labels[k * w + j]
        self._show(x, y, x + w - 1, y + h - 1)
        self.selection.set_rect(x, y, w, h)
        self.on_change()

    def set_selected(self, cls):
        """Every selected pixel gets the class (0: cleared)."""
        b = self.selection.bounds()
        if b is None:
            self.on_message("Nothing selected")
            return
        x, y, w, h = b
        self._push_undo(x, y, x + w - 1, y + h - 1)
        for yy, row in enumerate(self.selection.rows):
            for m in sel_mod._RUNS.finditer(row):
                self.labels[yy * self.width + m.start():yy * self.width + m.end()] = bytes((cls,)) * (m.end() - m.start())
        self._show(x, y, x + w - 1, y + h - 1)
        self.on_change()

    def select_active_class(self):
        """Every pixel of the active class (combined by the selection mode)."""
        c, w = self.active_class, self.width
        table = bytes(1 if v == c else 0 for v in range(256))
        self.selection.select_where(lambda y: bytes(self.labels[y * w:(y + 1) * w]).translate(table))
        self.on_change()

    def actions(self):
        """The menu commands for the UIs: (menu, label, shortcut, run, checked or None, separator before)."""
        s = self.selection
        a = [("Edit", "Copy", "Ctrl+C", self.copy, None, True),
             ("Edit", "Cut", "Ctrl+X", self.cut, None, False),
             ("Edit", "Paste", "Ctrl+V", self.paste, None, False),
             ("Edit", "Clear the selection (class 0)", "Del", lambda: self.set_selected(0), None, False),
             ("Edit", "Fill the selection with the class", "Shift+F5", lambda: self.set_selected(self.active_class), None, False),
             ("Select", "All", "Ctrl+A", s.select_all, None, False),
             ("Select", "None", "Ctrl+Shift+A", s.clear, None, False),
             ("Select", "Invert", "Ctrl+Shift+I", s.invert, None, False),
             ("Select", "Every pixel of the active class", "", self.select_active_class, None, False)]
        for i, m in enumerate(sel_mod.MODES):
            a.append(("Select", sel_mod.MODE_LABELS[m], "", lambda m=m: setattr(s, "mode", m), lambda m=m: s.mode == m, i == 0))
        return a

    # ---- undo / redo ----
    def _region(self, labels, x0, y0, x1, y1):
        w = self.width
        return b"".join(bytes(labels[y * w + x0:y * w + x1 + 1]) for y in range(y0, y1 + 1))

    def _push_undo(self, x0, y0, x1, y1):
        self.undo_steps.append(((x0, y0, x1, y1), self._region(self.labels, x0, y0, x1, y1)))
        del self.undo_steps[:-50]
        self.redo_steps.clear()

    def _swap(self, src, dst):
        if not src:
            return
        (x0, y0, x1, y1), old = src.pop()
        dst.append(((x0, y0, x1, y1), self._region(self.labels, x0, y0, x1, y1)))
        w, n = self.width, x1 - x0 + 1
        for k, y in enumerate(range(y0, y1 + 1)):
            self.labels[y * w + x0:y * w + x1 + 1] = old[k * n:(k + 1) * n]
        self._show(x0, y0, x1, y1)
        self.on_change()

    def undo(self):
        self._swap(self.undo_steps, self.redo_steps)

    def redo(self):
        self._swap(self.redo_steps, self.undo_steps)

    # ---- files ----
    def save_mask(self, path):
        write_gray_png(path, self.width, self.height, self.labels)
        self.on_message("Mask saved: " + path)

    def save_overlay(self, path):
        self.overlay.save(path)

    def load_mask(self, path):
        probe = self.box.layers.add()  # (the library decodes the PNG; a temporary layer)
        try:
            if not probe.load(path):
                self.on_message(probe.errorMessage())
                return False
            img = probe.image()
        finally:
            self.box.layers.remove(probe.index())
        if (img.width, img.height) != (self.width, self.height):
            self.on_message("The mask must have the image's size")
            return False
        self._push_undo(0, 0, self.width - 1, self.height - 1)
        top = len(CLASSES) - 1
        d = img.data
        self.labels = bytearray(min(d[i * 4 + 2], top) for i in range(self.width * self.height))
        self._show(0, 0, self.width - 1, self.height - 1)
        self.on_change()
        return True


def self_test(core: MaskCore, out_dir, pump):
    """The shared check: painting (pixel-exact), the eraser, the fill, undo/redo, save/load."""
    failures = []

    def check(ok, what):
        if not ok:
            print("FAILED:", what)
            failures.append(what)

    os.makedirs(out_dir, exist_ok=True)
    w, h = 64, 48
    px = bytearray()
    for _y in range(h):
        for x in range(w):
            v = 40 if x < 32 else 220
            px += bytes((v, v, v, 255))
    core.set_image(w, h, bytes(px))
    check(core.box.layers.count() == 2, "the image and the overlay")
    core.set_tool("Brush")
    core.active_class = 1
    core.set_radius(0)
    core.press(5, 5)
    core.move(15, 5)
    core.release()
    check(core.label_at(5, 5) == 1 and core.label_at(10, 5) == 1 and core.label_at(15, 5) == 1 and core.label_at(10, 6) == 0,
          "a one-pixel line, no gaps, no neighbors")
    o = core.overlay.image()
    i = (5 * w + 10) * 4
    check(o.data[i + 3] == 255 and o.data[i + 2] == CLASSES[1][1][0], "the overlay shows the class color")
    core.set_radius(2)
    core.press(40, 30)
    core.release()
    check(core.label_at(40, 30) == 1 and core.label_at(42, 30) == 1 and core.label_at(43, 30) == 0 and core.label_at(42, 32) == 0,
          "a round pixel brush of radius 2, hard edges")
    core.set_tool("Eraser")
    core.press(40, 30)
    core.release()
    check(core.label_at(40, 30) == 0, "the eraser")
    core.undo()
    check(core.label_at(40, 30) == 1, "undo")
    core.redo()
    check(core.label_at(40, 30) == 0, "redo")
    core.set_tool("Fill")
    core.active_class = 5
    core.press(50, 10)
    check(core.label_at(33, 40) == 5 and core.label_at(63, 0) == 5 and core.label_at(31, 40) == 0, "the fill stops at the color edge")
    core.undo()
    check(core.label_at(50, 10) == 0, "the fill undone")
    path = os.path.join(out_dir, "mask.png")
    core.save_mask(path)
    core.set_tool("Brush")
    core.active_class = 3
    core.press(1, 1)
    core.release()
    check(core.load_mask(path) and core.label_at(1, 1) == 0 and core.label_at(10, 5) == 1, "the mask loaded back")
    core.set_overlay_opacity(0.3)
    check(abs(core.overlay.opacity - 0.3) < 1e-9, "the overlay opacity")
    check(core.box.zoom.interpolation == lmb.Interpolation.Nearest, "pixel-exact zoom")
    # ---- the selection ----
    sel = core.selection
    core.set_tool("SelectRect")
    core.press(0, 0, 2, 2)
    core.move(0, 0, 12, 8)
    core.release()
    check(sel.contains(5, 5) and not sel.contains(12, 5), "a rectangle")
    core.set_tool("Brush")
    core.active_class = 2
    core.set_radius(6)
    core.press(8, 5)
    core.release()
    check(core.label_at(8, 5) == 2 and core.label_at(14, 5) == 1 and core.label_at(15, 5) == 1, "the brush stays inside the selection")
    core.copy()
    sel.clear()
    core.set_tool("Eraser")
    core.press(8, 5)
    core.release()
    check(core.label_at(8, 5) == 0, "erased")
    core.paste()
    check(core.label_at(8, 5) == 2 and sel.contains(8, 5), "pasted back where it was")
    sel.set_rect(30, 0, 34, 48)
    core.set_selected(6)
    check(core.label_at(40, 20) == 6 and core.label_at(29, 20) == 0, "the selection filled with a class")
    core.undo()
    check(core.label_at(40, 20) == 0, "and undone")
    sel.clear()
    core.set_tool("SelectWand")
    core.press(50, 10)
    check(sel.contains(33, 40) and not sel.contains(31, 40), "the magic wand by color")
    core.set_tool("SelectRect")
    core.press(0, 0, 32, 0, lmb.Modifiers.Ctrl)
    core.move(0, 0, 64, 48)
    core.release()
    check(sel.empty(), "Ctrl subtracts")
    core.active_class = 2
    core.select_active_class()
    check(sel.contains(8, 5) and not sel.contains(20, 20), "every pixel of a class")
    check(len(core.actions()) >= 12, "the menu commands")
    pump()
    print(f"mask paint self test: {len(failures)} failure(s)" if failures else "mask paint self test: OK")
    return 1 if failures else 0
