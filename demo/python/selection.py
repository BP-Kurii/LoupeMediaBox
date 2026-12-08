"""A pixel selection for the demo editors (image editor and mask paint): one byte per pixel
(0/1) in document coordinates, made with a rectangle, an ellipse, a lasso or a magic wand,
combined with the existing one (replace, add, subtract, intersect). Shown with the
library's overlays: moving dashes along its outline ("marching ants") and a dashed preview
while dragging. Row-wise byte operations keep it fast enough in pure Python."""
import math
import re

import loupemediabox as lmb

MODES = ["Replace", "Add", "Subtract", "Intersect"]
MODE_LABELS = {"Replace": "New selection", "Add": "Add to the selection (Shift)", "Subtract": "Subtract from the selection (Ctrl)",
               "Intersect": "Intersect with the selection"}
_RUNS = re.compile(rb"\x01+")


class Selection:
    def __init__(self, box):
        self.box = box
        self.w = self.h = 0
        self.rows = []          # one bytearray (0/1) per row
        self.mode = "Replace"
        self._current = "Replace"
        self._shape = "Rectangle"
        self._start = self._last = (0.0, 0.0)
        self._points = []
        self.dragging = False
        self._outline = None
        self._preview = None
        self._bounds = None     # of the selected pixels (None: nothing selected)

    # ---- state ----
    def resize(self, w, h):
        self.w, self.h = w, h
        self.rows = [bytearray(w) for _ in range(h)]
        self._show()

    def empty(self):
        return self._bounds is None  # (kept up to date on every change: painting asks per pixel)

    def contains(self, x, y):
        return 0 <= x < self.w and 0 <= y < self.h and self.rows[y][x] == 1

    def allows(self, x, y):
        """Painting tools stay inside a selection (everywhere when there is none)."""
        return self.contains(x, y) or self.empty()

    def bounds(self):
        """(x, y, w, h) of the selected pixels, None when empty."""
        return self._bounds

    def _measure(self):
        x0, y0, x1, y1 = self.w, None, -1, None
        for y, r in enumerate(self.rows):
            a = r.find(1)
            if a < 0:
                continue
            x0, x1 = min(x0, a), max(x1, r.rfind(1))
            y0 = y if y0 is None else y0
            y1 = y
        self._bounds = None if y0 is None else (x0, y0, x1 - x0 + 1, y1 - y0 + 1)

    def select_all(self):
        self.rows = [bytearray(b"\x01") * self.w for _ in range(self.h)]
        self._show()

    def clear(self):
        self.rows = [bytearray(self.w) for _ in range(self.h)]
        self._show()

    def invert(self):
        flip = bytes.maketrans(b"\x00\x01", b"\x01\x00")
        self.rows = [bytearray(r.translate(flip)) for r in self.rows]
        self._show()

    def set_rect(self, x, y, w, h):
        self.clear()
        x0, x1 = max(0, x), min(self.w, x + w)
        for yy in range(max(0, y), min(self.h, y + h)):
            self.rows[yy][x0:x1] = b"\x01" * max(0, x1 - x0)
        self._show()

    # ---- making one ----
    def _mode_for(self, mods):
        shift, ctrl = bool(mods & lmb.Modifiers.Shift), bool(mods & lmb.Modifiers.Ctrl)
        return "Intersect" if shift and ctrl else "Add" if shift else "Subtract" if ctrl else self.mode

    def begin(self, shape, x, y, mods=0):
        self._shape = shape
        self._current = self._mode_for(mods)
        self._start = self._last = (x, y)
        self._points = [(x, y)]
        self.dragging = True
        self._show_preview()

    def update(self, x, y):
        if not self.dragging:
            return
        self._last = (x, y)
        if self._shape == "Lasso" and math.hypot(x - self._points[-1][0], y - self._points[-1][1]) >= 1.0:
            self._points.append((x, y))
        self._show_preview()

    def finish(self):
        if not self.dragging:
            return
        self.dragging = False
        if self._preview is not None:
            self._preview.visible = False
        (sx, sy), (lx, ly) = self._start, self._last
        x0, x1, y0, y1 = min(sx, lx), max(sx, lx), min(sy, ly), max(sy, ly)
        if abs(lx - sx) < 1 and abs(ly - sy) < 1 and self._shape != "Lasso" and self._current == "Replace":
            self.clear()  # a click without dragging deselects
            return
        shape = []
        for y in range(self.h):
            row = bytearray(self.w)
            cy = y + 0.5
            for a, b in self._spans(cy, x0, x1, y0, y1):  # [a, b) pixel columns whose centers are inside
                a, b = max(0, a), min(self.w, b)
                if b > a:
                    row[a:b] = b"\x01" * (b - a)
            shape.append(row)
        self._combine(shape)

    def _spans(self, cy, x0, x1, y0, y1):
        """The column ranges of the shape in the row whose center is cy."""
        def cols(lo, hi):  # pixel centers c + 0.5 in [lo, hi)
            return math.ceil(lo - 0.5), math.ceil(hi - 0.5)
        if self._shape == "Rectangle":
            return [cols(x0, x1)] if y0 <= cy < y1 else []
        if self._shape == "Ellipse":
            rx, ry = (x1 - x0) / 2, (y1 - y0) / 2
            if rx <= 0 or ry <= 0:
                return []
            t = 1 - ((cy - (y0 + ry)) / ry) ** 2
            if t < 0:
                return []
            dx = rx * math.sqrt(t)
            lo, hi = x0 + rx - dx, x0 + rx + dx  # centers c + 0.5 within [lo, hi]
            return [(math.ceil(lo - 0.5), math.floor(hi - 0.5) + 1)]
        pts = self._points  # lasso: even-odd scanline
        if len(pts) < 3:
            return []
        xs = []
        for i in range(len(pts)):
            (ax, ay), (bx, by) = pts[i], pts[i - 1]
            if (ay > cy) != (by > cy):
                xs.append((bx - ax) * (cy - ay) / (by - ay) + ax)
        xs.sort()
        return [cols(xs[i], xs[i + 1]) for i in range(0, len(xs) - 1, 2)]

    def wand(self, sx, sy, mods, similar):
        """The 4-connected region where similar(x, y) holds, from (sx, sy) (span fill)."""
        if not (0 <= sx < self.w and 0 <= sy < self.h):
            return
        self._current = self._mode_for(mods)
        region = [bytearray(self.w) for _ in range(self.h)]
        todo = [(sx, sy)]
        while todo:
            x, y = todo.pop()
            if region[y][x] or not similar(x, y):
                continue
            a = x
            while a > 0 and not region[y][a - 1] and similar(a - 1, y):
                a -= 1
            b = x
            while b + 1 < self.w and not region[y][b + 1] and similar(b + 1, y):
                b += 1
            region[y][a:b + 1] = b"\x01" * (b - a + 1)
            for ny in (y - 1, y + 1):
                if 0 <= ny < self.h:
                    nr = region[ny]
                    prev = False
                    for xx in range(a, b + 1):  # one seed per run of fitting pixels
                        cand = not nr[xx] and similar(xx, ny)
                        if cand and not prev:
                            todo.append((xx, ny))
                        prev = cand
        self._combine(region)

    def select_where(self, pick_row, mods=0):
        """pick_row(y) -> bytes of 0/1 for that row; combined like a shape."""
        self._current = self._mode_for(mods)
        self._combine([bytearray(pick_row(y)) for y in range(self.h)])

    def _combine(self, shape):
        m = self._current
        for y in range(self.h):
            a, b = self.rows[y], shape[y]
            if m == "Replace":
                self.rows[y] = b
                continue
            ia, ib = int.from_bytes(a, "little"), int.from_bytes(b, "little")
            r = ia | ib if m == "Add" else ia & ~ib if m == "Subtract" else ia & ib
            self.rows[y] = bytearray(r.to_bytes(self.w, "little"))
        self._show()

    # ---- the overlays ----
    def _overlay(self, slot):
        o = getattr(self, slot)
        if o is None:
            o = self.box.overlays.add()
            o.z = 100
            o.antialiased = False
            o.strokeColor = lmb.Color(255, 255, 255)
            o.gapColor = lmb.Color(0, 0, 0)
            o.strokeWidth = 1.0
            o.dashLength = 4.0
            setattr(self, slot, o)
        return o

    def _show(self):
        self._measure()  # (once per change)
        o = self._overlay("_outline")
        path = lmb.VectorPath()
        w, zero = self.w, bytes(self.w)
        # horizontal edges between rows y-1 and y: the runs where they differ
        for y in range(self.h + 1):
            up = self.rows[y - 1] if y > 0 else zero
            down = self.rows[y] if y < self.h else zero
            if up == down:
                continue
            diff = (int.from_bytes(up, "little") ^ int.from_bytes(down, "little")).to_bytes(w, "little")
            for m in _RUNS.finditer(diff):
                path.moveTo(m.start(), y).lineTo(m.end(), y)
        # vertical edges at column boundaries: open runs follow the rows down
        active = {}
        for y in range(self.h + 1):
            row = self.rows[y] if y < self.h else zero
            ext = b"\x00" + bytes(row) + b"\x00"
            shifted = (int.from_bytes(ext[1:], "little") ^ int.from_bytes(ext[:-1], "little")).to_bytes(w + 1, "little")
            now = {m for r in _RUNS.finditer(shifted) for m in range(r.start(), r.end())}
            for x in [x for x in active if x not in now]:
                path.moveTo(x, active.pop(x)).lineTo(x, y)
            for x in now:
                active.setdefault(x, y)
        o.setPath(path)
        o.visible = not path.isEmpty()
        o.dashSpeed = 8.0

    def _show_preview(self):
        o = self._overlay("_preview")
        path = lmb.VectorPath()
        (sx, sy), (lx, ly) = self._start, self._last
        x0, y0 = min(sx, lx), min(sy, ly)
        if self._shape == "Rectangle":
            path.addRect(x0, y0, abs(lx - sx), abs(ly - sy))
        elif self._shape == "Ellipse":
            path.addEllipse(x0, y0, abs(lx - sx), abs(ly - sy))
        elif len(self._points) >= 2:
            path.addPolygon(self._points)
        o.setPath(path)
        o.visible = True


