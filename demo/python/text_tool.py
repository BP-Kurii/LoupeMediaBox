"""The image editor demo's text tool (Python; demo/cpp/text_tool.h and demo/dotnet/TextTool.cs do
the same): a click makes a text layer (or edits the one under the pointer), typing goes in
through the library's keyboard hooks (editing.textInput, onEditKey, onEditText), the caret and
the selection are overlays placed with the layer's caret geometry (textCaret, textIndexAt,
textRangeRects). The library ships no text tool; this is what a host builds.

Indexes are code points, which are Python str indexes."""
import loupemediabox as lmb

K = lmb.Key
CARET_BLINK = 0.53  # the caret blinks like the system's (seconds on, as long off)


class TextTool:
    def __init__(self, box, on_change, on_commit, on_undo):
        """on_commit(layer, settings_before or None for a new layer): an edit ended."""
        self.box = box
        self.on_change, self.on_commit, self.on_undo = on_change, on_commit, on_undo
        self.style = lmb.TextSettings(size=48)  # for new text, and what the Text menu changes
        self.layer = None
        self.text = ""
        self.caret = self.anchor = 0
        self._created = False
        self._dragging = False
        self._before = None
        self._clip = ""
        self._caret_ov = self._sel_ov = self._frame_ov = self._hover_ov = None
        box.onEditKey.connect(self.key)
        box.onEditText.connect(self.insert)
        box.onLayerRemove.connect(self._removed)

    @property
    def editing(self):
        return self.layer is not None

    def _removed(self, layer, *_):
        if self.layer is not None and layer is self.layer:  # (removed from outside: nothing to finish)
            self.layer = None
            self.box.editing.textInput = False
            self._show()

    # ---- the pointer ----
    def text_layer_at(self, x, y):
        """The topmost visible text layer under a document point."""
        def find(stack):
            for i in reversed(range(len(stack))):
                lay = stack[i]
                if not lay.visible:
                    continue
                if lay.isGroup():
                    hit = find(lay.children)
                    if hit is not None:
                        return hit
                elif lay.isText() and self._inside(lay, x, y):
                    return lay
            return None
        return find(self.box.layers)

    @staticmethod
    def _inside(lay, x, y):
        qx, qy = lay.transform.mapFromDocument(x, y)
        w, h = lay.size()
        return 0 <= qx < w and 0 <= qy < h

    def _index_at(self, x, y):
        return self.layer.textIndexAt(*self.layer.transform.mapFromDocument(x, y))

    def press(self, x, y, mods, target, color, number):
        """In the edited text: the caret (Shift: extends the selection); on another text layer:
        edits it; elsewhere: a new text layer."""
        if self.layer is not None and self._inside(self.layer, x, y):
            self.caret = self._index_at(x, y)
            if not mods & lmb.Modifiers.Shift:
                self.anchor = self.caret
            self._dragging = True
            self._show()
            return
        self.finish()
        hit = self.text_layer_at(x, y)
        if hit is not None:
            self._begin(hit, False)
            self.caret = self.anchor = self._index_at(x, y)
            self._dragging = True
            self._show()
            return
        lay = target.add()
        lay.name = f"Text {number}"
        lay.setText(self.style.copy(text="", color=color))
        cx, cy, _w, ch = lay.textCaret(0)  # the caret's middle where the click was
        lay.transform.x, lay.transform.y = x - cx, y - cy - ch / 2
        self._begin(lay, True)

    def hover(self, point):
        """The pointer without a button ((x, y) or None): a text layer under it gets a frame (a click edits it)."""
        lay = self.text_layer_at(*point) if point is not None else None
        if lay is not None and lay is self.layer:
            lay = None  # (the edited one has its frame already)
        o = self._overlay("_hover_ov")
        o.visible = lay is not None
        if lay is None:
            return
        box = lmb.VectorPath()
        w, h = lay.size()
        self._rect(box, 0, 0, w, h, lay)
        o.strokeColor = lmb.Color(60, 120, 255)
        o.strokeWidth = 1.0
        o.dashLength = 0.0
        o.setPath(box)

    def move(self, x, y):
        if self._dragging and self.layer is not None:
            self.caret = self._index_at(x, y)
            self._show()

    def release(self):
        self._dragging = False

    def finish(self):
        """The edit ends (the tool changed, Escape, a click elsewhere); an empty new text goes away."""
        self.hover(None)
        if self.layer is None:
            return
        lay, self.layer = self.layer, None
        self.box.editing.textInput = False
        self._show()
        if not self.text and self._created:
            stack = lay.parent.children if lay.parent else self.box.layers
            stack.remove(lay.index())
        elif self._created or lay.textSettings() != self._before:
            self.on_commit(lay, None if self._created else self._before)
        self.on_change()

    def set_style(self, change, other=None):
        """A style change from the Text menu: change(settings) edits it in place; the edited layer
        (or `other`, a selected text layer) follows."""
        change(self.style)
        lay = self.layer if self.layer is not None else (other if other is not None and other.isText() else None)
        if lay is None:
            return
        s = lay.textSettings()
        old = s.copy()
        change(s)
        if self.layer is not None:
            s.text = self.text
            lay.setText(s)
            self._show()
        else:
            lay.setText(s)
            self.on_commit(lay, old)

    # ---- the keyboard (the library sends it because editing.textInput is on) ----
    def key(self, key, mods, _repeat=False):
        if self.layer is None:
            return
        shift, ctrl = bool(mods & lmb.Modifiers.Shift), bool(mods & lmb.Modifiers.Ctrl)
        n = len(self.text)

        def go(to):
            self.caret = max(0, min(n, to))
            if not shift:
                self.anchor = self.caret
            self._show()
        if key == K.Left:
            return go(self._word_start(self.caret) if ctrl else self.caret - 1)
        if key == K.Right:
            return go(self._word_end(self.caret) if ctrl else self.caret + 1)
        if key == K.Home:
            return go(0 if ctrl else self.layer.textLineStart(self.caret))
        if key == K.End:
            return go(n if ctrl else self.layer.textLineEnd(self.caret))
        if key in (K.Up, K.Down):
            x, y, _w, h = self.layer.textCaret(self.caret)
            ty = y - h / 2 if key == K.Up else y + h * 1.5
            if ty < 0 or ty > self.layer.size()[1]:
                return go(0 if key == K.Up else n)
            return go(self.layer.textIndexAt(x, ty))
        if key == K.Backspace:
            if self.caret == self.anchor and self.caret > 0:
                self.anchor = self.caret - 1
            return self.insert("")
        if key == K.Delete:
            if self.caret == self.anchor and self.caret < n:
                self.anchor = self.caret + 1
            return self.insert("")
        if key == K.Enter:
            return self.insert("\n")
        if key == K.Escape:
            return self.finish()
        if not ctrl:
            return  # (characters come as onEditText)
        if key == K.A:
            self.anchor, self.caret = 0, n
            self._show()
        elif key == K.C:
            self._clip = self.selected()
        elif key == K.X:
            self._clip = self.selected()
            self.insert("")
        elif key == K.V:
            self.insert(self._clip)
        elif key == K.B:
            self.set_style(lambda s: setattr(s, "weight", 400 if s.weight >= 700 else 700))
        elif key == K.I:
            self.set_style(lambda s: setattr(s, "italic", not s.italic))
        elif key == K.U:
            self.set_style(lambda s: setattr(s, "underline", not s.underline))
        elif key == K.Z:
            self.finish()
            self.on_undo()

    def insert(self, s):
        """Typed text (or "" to delete): replaces the selection."""
        if self.layer is None:
            return
        a, b = sorted((self.caret, self.anchor))
        self.text = self.text[:a] + s + self.text[b:]
        self.caret = self.anchor = a + len(s)
        self.layer.setText(self.layer.textSettings().copy(text=self.text))
        self._show()

    def selected(self):
        a, b = sorted((self.caret, self.anchor))
        return self.text[a:b]

    def _word_start(self, i):
        while i > 0 and self.text[i - 1] == " ":
            i -= 1
        while i > 0 and self.text[i - 1] not in " \n":
            i -= 1
        return i

    def _word_end(self, i):
        n = len(self.text)
        while i < n and self.text[i] == " ":
            i += 1
        while i < n and self.text[i] not in " \n":
            i += 1
        return i

    def _begin(self, lay, created):
        self.layer = lay
        self._created = created
        self._before = lay.textSettings()
        self.text = self._before.text
        self.caret = self.anchor = len(self.text)
        self.box.editing.textInput = True
        self._show()
        self.on_change()

    # ---- the overlays: the caret, the selection and a dashed frame around the edited text ----
    def _overlay(self, slot):
        o = getattr(self, slot)
        if o is None:
            o = self.box.overlays.add()
            o.z = 90
            setattr(self, slot, o)
        return o

    def _rect(self, path, x, y, w, h, layer=None):
        t = (layer or self.layer).transform
        pts = [t.mapToDocument(px, py) for px, py in ((x, y), (x + w, y), (x + w, y + h), (x, y + h))]
        path.addPolygon(pts)

    def _show(self):
        caret, sel, frame = self._overlay("_caret_ov"), self._overlay("_sel_ov"), self._overlay("_frame_ov")
        on = self.layer is not None
        caret.visible = sel.visible = frame.visible = on
        if not on:
            self.box.editing.setTextCursor(0, 0, 0, 0)
            return
        t = self.layer.transform
        x, y, _w, h = self.layer.textCaret(self.caret)
        line = lmb.VectorPath()
        line.moveTo(*t.mapToDocument(x, y)).lineTo(*t.mapToDocument(x, y + h))
        caret.strokeColor = lmb.Color(0, 0, 0)
        caret.blinkInterval = CARET_BLINK  # (setPath shows it at once: steady while typing)
        caret.strokeWidth = 2.0
        caret.setPath(line)
        # the input method's windows next to the caret
        (x0, y0), (x1, y1) = t.mapToDocument(x, y), t.mapToDocument(x, y + h)
        self.box.editing.setTextCursor(min(x0, x1), min(y0, y1), abs(x1 - x0), abs(y1 - y0))
        marked = lmb.VectorPath()
        for r in self.layer.textRangeRects(self.anchor, self.caret):
            self._rect(marked, *r)
        sel.fillColor = lmb.Color(60, 120, 255, 90)
        sel.strokeWidth = 0.0
        sel.setPath(marked)
        box = lmb.VectorPath()
        w, h = self.layer.size()
        self._rect(box, 0, 0, w, h)
        frame.strokeColor = lmb.Color(255, 255, 255)
        frame.gapColor = lmb.Color(0, 0, 0)
        frame.dashLength = 4.0
        frame.strokeWidth = 1.0
        frame.setPath(box)
