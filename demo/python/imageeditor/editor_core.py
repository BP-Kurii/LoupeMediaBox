"""The toolkit-independent part of the image editor demo (PySide6 and Tk use it):
documents, the layer tree, brush / eraser / mask painting on the library's editing hooks,
and undo. The library ships no tools; they are built here on lockPixels and the edit events."""
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
for candidate in (os.path.join(HERE, "..", "..", "..", "adapters", "python"), os.path.join(HERE, "bin")):  # (the source tree first; bin/ in a shipped demo)
    if os.path.isdir(os.path.join(candidate, "loupemediabox")):
        sys.path.insert(0, os.path.abspath(candidate))
        break

import loupemediabox as lmb  # noqa: E402

sys.path.insert(0, os.path.join(HERE, ".."))
import selection as sel_mod  # noqa: E402  (demo/python/selection.py, shared with mask paint)
from text_tool import TextTool  # noqa: E402  (demo/python/text_tool.py)

TOOLS = ["Hand", "Move", "Brush", "Eraser", "MaskHide", "MaskReveal", "SelectRect", "SelectEllipse", "SelectLasso", "SelectWand", "Text"]
TOOL_LABELS = {"Hand": "Hand (pan)", "Move": "Move layer", "Brush": "Brush", "Eraser": "Eraser",
               "MaskHide": "Mask: hide", "MaskReveal": "Mask: reveal", "SelectRect": "Select: rectangle",
               "SelectEllipse": "Select: ellipse", "SelectLasso": "Select: lasso", "SelectWand": "Select: magic wand", "Text": "Text"}
FONT_CHOICES = ["DejaVu Sans", "Noto Sans", "Noto Serif", "Liberation Serif", "Ubuntu", "Arial", "Times New Roman", "Georgia",
                "Verdana", "Segoe UI", "Courier New"]
SELECT_SHAPES = {"SelectRect": "Rectangle", "SelectEllipse": "Ellipse", "SelectLasso": "Lasso"}
BLEND_MODES = [m for m in lmb.BlendMode]
SCOPES = [lmb.BlendScope.Global, lmb.BlendScope.WithinGroup, lmb.BlendScope.BelowOnly]
EFFECTS = [  # (label, attribute, from, to)
    ("Brightness", "brightness", -1.0, 1.0), ("Contrast", "contrast", 0.0, 3.0), ("Gamma", "gamma", 0.2, 3.0),
    ("Saturation", "saturation", 0.0, 3.0), ("Hue", "hue", -180.0, 180.0), ("Shadows", "shadows", 0.0, 1.0),
    ("Highlights", "highlights", 0.0, 1.0), ("Sharpen", "sharpen", 0.0, 3.0), ("Denoise", "denoiseLumaSpatial", 0.0, 10.0),
]