def run_selection_checks(check, sel, w, h):
    """Checks of the selection itself, shared by both editors' self tests."""
    sel.begin("Rectangle", 10, 10)
    sel.update(50, 40)
    sel.finish()
    check(sel.contains(20, 20) and not sel.contains(60, 20) and sel.bounds() == (10, 10, 40, 30), "a rectangle")
    sel.begin("Rectangle", 60, 10, lmb.Modifiers.Shift)
    sel.update(80, 40)
    sel.finish()
    check(sel.contains(20, 20) and sel.contains(70, 20), "Shift adds")
    sel.begin("Rectangle", 15, 15, lmb.Modifiers.Ctrl)
    sel.update(25, 25)
    sel.finish()
    check(not sel.contains(20, 20) and sel.contains(30, 30), "Ctrl subtracts")
    sel.begin("Ellipse", 0, 0)
    sel.update(20, 20)
    sel.finish()
    check(sel.contains(10, 10) and not sel.contains(1, 1), "an ellipse")
    sel.begin("Lasso", 30, 0)
    for p in ((40, 0), (40, 10), (30, 10)):
        sel.update(*p)
    sel.finish()
    check(sel.contains(35, 5) and not sel.contains(45, 5), "a lasso")
    sel.invert()
    check(not sel.contains(35, 5) and sel.contains(45, 5), "inverted")
    sel.clear()
    check(sel.empty(), "cleared")