class EditorCore:
    """The editor's state over a LoupeMediaBox; the UI calls these and listens to `changed`."""

    def __init__(self, box: lmb.LoupeMediaBox, on_change=None, on_message=None):
        self.box = box
        self.current = None          # the selected Layer
        self.tool = "Hand"
        self.color = (220, 40, 40, 255)  # straight RGBA
        self.strength = 1.0
        self.undo_steps = []         # (layer, mask, Image before) or (layer, "text", TextSettings before / None: made by it)
        self.counter = 0
        self._painting = False
        self._moving = False
        self._last = (0.0, 0.0)
        self.on_change = on_change or (lambda: None)
        self.on_message = on_message or (lambda m: None)
        self.selection = sel_mod.Selection(box)
        self.wand_tolerance = 32
        self.clip = None             # (Image, x, y): the clipboard inside the program
        box.onDocumentSizeChange.connect(lambda w, h: (w, h) != (self.selection.w, self.selection.h) and self.selection.resize(w, h))
        box.transparencyBackground = lmb.TransparencyBackground.Checkerboard
        box.editing.brushRadius = 8
        box.editing.pixelGrid = True
        box.onEditPress.connect(lambda e: self.stroke_start(e.imageX, e.imageY, e.modifiers))
        box.onEditMove.connect(lambda e: self.stroke_move(e.imageX, e.imageY))
        box.onEditRelease.connect(lambda _e: self.stroke_end())
        box.onLayerRemove.connect(self._removed)
        box.onEditHover.connect(lambda e: self.tool == "Text" and self.text.hover((e.imageX, e.imageY)))
        box.onEditLeave.connect(lambda: self.text.hover(None))
        # fullscreen: the tool bar and the layers appear when the pointer reaches their edge
        box.onFullscreenChange.connect(self._fullscreen)
        self.text = TextTool(box, lambda: self.on_change(), self._text_committed, self.undo)
        self.set_tool("Hand")

    def _removed(self, layer, *_):
        """A removed layer (by whoever) is no longer the current one, nor in the undo steps."""
        if layer is self.current:
            self.current = None
        self.undo_steps = [s for s in self.undo_steps if s[0] is not layer]

    # ---- the layer style dialog (the library draws Photoshop's layer effects) ----
    # values by path ("dropShadow.distance") as JSON values (bool, number, "#rrggbbaa", enum names,
    # contour/gradient lists), set live on the layer; cancel puts the old style back, commit makes
    # it an undo step
    def style_begin(self):
        c = self.current
        if c is None:
            return False
        self._style_layer = c
        self._style_before = c.style()
        return True

    def style_value(self, path):
        node = self._style_layer.style()._d
        for k in path.split("."):
            node = node[int(k)] if isinstance(node, list) else node[k]  # (an index: "moreStrokes.0.size")
        return node

    def set_style_value(self, path, value):
        st = self._style_layer.style()
        *head, last = path.split(".")
        node = st._d
        for k in head:
            if isinstance(node, list):
                if not k.isdigit() or int(k) >= len(node):
                    return False
                node = node[int(k)]
            else:
                node = node[k]
        if last not in node:
            return False
        node[last] = value
        self._style_layer.setStyle(st)
        return True

    def style_entries(self):
        """The dialog's entries: (label, prefix, schema section, index) for every section, plus one per
        effect of a kind added with "Add another" ("Drop Shadow 2", prefix "moreDropShadows.0", index 0)."""
        out = []
        for sec in lmb.layerStyleSchema()["sections"]:
            out.append((sec["label"], sec["key"], sec, -1))
            if sec.get("more"):
                for i in range(len(self.style_value(sec["more"]))):
                    out.append((f"{sec['label']} {i + 2}", f"{sec['more']}.{i}", sec, i))
        return out

    def style_add_more(self, section):
        """Another effect of a section's kind, switched on (false: the kind has no more)."""
        st = self._style_layer.style()
        try:
            st.addMore(section)
        except ValueError:
            return False
        self._style_layer.setStyle(st)
        return True

    def style_remove_more(self, section, index):
        st = self._style_layer.style()
        lst = lmb.LayerStyle._MORE.get(section)
        if lst is None or not 0 <= index < len(st._d[lst]):
            return False
        del st._d[lst][index]
        self._style_layer.setStyle(st)
        return True

    def style_load_pattern(self, path, file):
        """A pattern field from an image file (the dialog's "Load image..."); its value is then an Image."""
        img = lmb.Image.load(file)
        return img is not None and self.set_style_value(path, img)

    def style_cancel(self):
        if getattr(self, "_style_layer", None) is not None:
            self._style_layer.setStyle(self._style_before)
        self._style_layer = None

    def style_commit(self):
        lay = getattr(self, "_style_layer", None)
        if lay is not None and lay.style() != self._style_before:
            self.undo_steps.append((lay, "style", self._style_before))
            del self.undo_steps[:-30]
        self._style_layer = None
        self.on_change()

    def _fullscreen(self, on):
        for d in (self.box.docks.left, self.box.docks.right):
            d.mode = lmb.DockMode.AutoReveal if on else lmb.DockMode.Pinned

    def _text_committed(self, layer, before):
        self.undo_steps.append((layer, "text", before))
        del self.undo_steps[:-30]
        self.on_change()

    # ---- documents ----
    def new_document(self, w, h):
        self.text.finish()
        b = self.box
        b.layers.clear()
        self.undo_steps.clear()
        b.document.setSize(w, h)
        bg = b.layers.add()
        bg.name = "Background"
        bg.setImage(w, h, bytes([255]) * (w * h * 4))
        self.select(bg)
        b.zoom.zoomFit()

    def open_image(self, path):
        self.text.finish()
        b = self.box
        b.layers.clear()
        b.document.reset()
        self.undo_steps.clear()
        try:
            layer = b.layers.addLayered(path)
        except Exception as e:  # (an unreadable file)
            return str(e)
        self.select(layer)
        return None

    def import_layer(self, path):
        layer = self.target_stack().add()
        if not layer.load(path):
            return layer.errorMessage()
        layer.name = os.path.splitext(os.path.basename(path))[0]
        self.select(layer)
        return None

    def save_lmb(self, path):
        self.box.document.save(path)

    def open_lmb(self, path):
        self.text.finish()
        self.undo_steps.clear()
        self.box.document.load(path)
        n = self.box.layers.count()
        self.select(self.box.layers[n - 1] if n else None)

    # ---- layers ----
    def select(self, layer):
        if layer is not self.text.layer:
            self.text.finish()
        self.current = layer
        self.on_change()

    def target_stack(self):
        c = self.current
        if c is not None and c.isGroup():
            return c.children
        if c is not None and c.parent is not None:
            return c.parent.children
        return self.box.layers

    def stack_of(self, layer):
        p = layer.parent
        return p.children if p is not None else self.box.layers

    def add_empty_layer(self):
        w, h = self.box.document.size()
        if w <= 0 or h <= 0:
            w, h = 800, 600
        self.counter += 1
        layer = self.target_stack().add()
        layer.name = f"Layer {self.counter}"
        layer.setImage(w, h, bytes(w * h * 4))
        self.select(layer)
        return layer

    def add_group(self):
        self.counter += 1
        g = self.target_stack().addGroup(f"Group {self.counter}")
        self.select(g)
        return g

    def add_mask(self, layer=None):
        layer = layer or self.current
        if layer is None or layer.isGroup():
            return
        w, h = layer.image().width, layer.image().height
        layer.setMaskGray(w, h, bytes([255]) * (w * h))  # all visible
        self.on_change()

    def remove_current(self):
        c = self.current
        if c is None:
            return
        i = c.index()
        stack = self.stack_of(c)
        self.current = None
        self.undo_steps = [s for s in self.undo_steps if s[0] is not c]
        if i is not None:
            stack.remove(i)
        self.on_change()

    def move_current(self, direction):
        c = self.current
        if c is None or c.index() is None:
            return
        stack = self.stack_of(c)
        (stack.moveUp if direction > 0 else stack.moveDown)(c.index())
        self.on_change()

    def into_group_below(self):
        c = self.current
        if c is None or not c.index():
            return
        below = self.stack_of(c)[c.index() - 1]
        if below.isGroup():
            c.moveTo(below.children, below.children.count())
        self.on_change()

    def out_of_group(self):
        c = self.current
        if c is None or c.parent is None:
            return
        g = c.parent
        c.moveTo(self.stack_of(g), (g.index() or 0) + 1)
        self.on_change()

    def walk(self, stack=None, depth=0):
        """(layer, depth) top first, groups before their children."""
        stack = self.box.layers if stack is None else stack
        for i in reversed(range(stack.count())):
            layer = stack[i]
            yield layer, depth
            if layer.isGroup():
                yield from self.walk(layer.children, depth + 1)

    # ---- painting ----
    def set_tool(self, tool):
        if tool != "Text":
            self.text.finish()
        self.tool = tool
        paints = tool in ("Brush", "Eraser", "MaskHide", "MaskReveal")
        self.box.editing.enabled = tool != "Hand"
        self.box.editing.brushCursor = paints
        self.on_change()

    def _dab(self, x, y):
        c = self.current
        if c is None:
            return
        qx, qy = c.transform.mapFromDocument(x, y)
        mask = self.tool in ("MaskHide", "MaskReveal")
        lock = c.lockMaskPixels() if mask else c.lockPixels()
        if lock is None:
            return
        r = max(0.5, self.box.editing.brushRadius)
        x0, x1 = max(0, int(math.floor(qx - r))), min(lock.width - 1, int(math.ceil(qx + r)))
        y0, y1 = max(0, int(math.floor(qy - r))), min(lock.height - 1, int(math.ceil(qy + r)))
        buf = lock.buffer
        inside = self._inside_selection(c)
        cr, cg, cb, ca = self.color
        if mask:
            target = (255, 255, 255, 255) if self.tool == "MaskReveal" else (0, 0, 0, 255)
        elif self.tool == "Eraser":
            target = (0, 0, 0, 0)
        else:  # premultiplied BGRA
            target = (cb * ca // 255, cg * ca // 255, cr * ca // 255, ca)
        for py in range(y0, y1 + 1):
            row = py * lock.stride
            for px in range(x0, x1 + 1):
                cover = min(1.0, max(0.0, r + 0.5 - math.hypot(px + 0.5 - qx, py + 0.5 - qy))) * self.strength
                if cover <= 0 or not inside(px, py):
                    continue
                i = row + px * 4
                for k in range(3 if mask else 4):
                    buf[i + k] = int(round(buf[i + k] + (target[k] - buf[i + k]) * cover))
        lock.changed(x0, y0, x1 - x0 + 1, y1 - y0 + 1)
        lock.unlock()

    def stroke_start(self, x, y, mods=0):
        c = self.current
        if self.tool == "Text":
            self.text.press(x, y, mods, self.target_stack(), lmb.Color(*self.color), self.counter + 1)
            if self.text.layer is not None and self.text.layer is not self.current:
                self.counter += 1
                self.current = self.text.layer
                self.on_change()
            return
        if self.tool == "SelectWand":
            self.wand(x, y, mods)
            return
        if self.tool in SELECT_SHAPES:
            self.selection.begin(SELECT_SHAPES[self.tool], x, y, mods)
            return
        if self.tool == "Move":
            if c is not None and not c.isGroup():
                self._moving = True
                self._last = (x, y)
            return
        if c is None or self.tool == "Hand":
            return
        mask = self.tool in ("MaskHide", "MaskReveal")
        if c.isText() and not mask:
            self.on_message("A text layer: change it with the text tool")
            return
        if mask and not c.hasMask():
            self.add_mask(c)
        img = c.image()
        if img is None or c.rotation != lmb.Rotation.None_:
            return
        before = c.copyRegion(0, 0, img.width, img.height, mask=mask)
        if before is None:
            return
        self.undo_steps.append((c, mask, before))
        del self.undo_steps[:-30]
        self._painting = True
        self._last = (x, y)
        self._dab(x, y)

    def stroke_move(self, x, y):
        if self.tool == "Text":
            return self.text.move(x, y)
        if self.selection.dragging:
            self.selection.update(x, y)
            return
        c = self.current
        if self._moving and c is not None:
            c.transform.x += x - self._last[0]
            c.transform.y += y - self._last[1]
            self._last = (x, y)
            self.on_change()
            return
        if not self._painting:
            return
        r = max(0.5, self.box.editing.brushRadius)
        lx, ly = self._last
        steps = max(1, int(math.hypot(x - lx, y - ly) / (r * 0.25)))
        for i in range(1, steps + 1):
            self._dab(lx + (x - lx) * i / steps, ly + (y - ly) * i / steps)
        self._last = (x, y)

    def stroke_end(self):
        self.text.release()
        if self.selection.dragging:
            self.selection.finish()
            self.on_change()
        self._painting = False
        self._moving = False

    def undo(self):
        if not self.undo_steps:
            return
        layer, mask, before = self.undo_steps.pop()
        if mask == "style":  # a layer style edit: the style before
            layer.setStyle(before)
            self.on_change()
            return
        if mask == "text":  # a text edit: the settings before, or a new text layer goes away
            if before is not None:
                layer.setText(before)
            else:
                i = layer.index()
                if i is not None:
                    self.stack_of(layer).remove(i)
            self.on_change()
            return
        layer.pasteRegion(before, 0, 0, mask=mask)

    # ---- the selection ----
    def _inside_selection(self, layer):
        """f(x, y) for layer pixels: inside the selection (everything when there is none)."""
        sel = self.selection
        if sel.empty():
            return lambda x, y: True
        if layer.transform.isIdentity():
            return sel.contains
        def inside(x, y):
            dx, dy = layer.transform.mapToDocument(x + 0.5, y + 0.5)
            return sel.contains(int(math.floor(dx)), int(math.floor(dy)))
        return inside

    def wand(self, x, y, mods=0):
        """The magic wand on the current layer's colors (as shown in the document)."""
        c = self.current
        img = None if c is None or c.isGroup() else c.image()
        if img is None:
            return
        ident = c.transform.isIdentity()

        def at(dx, dy):
            if ident:
                lx, ly = dx, dy
            else:
                fx, fy = c.transform.mapFromDocument(dx + 0.5, dy + 0.5)
                lx, ly = int(math.floor(fx)), int(math.floor(fy))
            if 0 <= lx < img.width and 0 <= ly < img.height:
                i = (ly * img.width + lx) * 4
                return img.data[i:i + 4]
            return None
        seed = at(int(math.floor(x)), int(math.floor(y)))
        if seed is None:
            return
        tol = self.wand_tolerance

        def similar(px, py):
            p = at(px, py)
            return p is not None and max(abs(p[0] - seed[0]), abs(p[1] - seed[1]), abs(p[2] - seed[2]), abs(p[3] - seed[3])) <= tol
        self.selection.wand(int(math.floor(x)), int(math.floor(y)), mods, similar)
        self.on_change()

    def _runs(self):
        """(y, x0, x1) runs of selected pixels in document coordinates."""
        for y, row in enumerate(self.selection.rows):
            for m in sel_mod._RUNS.finditer(row):
                yield y, m.start(), m.end()

    def copy(self, layer=None):
        """The selected pixels of the current layer (or of `layer`), cut to the selection's bounds."""
        c = layer or self.current
        b = self.selection.bounds()
        img = None if c is None or c.isGroup() else c.image()
        if b is None or img is None:
            self.on_message("Nothing to copy (no selection or not an image layer)")
            return False
        bx, by, bw, bh = b
        out = bytearray(bw * bh * 4)
        ident = c.transform.isIdentity()
        for y, x0, x1 in self._runs():
            if ident:  # (whole runs at once)
                a, z = max(x0, 0), min(x1, img.width)
                if 0 <= y < img.height and z > a:
                    out[((y - by) * bw + a - bx) * 4:((y - by) * bw + z - bx) * 4] = img.data[(y * img.width + a) * 4:(y * img.width + z) * 4]
                continue
            for x in range(x0, x1):
                fx, fy = c.transform.mapFromDocument(x + 0.5, y + 0.5)
                lx, ly = int(math.floor(fx)), int(math.floor(fy))
                if 0 <= lx < img.width and 0 <= ly < img.height:
                    i = (ly * img.width + lx) * 4
                    out[((y - by) * bw + x - bx) * 4:((y - by) * bw + x - bx) * 4 + 4] = img.data[i:i + 4]
        self.clip = (lmb.Image(bw, bh, bytes(out)), bx, by)
        return True

    def copy_merged(self):
        """The selected part of the whole picture."""
        b = self.selection.bounds()
        if b is None:
            self.on_message("Nothing selected")
            return
        img = self.box.composite()
        bx, by, bw, bh = b
        out = bytearray(bw * bh * 4)
        for y, x0, x1 in self._runs():
            z = min(x1, img.width)
            if y < img.height and z > x0:
                out[((y - by) * bw + x0 - bx) * 4:((y - by) * bw + z - bx) * 4] = img.data[(y * img.width + x0) * 4:(y * img.width + z) * 4]
        self.clip = (lmb.Image(bw, bh, bytes(out)), bx, by)

    def cut(self):
        if self.copy():
            self.delete_selected()

    def paste(self):
        """The clipboard as a new layer where it came from (selected)."""
        if self.clip is None:
            self.on_message("The clipboard is empty")
            return None
        img, x, y = self.clip
        self.counter += 1
        layer = self.target_stack().add()
        layer.name = f"Pasted {self.counter}"
        layer.setImage(img.width, img.height, img.data)
        layer.transform.x, layer.transform.y = float(x), float(y)
        self.select(layer)
        self.selection.set_rect(x, y, img.width, img.height)
        return layer

    def _edit_selected(self, value4):
        """Every selected pixel of the current layer becomes value4 (4 bytes), with an undo step."""
        c = self.current
        img = None if c is None or c.isGroup() else c.image()
        if img is None or self.selection.empty():
            self.on_message("Nothing selected, or not an image layer")
            return
        self.undo_steps.append((c, False, c.copyRegion(0, 0, img.width, img.height)))
        del self.undo_steps[:-30]
        lock = c.lockPixels()
        if lock is None:
            return
        buf = lock.buffer
        if c.transform.isIdentity():
            for y, x0, x1 in self._runs():
                a, z = max(x0, 0), min(x1, lock.width)
                if y < lock.height and z > a:
                    buf[y * lock.stride + a * 4:y * lock.stride + z * 4] = value4 * (z - a)
        else:
            inside = self._inside_selection(c)
            for y in range(lock.height):
                for x in range(lock.width):
                    if inside(x, y):
                        buf[y * lock.stride + x * 4:y * lock.stride + x * 4 + 4] = value4
        lock.changedAll()
        lock.unlock()

    def delete_selected(self):
        self._edit_selected(bytes(4))

    def fill_selected(self):
        r, g, b, a = self.color
        self._edit_selected(bytes((b * a // 255, g * a // 255, r * a // 255, a)))

    def actions(self):
        """The menu commands for the UIs: (menu, label, shortcut, run, checked or None, separator before)."""
        s = self.selection
        a = [("Edit", "Copy", "Ctrl+C", self.copy, None, True),
             ("Edit", "Copy merged (all layers)", "Ctrl+Shift+C", self.copy_merged, None, False),
             ("Edit", "Cut", "Ctrl+X", self.cut, None, False),
             ("Edit", "Paste as a new layer", "Ctrl+V", self.paste, None, False),
             ("Edit", "Delete the selected pixels", "Del", self.delete_selected, None, False),
             ("Edit", "Fill the selection with the color", "Shift+F5", self.fill_selected, None, False),
             ("Select", "All", "Ctrl+A", s.select_all, None, False),
             ("Select", "None", "Ctrl+Shift+A", s.clear, None, False),
             ("Select", "Invert", "Ctrl+Shift+I", s.invert, None, False)]
        for i, m in enumerate(sel_mod.MODES):
            a.append(("Select", sel_mod.MODE_LABELS[m], "", lambda m=m: setattr(s, "mode", m), lambda m=m: s.mode == m, i == 0))
        a.append(("View", "Fullscreen (F11; Escape leaves): the panels show at the edges", "", self.box.toggleFullscreen,
                  lambda: bool(self.box.fullscreen), True))
        # the Text menu: the style of the edited (or selected) text layer and of new ones
        t = self.text

        def style(change):
            return lambda: t.set_style(change, self.current)

        def flip(attr, on, off):
            return style(lambda st: setattr(st, attr, off if getattr(st, attr) == on else on))
        a += [("Text", "Bold (Ctrl+B while typing)", "", flip("weight", 700, 400), lambda: t.style.weight >= 700, False),
              ("Text", "Italic (Ctrl+I)", "", flip("italic", True, False), lambda: t.style.italic, False),
              ("Text", "Underline (Ctrl+U)", "", flip("underline", True, False), lambda: t.style.underline, False),
              ("Text", "Outline", "", style(lambda st: (setattr(st, "strokeWidth", 0.0 if st.strokeWidth > 0 else max(1.0, st.size / 24)),
                                                       setattr(st, "strokeColor", lmb.Color(255, 255, 255)))),
               lambda: t.style.strokeWidth > 0, False),
              ("Text", "Wrap lines at 400 px", "", style(lambda st: setattr(st, "boxWidth", 0.0 if st.boxWidth > 0 else 400.0)),
               lambda: t.style.boxWidth > 0, False),
              ("Text", "The brush color", "", style(lambda st: setattr(st, "color", lmb.Color(*self.color))), None, False)]
        for i, (al, label) in enumerate(((lmb.TextAlign.Left, "Align left"), (lmb.TextAlign.Center, "Center"), (lmb.TextAlign.Right, "Align right"))):
            a.append(("Text", label, "", style(lambda st, al=al: setattr(st, "align", al)), lambda al=al: t.style.align == al, i == 0))
        for i, size in enumerate((16, 24, 32, 48, 72, 96, 144)):
            a.append(("Text", f"Size {size}", "", style(lambda st, size=size: setattr(st, "size", float(size))),
                      lambda size=size: t.style.size == size, i == 0))
        for i, f in enumerate(self.text_fonts()):
            a.append(("Text", f"Font: {f}", "", style(lambda st, f=f: setattr(st, "fontFamily", f)), lambda f=f: t.style.fontFamily == f, i == 0))
        return a

    @staticmethod
    def text_fonts():
        """The generic families and a few common installed ones (a real editor would offer all of them)."""
        installed = set(lmb.availableFontFamilies())
        return (["sans-serif", "serif", "monospace"] + [f for f in FONT_CHOICES if f in installed])[:9]

    # ---- effects ----
    def set_effect(self, attr, value):
        if self.current is not None:
            setattr(self.current.adjustments, attr, value)


def self_test(core: EditorCore, out_dir, pump, refreshes=None):
    """The shared headless check: a document with layers, a group, styles, a mask, a
    transform, painting with undo, effects, .lmb save/load and export."""
    failures = []

    def check(ok, what):
        if not ok:
            print("FAILED:", what)
            failures.append(what)

    b = core.box
    os.makedirs(out_dir, exist_ok=True)
    core.new_document(200, 150)
    check(b.layers.count() == 1 and b.document.size() == (200, 150), "a new document with a background")
    red = core.add_empty_layer()
    core.set_tool("Brush")
    core.stroke_start(50, 50)
    core.stroke_move(120, 60)
    core.stroke_end()
    img = red.image()
    px = img.data[(55 * img.width + 80) * 4:(55 * img.width + 80) * 4 + 4]
    check(px[3] > 200 and px[2] > 150, "the brush painted")
    core.undo()
    img = red.image()
    check(img.data[(55 * img.width + 80) * 4 + 3] == 0, "undo took it back")
    core.stroke_start(120, 60)
    core.stroke_end()
    red.blendMode = lmb.BlendMode.Multiply
    red.opacity = 0.5
    g = core.add_group()
    check(g.isGroup(), "a group")
    core.select(red)
    core.move_current(+1)
    core.into_group_below()
    check(red.parent is not None, "into the group")
    core.out_of_group()
    check(red.parent is None, "out of the group")
    core.select(red)
    core.add_mask(red)
    core.set_tool("MaskHide")
    core.stroke_start(120, 60)
    core.stroke_end()
    check(red.hasMask(), "a mask was added and painted")
    red.transform.x = 10.0
    red.transform.y = 5.0
    check(red.transform.x == 10.0, "the layer moved")
    red.adjustments.brightness = 0.2
    path = os.path.join(out_dir, "selftest.lmb")
    core.save_lmb(path)
    core.new_document(10, 10)
    core.open_lmb(path)
    pump()
    check(b.layers.count() == 3 and b.document.size() == (200, 150), "the layers came back")
    found = False
    for layer, _d in core.walk():
        if not layer.isGroup() and layer.blendMode == lmb.BlendMode.Multiply:
            found = layer.hasMask() and layer.transform.x == 10.0 and abs(layer.adjustments.brightness - 0.2) < 1e-9
    check(found, "style, mask, transform and effects came back")
    png = os.path.join(out_dir, "selftest.png")
    b.save(png)
    check(os.path.getsize(png) > 100, "exported")
    b.document.turn(1)
    check(b.document.size() == (150, 200), "the document turned")
    # ---- the selection ----
    core.new_document(200, 150)
    sel = core.selection
    check((sel.w, sel.h) == (200, 150) and sel.empty(), "the selection covers the document")
    sel_mod.run_selection_checks(check, sel, 200, 150)
    paint = core.add_empty_layer()
    core.set_tool("SelectRect")
    core.stroke_start(30, 30)
    core.stroke_move(50, 40)
    core.stroke_end()
    check(sel.bounds() == (30, 30, 20, 10), "the rectangle tool")
    core.set_tool("Brush")
    core.box.editing.brushRadius = 30.0
    core.stroke_start(40, 35)
    core.stroke_end()
    px = paint.image()

    def alpha(img, x, y):
        return img.data[(y * img.width + x) * 4 + 3]
    check(alpha(px, 35, 32) > 200 and alpha(px, 60, 35) == 0, "the brush stays inside the selection")
    check(core.copy(), "copied")
    pasted = core.paste()
    check(pasted is not None and pasted.transform.x == 30.0 and pasted.image().width == 20 and alpha(pasted.image(), 5, 2) > 200,
          "pasted as a new layer where it was")
    core.select(paint)
    core.delete_selected()
    check(alpha(paint.image(), 35, 32) == 0, "the selected pixels deleted")
    core.undo()
    check(alpha(paint.image(), 35, 32) > 200, "and back (undo)")
    sel.clear()
    core.select(b.layers[0])
    core.set_tool("SelectWand")
    core.stroke_start(5, 5)
    check(sel.contains(199, 149), "the magic wand")
    check(len(core.actions()) >= 12, "the menu commands")
    # the layer style dialog's logic
    styled = core.add_empty_layer()
    check(core.style_begin(), "a layer style for the layer")
    check(core.style_value("stroke.enabled") is False, "the defaults")
    core.set_style_value("stroke.enabled", True)
    core.set_style_value("stroke.size", 6.0)
    check(styled.style().stroke.enabled and styled.style().stroke.size == 6, "values set live")
    core.style_cancel()
    check(not styled.style().stroke.enabled, "cancel puts the old style back")
    core.style_begin()
    core.set_style_value("dropShadow.enabled", True)
    cone = lmb.layerStyleSchema()["contours"]["Cone"]
    core.set_style_value("dropShadow.contour", cone)
    check(core.style_value("dropShadow.contour") == cone, "a contour preset")
    core.set_style_value("patternOverlay.fill.pattern", "Bricks")
    check(core.style_load_pattern("bevel.texture.pattern", os.path.join(out_dir, "selftest.png"))
          and styled.style().bevel.texture.pattern.width == 200, "an own pattern from a file")
    check(not core.style_load_pattern("bevel.texture.pattern", os.path.join(out_dir, "missing.png")), "a missing file")
    check(styled.style().patternOverlay.fill.pattern == "Bricks", "a built-in pattern by name")
    core.style_commit()
    check(styled.style().dropShadow.enabled, "committed")
    core.undo()
    check(not styled.style().dropShadow.enabled, "and undone")
    group = core.add_group()
    core.select(group)
    check(core.style_begin() and core.set_style_value("stroke.enabled", True) and group.style().stroke.enabled, "a group's style")
    check(core.style_add_more("stroke") and core.style_add_more("stroke") and len(core.style_value("moreStrokes")) == 2
          and len(core.style_entries()) == len(lmb.layerStyleSchema()["sections"]) + 2, "two more strokes")
    check(core.set_style_value("moreStrokes.1.size", 7.0) and group.style().moreStrokes[1].size == 7.0, "an added stroke's setting")
    check(core.style_remove_more("stroke", 0) and len(group.style().moreStrokes) == 1 and group.style().moreStrokes[0].size == 7.0,
          "one removed")
    check(not core.style_add_more("satin"), "satin has no more")
    core.style_cancel()
    core.remove_current()
    core.select(styled)
    core._fullscreen(True)  # (the panels' part of fullscreen; no fullscreen window on the screen)
    check(b.docks.left.mode == lmb.DockMode.AutoReveal and b.docks.right.mode == lmb.DockMode.AutoReveal,
          "fullscreen: the panels show at the edges")
    core._fullscreen(False)
    check(b.docks.left.mode == lmb.DockMode.Pinned, "back: the panels pinned again")
    # ---- the text tool ----
    sel.clear()
    before = b.layers.count()
    core.set_tool("Text")
    core.stroke_start(40, 60)
    core.stroke_end()
    t = core.text.layer
    K, M = lmb.Key, lmb.Modifiers
    check(t is not None and t.isText() and b.editing.textInput and core.current is t, "a click makes a text layer and types into it")
    check(b.editing.textCursorInWidget() is not None, "the input method knows the caret")
    if t is not None:
        b.processTextInput("Hlo")
        b.processKeyPress(K.Left)
        b.processKeyPress(K.Left)
        b.processTextInput("el")
        check(t.textSettings().text == "Hello", "typed with the caret moved")
        b.processKeyPress(K.End)
        b.processKeyPress(K.Enter)
        b.processTextInput("Wörld")
        b.processKeyPress(K.Home, M.Shift)
        check(core.text.selected() == "Wörld", "Shift+Home selects the line")
        b.processKeyPress(K.C, M.Ctrl)
        b.processKeyPress(K.Backspace)
        b.processKeyPress(K.V, M.Ctrl)
        b.processKeyPress(K.V, M.Ctrl)
        check(t.textSettings().text == "Hello\nWörldWörld", "copy, delete, paste twice")
        b.processKeyPress(K.Up)
        check(core.text.caret <= 5, "Up goes to the first line")
        b.processKeyPress(K.B, M.Ctrl)
        check(t.textSettings().weight == 700, "Ctrl+B: bold")
        big = t.size()
        core.text.set_style(lambda st: setattr(st, "size", 24.0))
        check(t.size()[1] < big[1], "a smaller size")
        b.processKeyPress(K.Escape)
        check(not core.text.editing and not b.editing.textInput, "Escape ends the edit")
        fonts = bool(lmb.availableFontFamilies())
        cx, cy, _w, _h = t.textCaret(2)
        core.stroke_start(*t.transform.mapToDocument(cx, cy + 5))
        core.stroke_end()
        check(core.text.layer is t and (not fonts or core.text.caret == 2), "clicked into the text: the caret there")
        core.set_tool("Hand")
        core.set_tool("Text")
        inside = t.transform.mapToDocument(cx, cy + 5)
        core.text.hover(inside)
        core.stroke_start(*inside)  # (over a text layer: edits it, no new layer)
        core.stroke_end()
        check(core.text.layer is t and b.layers.count() == before + 1, "the text tool over a text layer edits it")
        core.stroke_start(190, 140)
        core.stroke_end()
        check(core.text.layer is not t and b.layers.count() == before + 2, "a click elsewhere: a new text")
        core.set_tool("Hand")
        check(b.layers.count() == before + 1, "an empty new text goes away")
        core.undo()
        core.undo()
        check(b.layers.count() == before, "undo takes the new text layer away")
    if refreshes is not None:
        check(idle_check(pump, refreshes), "the UI comes to rest (no refresh loop)")
    print(f"image editor self test: {len(failures)} failure(s)" if failures else "image editor self test: OK")
    return 1 if failures else 0


def idle_check(pump, refreshes):
    """For the self tests: with nothing to do, the UI must come to rest (no refresh loop)."""
    before = refreshes()
    for _ in range(20):
        pump()
    return refreshes() - before <= 1
