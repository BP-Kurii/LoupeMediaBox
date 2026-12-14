"""Pythonic API of the LoupeMediaBox core, same names as in C++:

    box = LoupeMediaBox()
    box.layers.add().load("image.png")
    box.zoom.offsetX = 100
    box.zoom.wheelModifiers = Modifiers.Ctrl
    box.onZoomChange.connect(lambda factor: print(factor))
"""
import copy
import ctypes
import json
import weakref
import math
from enum import IntEnum, IntFlag
from typing import Any, BinaryIO, List, NamedTuple, Optional, Union

from . import _native as n


# --------------------------------------------------------------------------- enums & types

class Modifiers(IntFlag):
    None_ = 0
    Shift = 1
    Ctrl = 2
    Alt = 4
    AltGr = 8


class MouseButton(IntEnum):
    None_ = 0
    Left = 1
    Right = 2
    Middle = 3
    X1 = 4
    X2 = 5


# Toolkit-neutral keys, same values as lmb::Key: letters ("A".."Z") and digits
# ("Digit0".."Digit9") are their ASCII codes, F1..F12 = 300..311.
# Shift+Tab is Key.Tab with Modifiers.Shift.
Key = IntEnum("Key", [
    ("Unknown", 0), ("Space", 0x20), ("Plus", 0x2B), ("Comma", 0x2C), ("Minus", 0x2D), ("Period", 0x2E),
    ("Escape", 256), ("Tab", 257), ("Backspace", 258), ("Enter", 259), ("Insert", 260), ("Delete", 261), ("Pause", 262),
    ("Home", 263), ("End", 264), ("Left", 265), ("Up", 266), ("Right", 267), ("Down", 268), ("PageUp", 269), ("PageDown", 270), ("Alt", 271),
    ("MediaPlayPause", 400), ("MediaStop", 401), ("MediaNext", 402), ("MediaPrevious", 403),
    ("VolumeUp", 404), ("VolumeDown", 405), ("VolumeMute", 406),
] + [(chr(c), c) for c in range(ord("A"), ord("Z") + 1)]
  + [(f"Digit{d}", ord("0") + d) for d in range(10)]
  + [(f"F{k}", 299 + k) for k in range(1, 13)])


class FocusReason(IntEnum):
    Other = 0
    Tab = 1
    Backtab = 2
    Mouse = 3


class CursorShape(IntEnum):
    Arrow = 0
    OpenHand = 1
    ClosedHand = 2
    ZoomIn = 3
    Crosshair = 4
    Hidden = 5  # (the brush cursor shows where the pointer is)


class PanAxis(IntEnum):
    Both = 0
    HorizontalOnly = 1
    VerticalOnly = 2


class Interpolation(IntEnum):
    Auto = 0
    Nearest = 1
    Bilinear = 2


class BlendMode(IntEnum):
    Normal = 0
    Multiply = 1
    Screen = 2
    Overlay = 3
    Darken = 4
    Lighten = 5
    ColorDodge = 6
    ColorBurn = 7
    HardLight = 8
    SoftLight = 9
    Difference = 10
    Exclusion = 11
    Hue = 12
    Saturation = 13
    Color = 14
    Luminosity = 15
    LinearDodge = 16
    LinearBurn = 17
    Subtract = 18
    Divide = 19


class BlendScope(IntEnum):
    Global = 0       # blend with everything below (default)
    WithinGroup = 1  # only with the layers below it in the same group
    BelowOnly = 2    # only with the layer directly below it


class FillRule(IntEnum):
    NonZero = 0
    EvenOdd = 1


class VectorPath:
    """Vector outline for vector masks (same commands as lmb::VectorPath)."""
    MOVE, LINE, QUAD, CUBIC, CLOSE = range(5)

    def __init__(self):
        self.commands = []
        self.coords = []

    def moveTo(self, x, y):
        self.commands.append(self.MOVE); self.coords += [x, y]; return self

    def lineTo(self, x, y):
        self.commands.append(self.LINE); self.coords += [x, y]; return self

    def quadTo(self, cx, cy, x, y):
        self.commands.append(self.QUAD); self.coords += [cx, cy, x, y]; return self

    def cubicTo(self, c1x, c1y, c2x, c2y, x, y):
        self.commands.append(self.CUBIC); self.coords += [c1x, c1y, c2x, c2y, x, y]; return self

    def close(self):
        self.commands.append(self.CLOSE); return self

    def addRect(self, x, y, w, h):
        return self.moveTo(x, y).lineTo(x + w, y).lineTo(x + w, y + h).lineTo(x, y + h).close()

    def addEllipse(self, x, y, w, h):
        k = 0.5522847498307936
        cx, cy, rx, ry = x + w / 2, y + h / 2, w / 2, h / 2
        self.moveTo(cx + rx, cy)
        self.cubicTo(cx + rx, cy + k * ry, cx + k * rx, cy + ry, cx, cy + ry)
        self.cubicTo(cx - k * rx, cy + ry, cx - rx, cy + k * ry, cx - rx, cy)
        self.cubicTo(cx - rx, cy - k * ry, cx - k * rx, cy - ry, cx, cy - ry)
        self.cubicTo(cx + k * rx, cy - ry, cx + rx, cy - k * ry, cx + rx, cy)
        return self.close()

    def addPolygon(self, points):
        if len(points) >= 2:
            self.moveTo(*points[0])
            for p in points[1:]:
                self.lineTo(*p)
            self.close()
        return self

    def isEmpty(self):
        return not self.commands


class TransparencyBackground(IntEnum):
    Checkerboard = 0
    SolidColor = 1


class DoubleClickAction(IntEnum):
    """What a double click on the image does (box.doubleClickAction); None: a second press."""
    None_ = 0
    Fit = 1
    Fullscreen = 2


class EditEvent(NamedTuple):
    """box.onEditPress/Move/Release/Hover, onDoubleClick (lmb/editing.h)."""
    imageX: float      # image (document) coordinates, sub-pixel
    imageY: float
    x: int             # the pixel under it
    y: int
    widgetX: float
    widgetY: float
    button: int        # MouseButton (None_ for moves / hover)
    modifiers: int


class TextAlign(IntEnum):
    Left = 0
    Center = 1
    Right = 2


class TextSettings:
    """A text layer's settings (lmb/text.h): layer.setText(TextSettings(text="Hello", size=48))."""
    _FIELDS = ("text", "fontFamily", "size", "weight", "italic", "underline", "color", "align", "lineHeight",
               "letterSpacing", "boxWidth", "strokeColor", "strokeWidth")

    def __init__(self, text: str = "", fontFamily: str = "sans-serif", size: float = 32.0, weight: int = 400,
                 italic: bool = False, underline: bool = False, color: "Color" = None, align: TextAlign = TextAlign.Left,
                 lineHeight: float = 1.25, letterSpacing: float = 0.0, boxWidth: float = 0.0,
                 strokeColor: "Color" = None, strokeWidth: float = 0.0):
        self.text = text                    # '\n' starts a new line
        self.fontFamily = fontFamily        # a CSS family list ("Noto Serif, serif")
        self.size = size                    # font size in image pixels
        self.weight = weight                # 100..900 (700 = bold)
        self.italic = italic
        self.underline = underline
        self.color = color if color is not None else Color(0, 0, 0)
        self.align = align
        self.lineHeight = lineHeight        # line distance in multiples of size
        self.letterSpacing = letterSpacing  # extra pixels after each character
        self.boxWidth = boxWidth            # > 0: lines wrap at this width; 0: only at '\n'
        self.strokeColor = strokeColor if strokeColor is not None else Color(0, 0, 0)
        self.strokeWidth = strokeWidth      # an outline around the letters (0: none)

    def copy(self, **changes) -> "TextSettings":
        t = TextSettings(**{f: getattr(self, f) for f in self._FIELDS})
        for k, v in changes.items():
            setattr(t, k, v)
        return t

    def __eq__(self, other) -> bool:
        return isinstance(other, TextSettings) and all(getattr(self, f) == getattr(other, f) for f in self._FIELDS)

    def __repr__(self) -> str:
        return "TextSettings(" + ", ".join(f"{f}={getattr(self, f)!r}" for f in self._FIELDS) + ")"


def availableFontFamilies() -> List[str]:
    """The font families installed on this system (sorted), for a font chooser."""
    s = n.get_string(lambda _h, buf, size: n.lmb_font_families(buf, size), None)
    return s.split("\n") if s else []


class StyleNode:
    """Attribute access over a part of a layer style (lmb/layer_style.h): colors as Color,
    contours as [(x, y), ...], gradients as [(position, Color), ...], patterns as Image, a built-in
    pattern's name ("Bricks", see the schema's pattern fields) or None;
    enums as their names ("InnerBevel", "Multiply", ...). Unknown names raise AttributeError."""
    __slots__ = ("_d",)

    def __init__(self, data: dict):
        object.__setattr__(self, "_d", data)

    @staticmethod
    def _out(key, v):
        if isinstance(v, dict):
            return StyleNode(v)
        if key.startswith("more") and isinstance(v, list):  # more of a kind: nodes over the items
            return [StyleNode(x) for x in v]
        if isinstance(v, str) and v.startswith("#") and len(v) == 9:
            return Color(int(v[1:3], 16), int(v[3:5], 16), int(v[5:7], 16), int(v[7:9], 16))
        if key in ("contour", "glossContour"):
            return [tuple(p) for p in v]
        if key == "gradient" and isinstance(v, list):
            return [(s["position"], StyleNode._out("color", s["color"])) for s in v]
        return v

    @staticmethod
    def _in(key, v):
        if isinstance(v, StyleNode):
            return v._d
        if key.startswith("more") and isinstance(v, (list, tuple)):
            return [x._d if isinstance(x, StyleNode) else x for x in v]
        if isinstance(v, tuple) and len(v) in (3, 4) and all(isinstance(x, int) for x in v):
            c = Color(*v)
            return "#%02x%02x%02x%02x" % (c.r, c.g, c.b, c.a)
        if key in ("contour", "glossContour"):
            return [[float(x), float(y)] for x, y in v]
        if key == "gradient" and isinstance(v, list):
            return [{"position": float(p), "color": StyleNode._in("color", tuple(c))} for p, c in v]
        if isinstance(v, IntEnum):
            return v.name
        return v

    def __getattr__(self, key):
        try:
            return self._out(key, self._d[key])
        except KeyError:
            raise AttributeError(key) from None

    def __setattr__(self, key, value):
        if key not in self._d:
            raise AttributeError(key)
        self._d[key] = self._in(key, value)

    def __eq__(self, other):
        return isinstance(other, StyleNode) and self._d == other._d

    def __repr__(self):
        return f"{type(self).__name__}({self._d!r})"


def layerStyleSchema() -> dict:
    """The layer style's settings for dialogs: {"sections": [{"key", "label", "fields": [{"key", "type",
    "label", "min", "max", "step", "options"}]}], "contours": {name: points}, "gradients": {name: stops}}."""
    return json.loads(n.get_string(lambda _h, buf, size: n.lmb_layer_style_schema_json(buf, size), None))


class LayerStyle(StyleNode):
    """A layer style: style = LayerStyle(); style.dropShadow.enabled = True; layer.setStyle(style).
    Fields as in lmb/layer_style.h (dropShadow, innerShadow, outerGlow, innerGlow, bevel, satin,
    colorOverlay, gradientOverlay, patternOverlay, stroke, fillOpacity, ...)."""
    __slots__ = ()

    def __init__(self, data: Optional[dict] = None):
        if data is None:
            data = json.loads(n.get_string(lambda _h, buf, size: n.lmb_layer_style_default_json(buf, size), None))
        super().__init__(data)

    def copy(self) -> "LayerStyle":
        return LayerStyle(copy.deepcopy(self._d))

    _MORE = {"dropShadow": "moreDropShadows", "innerShadow": "moreInnerShadows", "colorOverlay": "moreColorOverlays",
             "gradientOverlay": "moreGradientOverlays", "stroke": "moreStrokes"}

    def addMore(self, kind: str) -> StyleNode:
        """Another effect of a kind ("dropShadow", "innerShadow", "colorOverlay", "gradientOverlay",
        "stroke"), drawn above the others: switched on, else the kind's defaults. Its node is live;
        remove one with style.moreDropShadows = [...] (or del from the list it gives and assign)."""
        if kind not in self._MORE:
            raise ValueError("addMore: not a kind with more: " + kind)
        item = copy.deepcopy(LayerStyle()._d[kind])
        item["enabled"] = True
        self._d[self._MORE[kind]].append(item)
        return StyleNode(item)


class PixelLock:
    """Writable pixels of a layer (or its mask) from layer.lockPixels() / lockMaskPixels():
    premultiplied BGRA rows of `stride` bytes. Use as a context manager; mark what you
    changed with changed(x, y, w, h) (or everything with changedAll()); leaving unlocks.
    numpy: np.frombuffer(lock.buffer, np.uint8).reshape(lock.height, lock.stride)[:, :lock.width * 4]."""

    def __init__(self, layer, mask, data, width, height, stride):
        self._layer, self._mask = layer, mask
        self.width, self.height, self.stride = width, height, stride
        self.buffer = (ctypes.c_ubyte * (stride * height)).from_address(ctypes.addressof(data.contents))
        self._dirty = None

    def changed(self, x, y, w, h):
        """Adds a changed rectangle (unioned until unlock)."""
        if w <= 0 or h <= 0:
            return
        if self._dirty is None:
            self._dirty = [x, y, x + w, y + h]
        else:
            d = self._dirty
            self._dirty = [min(d[0], x), min(d[1], y), max(d[2], x + w), max(d[3], y + h)]

    def changedAll(self):
        self.changed(0, 0, self.width, self.height)

    def unlock(self):
        if self._layer is None:
            return
        x0, y0, x1, y1 = self._dirty if self._dirty else (0, 0, 0, 0)
        fn = n.lmb_layer_unlock_mask_pixels if self._mask else n.lmb_layer_unlock_pixels
        fn(self._layer._h(), x0, y0, x1 - x0, y1 - y0)
        self._layer = None
        self.buffer = None  # (no access after unlocking)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.unlock()


class Editing:
    """`box.editing` (lmb/editing.h): while enabled, the edit button goes to the
    host (box.onEditPress/Move/Release in image coordinates) instead of panning."""

    def __init__(self, box):
        self._box = box

    @property
    def enabled(self) -> bool:
        return bool(n.lmb_editing_get_int(self._box._h, 0))

    @enabled.setter
    def enabled(self, value: bool):
        n.lmb_editing_set_int(self._box._h, 0, int(bool(value)))

    @property
    def button(self) -> "MouseButton":
        return MouseButton(n.lmb_editing_get_int(self._box._h, 1))

    @button.setter
    def button(self, value):
        n.lmb_editing_set_int(self._box._h, 1, int(value))

    def isPressed(self) -> bool:
        return bool(n.lmb_editing_get_int(self._box._h, 2))

    def _int(self, prop, value=None):
        if value is None:
            return bool(n.lmb_editing_get_int(self._box._h, prop))
        n.lmb_editing_set_int(self._box._h, prop, int(bool(value)))

    pixelGrid = property(lambda s: s._int(3), lambda s, v: s._int(3, v))     # 1 device pixel lines between pixels
    brushCursor = property(lambda s: s._int(4), lambda s, v: s._int(4, v))   # the brush outline at the pointer
    hidePointer = property(lambda s: s._int(5), lambda s, v: s._int(5, v))   # no system cursor with the brush cursor
    textInput = property(lambda s: s._int(6), lambda s, v: s._int(6, v))     # keys to onEditKey, typed text to onEditText
    pixelGridMinZoom = property(lambda s: n.lmb_editing_get_double(s._box._h, 0),
                                lambda s, v: n.lmb_editing_set_double(s._box._h, 0, float(v)))
    brushRadius = property(lambda s: n.lmb_editing_get_double(s._box._h, 1),
                           lambda s, v: n.lmb_editing_set_double(s._box._h, 1, float(v)))
    brushExactMinZoom = property(lambda s: n.lmb_editing_get_double(s._box._h, 2),
                                 lambda s, v: n.lmb_editing_set_double(s._box._h, 2, float(v)))

    @property
    def pixelGridColor(self) -> "Color":
        return Color._fromArgb(n.lmb_editing_get_grid_color(self._box._h))

    @pixelGridColor.setter
    def pixelGridColor(self, c):
        n.lmb_editing_set_grid_color(self._box._h, Color(*c)._argb())

    def setTextCursor(self, x: float, y: float, width: float, height: float) -> None:
        """Where the text caret is (image coordinates; 0 x 0: unknown): the adapters put the
        input method's composition and candidate windows there while textInput is on."""
        n.lmb_editing_set_text_cursor(self._box._h, float(x), float(y), float(width), float(height))

    def _rect(self, fn):
        v = [ctypes.c_double() for _ in range(4)]
        ok = fn(self._box._h, *[ctypes.byref(x) for x in v])
        return tuple(x.value for x in v) if ok else None

    def textCursor(self) -> "tuple[float, float, float, float] | None":
        """The caret set with setTextCursor (image coordinates), or None."""
        return self._rect(n.lmb_editing_get_text_cursor)

    def textCursorInWidget(self) -> "tuple[float, float, float, float] | None":
        """The caret in widget device pixels while textInput is on, or None (adapters read it)."""
        return self._rect(n.lmb_editing_get_text_cursor_in_widget)

    def setBrushStamp(self, coverage=None, width=0, height=0):
        """Your own brush: `coverage` bytes (one per pixel, nonzero = covered, row by row,
        e.g. numpy_mask.astype(np.uint8).tobytes()) of width x height; None: the disk again."""
        if coverage is None:
            n.lmb_editing_set_brush_stamp(self._box._h, None, 0, 0, 0)
        else:
            data = bytes(coverage)
            n.lmb_editing_set_brush_stamp(self._box._h, data, int(width), int(height), int(width))


class HardwareDecoding(IntEnum):
    """GPU video decoding (box.hardwareDecoding). Off by default: it takes GPU memory."""
    Off = 0
    Auto = 1
    Cuda = 2
    Vaapi = 3
    Vdpau = 4
    D3d11va = 5
    Dxva2 = 6


class MarkerStyle(IntEnum):
    Crosshair = 0  # a ring with four arms (default)
    Cross = 1
    Circle = 2
    Dot = 3


class MarkerColorMode(IntEnum):
    Single = 0     # every marker in `color`
    Sequence = 1   # marker i in colorSequence[i % n]


class Color(NamedTuple):
    """Straight (non-premultiplied) 8-bit RGBA color."""
    r: int
    g: int
    b: int
    a: int = 255

    @staticmethod
    def fromHex(rgb: int) -> "Color":
        return Color((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 255)

    def _argb(self) -> int:
        return ((self.a & 0xFF) << 24) | ((self.r & 0xFF) << 16) | ((self.g & 0xFF) << 8) | (self.b & 0xFF)

    @staticmethod
    def _fromArgb(v: int) -> "Color":
        return Color((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF, (v >> 24) & 0xFF)


class PointerInfo(NamedTuple):
    widgetX: float
    widgetY: float
    imageX: float
    imageY: float
    insideImage: bool
    modifiers: Modifiers


class Image(NamedTuple):
    """Pixel data in BGRA8 premultiplied (same layout as QImage.Format_ARGB32_Premultiplied)."""
    width: int
    height: int
    data: bytes

    @property
    def stride(self) -> int:
        return self.width * 4

    @staticmethod
    def load(path: str) -> "Optional[Image]":
        """Decodes an image file (the first frame) through the library's loaders; None on failure."""
        err = ctypes.create_string_buffer(256)
        h = n.lmb_image_load(str(path).encode("utf-8"), err, len(err))
        if not h:
            return None
        try:
            w, ht = n.lmb_image_width(h), n.lmb_image_height(h)
            return Image(w, ht, ctypes.string_at(n.lmb_image_data(h), w * ht * 4))
        finally:
            n.lmb_image_free(h)


class DecodeLimits(NamedTuple):
    """Limits for decoding files (process-wide). A few bytes can announce a picture of hundreds
    of megapixels or thousands of animation frames; lower these where files come from anywhere."""
    maxPixels: int = 1 << 28          # one picture: a frame, a layer, a page
    maxTotalPixels: int = 1 << 32     # one file: its layers or animation frames together


def setDecodeLimits(limits: DecodeLimits) -> None:
    """Sets the limits (clamped: 1 <= maxPixels <= 2**28, maxTotalPixels >= maxPixels)."""
    n.lmb_set_decode_limits(int(limits.maxPixels), int(limits.maxTotalPixels))


def decodeLimits() -> DecodeLimits:
    px, total = ctypes.c_int64(), ctypes.c_int64()
    n.lmb_get_decode_limits(ctypes.byref(px), ctypes.byref(total))
    return DecodeLimits(px.value, total.value)


class EnhanceStep(IntEnum):
    """The steps of a paused frame's enhanced still (StillEnhanceEvent.steps bits)."""
    Merge = 0
    RepairBlocks = 1
    Deblur = 2
    MotionDeblur = 3
    Deblock = 4          # the layer's filters on the still (left out for this frame only)
    Dering = 5
    Deband = 6
    DenoiseSpatial = 7
    DenoiseTemporal = 8
    AntiFlicker = 9
    ShadowsHighlights = 10
    Sharpen = 11
    Grain = 12
    Tone = 13            # brightness, contrast, gamma, saturation, hue, threshold


class StillEnhanceEvent:
    """box.onBeforeStillEnhance (with a Cancelable) / box.onStillEnhance: the enhanced still for
    the host's own models. The pictures are valid during the signal only (copy what a worker
    needs); later answers go to box.controlPanel.provideStill(id, image)."""

    def __init__(self, box, layer, ev, after: bool):
        self._box = box
        self.layer = layer
        self.id = int(ev.value)
        self.steps = int(ev.flag)          # EnhanceStep bits
        self._after = after
        self.allCanceled = False
        uid = ctypes.c_uint64()
        t = ctypes.c_double()
        x, y, w, h = (ctypes.c_int() for _ in range(4))
        n.lmb_still_event_info(box._h, ctypes.byref(uid), ctypes.byref(t), ctypes.byref(x), ctypes.byref(y), ctypes.byref(w), ctypes.byref(h))
        self.time = t.value
        self.visibleRegion = (x.value, y.value, w.value, h.value)  # the part the view shows (frame pixels)

    def runs(self, step: "EnhanceStep") -> bool:
        return bool(self.steps & (1 << int(step)))

    def cancel(self, step: "EnhanceStep"):
        """onBeforeStillEnhance: leave this step out for this frame."""
        self.steps &= ~(1 << int(step))

    def cancelAll(self):
        """onBeforeStillEnhance: all steps; the host makes the still (provideStill)."""
        self.steps = 0
        self.allCanceled = True

    def source(self) -> Optional["Image"]:
        """The shown frame as decoded (full resolution, before the layer's adjustments)."""
        return self.layer.image()

    def result(self) -> Optional["Image"]:
        """onStillEnhance: the built-in still."""
        if not self._after:
            return None
        w, h = n.size_pair(n.lmb_layer_get_image_size, self.layer._h())
        buf = (ctypes.c_ubyte * (w * h * 4))()
        if n.lmb_still_event_copy_result(self._box._h, buf, w, h, w * 4) != 0:
            return None
        return Image(w, h, bytes(buf))

    def setResult(self, image: "Image") -> bool:
        """onStillEnhance: replaces the built-in still (same size)."""
        data = bytes(image.data)
        return n.lmb_still_event_set_result(self._box._h, data, image.width, image.height, image.width * 4) == 0


# --------------------------------------------------------------------------- events

class Cancelable:
    """Passed to the onBefore* signals; cancel() stops the action."""

    __slots__ = ("_canceled",)

    def __init__(self):
        self._canceled = False

    def cancel(self):
        self._canceled = True

    def canceled(self) -> bool:
        return self._canceled

class Connection:
    def __init__(self, signal, slot):
        self._signal = weakref.ref(signal)
        self._slot = slot

    def disconnect(self):
        s = self._signal()
        if s is not None and self._slot in s._slots:
            s._slots.remove(self._slot)

    @property
    def connected(self) -> bool:
        s = self._signal()
        return s is not None and self._slot in s._slots


class Signal:
    """Same semantics as lmb::Signal: connect() returns a Connection, notify()
    calls the slots in order; (dis)connecting during delivery is safe."""

    def __init__(self):
        self._slots = []

    def connect(self, slot) -> Connection:
        self._slots.append(slot)
        return Connection(self, slot)

    def disconnectAll(self):
        self._slots.clear()

    def connectionCount(self) -> int:
        return len(self._slots)

    def notify(self, *args):
        for slot in list(self._slots):
            if slot in self._slots:
                slot(*args)


# --------------------------------------------------------------------------- property descriptors

class _ZoomDouble:
    def __init__(self, name):
        self.pid = n.ZOOM_DOUBLE[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_zoom_get_double(obj._box._h, self.pid)

    def __set__(self, obj, value):
        n.lmb_zoom_set_double(obj._box._h, self.pid, float(value))


class _ZoomInt:
    def __init__(self, name, kind=int):
        self.pid = n.ZOOM_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_zoom_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_zoom_set_int(obj._box._h, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


class _BoxColor:
    def __init__(self, name):
        self.pid = n.BOX_COLOR[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else Color._fromArgb(n.lmb_box_get_color(obj._h, self.pid))

    def __set__(self, obj, value):
        n.lmb_box_set_color(obj._h, self.pid, Color(*value)._argb())


class _BoxInt:
    def __init__(self, name, kind=int):
        self.pid = n.BOX_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_box_get_int(obj._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_box_set_int(obj._h, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


# --------------------------------------------------------------------------- zoom

class _PlaybackDouble:
    def __init__(self, name, readonly=False):
        self.pid = n.PLAYBACK_DOUBLE[name]
        self.readonly = readonly

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_playback_get_double(obj._box._h, self.pid)

    def __set__(self, obj, value):
        if self.readonly:
            raise AttributeError("read-only property")
        n.lmb_playback_set_double(obj._box._h, self.pid, float(value))


class _PlaybackInt:
    def __init__(self, name, kind=int):
        self.pid = n.PLAYBACK_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_playback_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_playback_set_int(obj._box._h, self.pid, int(value)) != 0:
            raise AttributeError("read-only property")


class TimeRange(NamedTuple):
    """A playback time range in seconds; None = timeline start / end."""
    start: Optional[float]
    end: Optional[float]


def _argb(color) -> int:
    """(r, g, b[, a]) or 0xAARRGGBB -> 0xAARRGGBB."""
    if isinstance(color, int):
        return color & 0xFFFFFFFF
    r, g, b = color[0], color[1], color[2]
    a = color[3] if len(color) > 3 else 255
    return (a << 24) | (r << 16) | (g << 8) | b


class Painter:
    """Anti-aliased drawing onto a BGRA frame (lmb/painter.h); a CustomControlPanel's
    render() gets one. Paths: lists of ("M", x, y), ("L", x, y), ("Q", cx, cy, x, y),
    ("C", c1x, c1y, c2x, c2y, x, y), ("Z",). Colors: (r, g, b[, a]) or 0xAARRGGBB."""

    _CODES = {"M": 0, "L": 1, "Q": 2, "C": 3, "Z": 4}

    def __init__(self, data, width, height, stride, alpha=1.0, originX=0.0, originY=0.0):
        self._owned = True
        self._h = n.lmb_painter_create(ctypes.cast(data, ctypes.c_void_p), width, height, stride, alpha, originX, originY)

    @classmethod
    def _borrow(cls, handle):
        """A painter the core owns (box.onDrawOverlay): valid during the call only."""
        p = cls.__new__(cls)
        p._owned, p._h = False, handle
        return p

    def close(self):
        if self._h and self._owned:
            n.lmb_painter_destroy(self._h)
        self._h = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def __del__(self):
        self.close()

    @classmethod
    def _path(cls, path):
        if isinstance(path, VectorPath):  # (the same commands as the tuples)
            letters, sizes = "MLQCZ", (2, 2, 4, 6, 0)
            items, k = [], 0
            for c in path.commands:
                items.append((letters[c], *path.coords[k:k + sizes[c]]))
                k += sizes[c]
            path = items
        flat = []
        for el in path:
            flat.append(float(cls._CODES[el[0]]))
            flat.extend(float(v) for v in el[1:])
        return (ctypes.c_double * len(flat))(*flat), len(flat)

    @staticmethod
    def rect(x, y, w, h):
        return [("M", x, y), ("L", x + w, y), ("L", x + w, y + h), ("L", x, y + h), ("Z",)]

    def fill(self, path, color):
        arr, count = self._path(path)
        n.lmb_painter_fill_path(self._h, arr, count, _argb(color))

    def fillGradient(self, path, top, bottom, y0, y1):
        arr, count = self._path(path)
        n.lmb_painter_fill_gradient_path(self._h, arr, count, _argb(top), _argb(bottom), y0, y1)

    def stroke(self, path, width, color, roundCaps=True):
        arr, count = self._path(path)
        n.lmb_painter_stroke_path(self._h, arr, count, width, _argb(color), int(bool(roundCaps)))

    def fillRoundedRect(self, x, y, w, h, radius, color):
        n.lmb_painter_fill_rounded_rect(self._h, x, y, w, h, radius, _argb(color))

    def text(self, text, x, baseline, size, color) -> float:
        return n.lmb_painter_text(self._h, str(text).encode("utf-8"), x, baseline, size, _argb(color))

    @staticmethod
    def textWidth(text, size) -> float:
        return n.lmb_painter_text_width(str(text).encode("utf-8"), size)

    def strokeText(self, text, x, baseline, size, width, color):
        n.lmb_painter_stroke_text(self._h, str(text).encode("utf-8"), x, baseline, size, width, _argb(color))


class OverlaySpace(IntEnum):
    Image = 0   # image (document) coordinates
    Widget = 1  # widget coordinates


class OverlayAlign(IntEnum):
    Left = 0
    Center = 1
    Right = 2


def _ovInt(prop, kind=int):
    return property(lambda s: kind(n.lmb_overlay_get_int(s._h, prop)),
                    lambda s, v: n.lmb_overlay_set_int(s._h, prop, int(v)))


def _ovDouble(prop):
    return property(lambda s: n.lmb_overlay_get_double(s._h, prop),
                    lambda s, v: n.lmb_overlay_set_double(s._h, prop, float(v)))


def _ovColor(prop):
    return property(lambda s: Color._fromArgb(n.lmb_overlay_get_color(s._h, prop)),
                    lambda s, v: n.lmb_overlay_set_color(s._h, prop, _argb(v)))


class Overlay:
    """One item of box.overlays (lmb/overlays.h): a path, text or picture the core draws
    over the image every frame. Widths, dashes and text sizes are logical pixels."""

    visible = _ovInt(0, bool)
    z = _ovInt(1)
    space = _ovInt(2, OverlaySpace)
    antialiased = _ovInt(3, bool)
    textAlign = _ovInt(4, OverlayAlign)
    keepInView = _ovInt(5, bool)
    opacity = _ovDouble(0)
    strokeWidth = _ovDouble(1)
    dashLength = _ovDouble(2)
    dashOffset = _ovDouble(3)
    dashSpeed = _ovDouble(4)       # per second: marching ants
    textOffsetX = _ovDouble(5)
    textOffsetY = _ovDouble(6)
    textPadding = _ovDouble(7)
    blinkInterval = _ovDouble(8)   # seconds shown, as long hidden (a caret: 0.53); 0: steady
    strokeColor = _ovColor(0)      # paths: the line; texts: the text
    fillColor = _ovColor(1)        # paths: the inside; texts: the chip
    gapColor = _ovColor(2)         # between dashes

    def __init__(self, handle):
        self._h = handle

    def setPath(self, path):
        """A VectorPath, or [("M", x, y), ("L", x, y), ("Q", ...), ("C", ...), ("Z",)] like Painter."""
        arr, count = Painter._path(path)
        n.lmb_overlay_set_path(self._h, arr, count)

    def setRect(self, x, y, w, h):
        self.setPath(Painter.rect(x, y, w, h))

    def setPolyline(self, points, closed=False):
        path = [("M", *points[0])] + [("L", *p) for p in points[1:]] if points else []
        if closed and points:
            path.append(("Z",))
        self.setPath(path)

    def setText(self, text, x, y, size=12.0):
        n.lmb_overlay_set_text(self._h, str(text).encode("utf-8"), float(x), float(y), float(size))

    def setImage(self, data, width, height, x, y, w, h, stride=None):
        """A premultiplied BGRA picture (bytes) shown in the rectangle (x, y, w, h)."""
        n.lmb_overlay_set_image(self._h, bytes(data), int(width), int(height), int(stride or width * 4),
                                float(x), float(y), float(w), float(h))

    def clear(self):
        n.lmb_overlay_clear(self._h)

    def restartBlink(self):
        """A blinking overlay shown at once, from now on (new content does that too)."""
        n.lmb_overlay_restart_blink(self._h)


class Overlays:
    """`box.overlays`: add(), remove(overlay), clear(), len()."""

    def __init__(self, box):
        self._box = box
        self._items = []

    def add(self) -> Overlay:
        o = Overlay(n.lmb_overlays_add(self._box._h))
        self._items.append(o)
        return o

    def remove(self, overlay) -> bool:
        if overlay not in self._items:
            return False
        self._items.remove(overlay)
        ok = bool(n.lmb_overlays_remove(self._box._h, overlay._h))
        overlay._h = None
        return ok

    def clear(self):
        n.lmb_overlays_clear(self._box._h)
        for o in self._items:
            o._h = None
        self._items.clear()

    def __len__(self):
        return n.lmb_overlays_count(self._box._h)

    def __getitem__(self, index) -> Overlay:
        return self._items[index]


class CustomControlPanel:
    """A control panel of your own, drawn and driven by the core instead of the
    built-in one (IControlPanel, lmb/control_panel_view.h). Subclass it, override
    what you need and set it with box.controlPanel.setImplementation(panel).
    Coordinates are widget device pixels; actions should use the box API."""

    box = None  # set by attach()

    def attach(self, box): self.box = box
    def detach(self): self.box = None
    def available(self) -> bool: return False
    def shown(self) -> bool: return self.available()
    def area(self):  # (x, y, width, height) it covers while shown; the minimap goes above
        return (0.0, 0.0, 0.0, 0.0)
    def render(self, painter: Painter, width: int, height: int): pass
    def mousePress(self, x, y, button, modifiers) -> bool: return False
    def mouseMove(self, x, y, modifiers, panning) -> bool: return False
    def mouseRelease(self, x, y, button, modifiers) -> bool: return False
    def wheel(self, x, y, delta, modifiers) -> bool: return False
    def mouseLeave(self): pass
    def key(self, key, modifiers, apply) -> bool: return False
    def hasFocus(self) -> bool: return False
    def focusIn(self, reason): pass
    def focusOut(self): pass
    def update(self, now): pass
    def animating(self) -> bool: return False
    def timeChanged(self): pass
    def settingsChanged(self): pass


def _panelCallbacks(panel: CustomControlPanel):
    """The ctypes callback struct for a CustomControlPanel (kept alive by the caller)."""
    def guard(fn, default):
        def call(*args):
            try:
                r = fn(*args)
                return default if r is None else r
            except Exception:  # never let an exception cross the C boundary
                import traceback
                traceback.print_exc()
                return default
        return call

    def area(_u, x, y, w, h):
        ax, ay, aw, ah = panel.area()
        x[0], y[0], w[0], h[0] = float(ax), float(ay), float(aw), float(ah)

    def render(_u, data, width, height, stride):
        with Painter(data, width, height, stride) as painter:
            panel.render(painter, width, height)

    impl = {
        "available": lambda _u: int(bool(panel.available())),
        "shown": lambda _u: int(bool(panel.shown())),
        "area": area,
        "render": render,
        "mouse_press": lambda _u, x, y, b, m: int(bool(panel.mousePress(x, y, MouseButton(b), m))),
        "mouse_move": lambda _u, x, y, m, p: int(bool(panel.mouseMove(x, y, m, bool(p)))),
        "mouse_release": lambda _u, x, y, b, m: int(bool(panel.mouseRelease(x, y, MouseButton(b), m))),
        "wheel": lambda _u, x, y, d, m: int(bool(panel.wheel(x, y, d, m))),
        "mouse_leave": lambda _u: panel.mouseLeave(),
        "key": lambda _u, k, m, a: int(bool(panel.key(Key(k), m, bool(a)))),
        "has_focus": lambda _u: int(bool(panel.hasFocus())),
        "focus_in": lambda _u, r: panel.focusIn(FocusReason(r)),
        "focus_out": lambda _u: panel.focusOut(),
        "update": lambda _u, now: panel.update(now),
        "animating": lambda _u: int(bool(panel.animating())),
        "time_changed": lambda _u: panel.timeChanged(),
        "settings_changed": lambda _u: panel.settingsChanged(),
        "detach": lambda _u: panel.detach(),
    }
    cb = n.PanelCallbacks()
    keep = []
    for name, proto in n.PANEL_CALLBACKS:
        fn = proto(guard(impl[name], 0))
        keep.append(fn)
        setattr(cb, name, fn)
    return cb, keep


class ControlPanel:
    """`box.controlPanel`: playback of media layers (see lmb/control_panel.h).
    The adapter calls box.tick() from a timer while box.needsTick()."""

    currentTime = _PlaybackDouble("currentTime")   # seconds; setting it seeks
    volume = _PlaybackDouble("volume")             # 0 .. 100
    speed = _PlaybackDouble("speed")               # 0.1 .. 5.0
    duration = _PlaybackDouble("duration", readonly=True)
    muted = _PlaybackInt("muted", bool)
    repeat = _PlaybackInt("repeat", bool)
    autoPlay = _PlaybackInt("autoPlay", bool)
    timeRangesEnabled = _PlaybackInt("timeRangesEnabled", bool)
    selectedTimeRange = _PlaybackInt("selectedTimeRange")          # -1: none (doesn't seek)
    playSelectedTimeRangeOnly = _PlaybackInt("playSelectedTimeRangeOnly", bool)
    # the built-in panel (drawn by the core; fades out while playing when the mouse rests)
    enabled = _PlaybackInt("enabled", bool)
    opacity = _PlaybackDouble("opacity")               # 0 .. 1
    autoHide = _PlaybackInt("autoHide", bool)
    autoHideDelay = _PlaybackDouble("autoHideDelay")   # seconds
    hoverPreview = _PlaybackInt("hoverPreview", bool)  # frame preview over the timeline, default True
    hoverPreviewExact = _PlaybackInt("hoverPreviewExact", bool)  # exact frame instead of the keyframe before
    hoverPreviewWidth = _PlaybackDouble("hoverPreviewWidth")  # logical pixels, 48 .. 480
    # what the built-in controls offer (a disabled option's button is hidden; never restricts the API)
    allowSeek = _PlaybackInt("allowSeek", bool)
    allowFrameStep = _PlaybackInt("allowFrameStep", bool)
    allowSpeedChange = _PlaybackInt("allowSpeedChange", bool)
    allowVolumeChange = _PlaybackInt("allowVolumeChange", bool)
    allowRepeatChange = _PlaybackInt("allowRepeatChange", bool)
    allowTimeRangeEdit = _PlaybackInt("allowTimeRangeEdit", bool)
    # enhanced still frames while paused (also after frame steps): neighbor frames merged in, CPU, background
    stillEnhancement = _PlaybackInt("stillEnhancement", bool)          # default True
    stillEnhancementRadius = _PlaybackInt("stillEnhancementRadius")    # neighbor frames per side, 1 .. 8; 0: automatic (default)

    def __init__(self, box):
        self._box = box

    def _do(self, name):
        n.lmb_playback_do(self._box._h, n.PLAYBACK_ACTION[name])

    def play(self): self._do("play")
    def pause(self): self._do("pause")
    def togglePlay(self): self._do("togglePlay")
    def stop(self): self._do("stop")
    def nextFrame(self): self._do("nextFrame")
    def prevFrame(self): self._do("prevFrame")

    def hasAudio(self) -> bool:
        """A media layer has sound (otherwise the panel shows no mute/volume)."""
        return bool(n.lmb_playback_get_int(self._box._h, n.PLAYBACK_INT["hasAudio"]))

    def isShown(self) -> bool:
        """The panel in use is visible or fading in."""
        return bool(n.lmb_playback_get_int(self._box._h, n.PLAYBACK_INT["shown"]))

    def setImplementation(self, panel):
        """A CustomControlPanel instead of the built-in one (None: the built-in one again)."""
        if panel is None:
            n.lmb_control_panel_set_custom(self._box._h, None)
            self._box._customPanel = None
            return
        cb, keep = _panelCallbacks(panel)
        panel.attach(self._box)
        n.lmb_control_panel_set_custom(self._box._h, ctypes.byref(cb))
        self._box._customPanel = (panel, cb, keep)  # the callbacks must outlive their use

    def implementation(self):
        """The CustomControlPanel in use, None for the built-in one."""
        current = getattr(self._box, "_customPanel", None)
        return current[0] if current else None

    def isPlaying(self) -> bool:
        return bool(n.lmb_playback_get_int(self._box._h, n.PLAYBACK_INT["playing"]))

    def isStillEnhancing(self) -> bool:
        """An enhanced still is waiting or being made (onStillEnhancingChange)."""
        return bool(n.lmb_playback_get_int(self._box._h, n.PLAYBACK_INT["stillEnhancing"]))

    def addTimeRange(self, start=None, end=None) -> int:
        nan = float("nan")
        return n.lmb_playback_add_time_range(self._box._h, nan if start is None else float(start), nan if end is None else float(end))

    def removeTimeRange(self, index: int) -> bool:
        return bool(n.lmb_playback_remove_time_range(self._box._h, int(index)))

    def markTimeRangeStart(self) -> int:
        """A new range from the current time, selected; returns its index."""
        return n.lmb_playback_mark_time_range_start(self._box._h)

    def markTimeRangeEnd(self) -> int:
        """The selected range ends at the current time (else a new one up to here)."""
        return n.lmb_playback_mark_time_range_end(self._box._h)

    def selectNextTimeRange(self) -> bool:
        return bool(n.lmb_playback_select_next_time_range(self._box._h))

    def selectPrevTimeRange(self) -> bool:
        return bool(n.lmb_playback_select_prev_time_range(self._box._h))

    def removeSelectedTimeRange(self) -> bool:
        return bool(n.lmb_playback_remove_selected_time_range(self._box._h))

    def provideStill(self, id: int, image: "Image") -> bool:
        """The host's still for StillEnhanceEvent.id (any thread, later): replaces the shown frame."""
        return self._provide(id, image, 0)

    def provideStillInput(self, id: int, image: "Image") -> bool:
        """After cancelling onBeforeStillEnhance: the built-in enhancement runs on this picture."""
        return self._provide(id, image, 1)

    def _provide(self, id, image, inp) -> bool:
        data = bytes(memoryview(image.data).cast("B")) if not isinstance(image.data, bytes) else image.data
        if len(data) < image.width * image.height * 4:
            return False
        return n.lmb_playback_provide_still(self._box._h, int(id), data, image.width, image.height, image.width * 4, inp) == 1

    def clearTimeRanges(self):
        n.lmb_playback_clear_time_ranges(self._box._h)

    def timeRangeCount(self) -> int:
        return n.lmb_playback_time_range_count(self._box._h)

    def timeRange(self, index: int) -> TimeRange:
        s, e = ctypes.c_double(), ctypes.c_double()
        if n.lmb_playback_get_time_range(self._box._h, int(index), ctypes.byref(s), ctypes.byref(e)) != 0:
            raise IndexError("time range index out of range")
        return TimeRange(None if math.isnan(s.value) else s.value, None if math.isnan(e.value) else e.value)

    def setTimeRange(self, index: int, start=None, end=None):
        nan = float("nan")
        if n.lmb_playback_set_time_range(self._box._h, int(index), nan if start is None else float(start),
                                         nan if end is None else float(end)) != 0:
            raise IndexError("time range index out of range")


class _MarkersInt:
    def __init__(self, name, kind=int):
        self.pid = n.MARKERS_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_markers_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_markers_set_int(obj._box._h, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


class _MarkersDouble:
    def __init__(self, name):
        self.pid = n.MARKERS_DOUBLE[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_markers_get_double(obj._box._h, self.pid)

    def __set__(self, obj, value):
        n.lmb_markers_set_double(obj._box._h, self.pid, float(value))


class Marker:
    """`box.markers[i]`: a marker by index (image coordinates). Indexes shift when an
    earlier marker is removed, like a list."""

    def __init__(self, markers, index):
        self._markers, self._index = markers, index

    def _get(self):
        x, y = ctypes.c_double(), ctypes.c_double()
        if n.lmb_markers_get(self._markers._box._h, self._index, ctypes.byref(x), ctypes.byref(y)) != 0:
            raise IndexError("marker index out of range")
        return x.value, y.value

    def index(self) -> int:
        return self._index

    @property
    def x(self) -> float:
        return self._get()[0]

    @x.setter
    def x(self, value):
        self.moveTo(value, self._get()[1])

    @property
    def y(self) -> float:
        return self._get()[1]

    @y.setter
    def y(self, value):
        self.moveTo(self._get()[0], value)

    def moveTo(self, x, y) -> bool:
        """False when onBeforeMarkerMove canceled it."""
        self._get()  # IndexError if gone
        return n.lmb_markers_move(self._markers._box._h, self._index, float(x), float(y)) == 0

    def color(self) -> "Color":
        return Color._fromArgb(n.lmb_markers_color_of(self._markers._box._h, self._index))


class Markers:
    """`box.markers` (see lmb/markers.h). Disabled by default: then markers are neither
    drawn nor placed with the mouse; the functions work anyway."""

    enabled = _MarkersInt("enabled", bool)
    style = _MarkersInt("style", MarkerStyle)
    numbered = _MarkersInt("numbered", bool)
    colorMode = _MarkersInt("colorMode", MarkerColorMode)
    modifiers = _MarkersInt("modifiers", Modifiers)   # held to place/remove outside marker mode (default Ctrl)
    size = _MarkersDouble("size")                     # radius, logical pixels
    lineWidth = _MarkersDouble("lineWidth")

    def __init__(self, box):
        self._box = box

    @property
    def color(self) -> "Color":
        return Color._fromArgb(n.lmb_markers_get_color(self._box._h))

    @color.setter
    def color(self, value):
        n.lmb_markers_set_color(self._box._h, Color(*value)._argb())

    @property
    def colorSequence(self) -> list:
        count = n.lmb_markers_get_color_sequence(self._box._h, None, 0)
        buf = (ctypes.c_uint32 * max(count, 1))()
        n.lmb_markers_get_color_sequence(self._box._h, buf, count)
        return [Color._fromArgb(buf[k]) for k in range(count)]

    @colorSequence.setter
    def colorSequence(self, colors):
        colors = [Color(*c) for c in colors]
        buf = (ctypes.c_uint32 * max(len(colors), 1))(*[c._argb() for c in colors])
        n.lmb_markers_set_color_sequence(self._box._h, buf, len(colors))

    def enterMarkerMode(self): n.lmb_markers_enter_mode(self._box._h)
    def exitMarkerMode(self): n.lmb_markers_exit_mode(self._box._h)
    def markerModeActive(self) -> bool: return bool(n.lmb_markers_mode_active(self._box._h))

    def add(self, x, y) -> Optional[Marker]:
        """None when onBeforeMarkerAdd canceled it."""
        i = n.lmb_markers_add(self._box._h, float(x), float(y))
        return None if i < 0 else Marker(self, i)

    def remove(self, index: int) -> bool:
        if not 0 <= index < len(self):
            raise IndexError("marker index out of range")
        return n.lmb_markers_remove(self._box._h, int(index)) == 0

    def removeNear(self, x, y, maxDistance=math.inf) -> int:
        """Removes the nearest marker within maxDistance image pixels; its index or -1."""
        return n.lmb_markers_remove_near(self._box._h, float(x), float(y), float(maxDistance))

    def nearest(self, x, y, maxDistance=math.inf) -> int:
        return n.lmb_markers_nearest(self._box._h, float(x), float(y), float(maxDistance))

    def removeAll(self):
        n.lmb_markers_remove_all(self._box._h)

    def count(self) -> int:
        return n.lmb_markers_count(self._box._h)

    def isEmpty(self) -> bool:
        return self.count() == 0

    def __len__(self):
        return self.count()

    def __getitem__(self, index: int) -> Marker:
        if index < 0:
            index += len(self)
        if not 0 <= index < len(self):
            raise IndexError("marker index out of range")
        return Marker(self, index)

    def __iter__(self):
        return (Marker(self, k) for k in range(len(self)))


class MinimapCorner(IntEnum):
    TopLeft = 0
    TopRight = 1
    BottomLeft = 2
    BottomRight = 3


class _MinimapInt:
    def __init__(self, name, kind=int):
        self.pid = n.MINIMAP_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_minimap_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_minimap_set_int(obj._box._h, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


class _MinimapDouble:
    def __init__(self, name):
        self.pid = n.MINIMAP_DOUBLE[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_minimap_get_double(obj._box._h, self.pid)

    def __set__(self, obj, value):
        n.lmb_minimap_set_double(obj._box._h, self.pid, float(value))


class Minimap:
    """`box.minimap` (lmb/minimap.h): overview in a corner, click/drag to move the view."""

    visible = _MinimapInt("visible", bool)
    corner = _MinimapInt("corner", MinimapCorner)
    clickToJump = _MinimapInt("clickToJump", bool)
    zoomSlider = _MinimapInt("zoomSlider", bool)
    autoHide = _MinimapInt("autoHide", bool)     # hidden while the whole image is in view
    size = _MinimapDouble("size")                # longest side, logical pixels
    opacity = _MinimapDouble("opacity")

    def __init__(self, box):
        self._box = box

    def isShown(self) -> bool:
        return bool(n.lmb_minimap_get_int(self._box._h, n.MINIMAP_INT["shown"]))


class HotkeyAction(IntEnum):
    ZoomIn = 0
    ZoomOut = 1
    ZoomOriginal = 2
    ZoomFit = 3
    ZoomFill = 4
    PanUp = 5
    PanDown = 6
    PanLeft = 7
    PanRight = 8
    PlayPause = 9
    NextFrame = 10
    PrevFrame = 11
    SeekForward = 12
    SeekBackward = 13
    GoToBeginning = 14
    GoToEnd = 15
    VolumeUp = 16
    VolumeDown = 17
    Mute = 18
    ShowMinimap = 19
    HideMinimap = 20
    ToggleMinimap = 21
    ToggleFullscreen = 22
    ExitFullscreen = 23
    ToggleDocks = 24
    MarkTimeRangeStart = 25
    MarkTimeRangeEnd = 26
    PrevTimeRange = 27
    NextTimeRange = 28
    RemoveTimeRange = 29
    ToggleSelectedTimeRangeOnly = 30


class KeyCombo(NamedTuple):
    key: int
    modifiers: int = 0


def _combos(value):
    """None / a Key / a KeyCombo / (key, modifiers) / a list of those -> [KeyCombo]."""
    if value is None:
        return []
    if isinstance(value, KeyCombo):
        return [value]
    if isinstance(value, int):
        return [KeyCombo(value, 0)]
    if isinstance(value, tuple) and len(value) == 2 and all(isinstance(v, int) for v in value) and 0 <= value[1] < 16:
        return [KeyCombo(*value)]  # (key, modifiers): modifiers are < 16, keys are not
    out = []
    for v in value:
        out.extend(_combos(v))
    return out


class _HotkeyBinding:
    def __init__(self, action):
        self.action = int(action)

    def __get__(self, obj, owner=None):
        return self if obj is None else obj.shortcut(self.action)

    def __set__(self, obj, value):
        obj.setShortcut(self.action, value)


class _HotkeysInt:
    def __init__(self, name):
        self.pid = n.HOTKEYS_INT[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else bool(n.lmb_hotkeys_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        n.lmb_hotkeys_set_int(obj._box._h, self.pid, int(bool(value)))


class _HotkeysDouble:
    def __init__(self, name):
        self.pid = n.HOTKEYS_DOUBLE[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_hotkeys_get_double(obj._box._h, self.pid)

    def __set__(self, obj, value):
        n.lmb_hotkeys_set_double(obj._box._h, self.pid, float(value))


class Hotkeys:
    """`box.hotkeys` (lmb/hotkeys.h). Each action is a list of KeyCombo:

        box.hotkeys.zoomIn = KeyCombo(Key.Plus, Modifiers.Ctrl)
        box.hotkeys.toggleFullscreen = [Key.F, Key.F11]
        box.hotkeys.panUp = None   # unbound
    """

    enabled = _HotkeysInt("enabled")
    windowWide = _HotkeysInt("windowWide")   # the Qt widget also takes the keys of its window
    panStep = _HotkeysDouble("panStep")      # logical pixels
    seekStep = _HotkeysDouble("seekStep")    # seconds
    volumeStep = _HotkeysDouble("volumeStep")  # percent

    def __init__(self, box):
        self._box = box

    def shortcut(self, action) -> list:
        count = n.lmb_hotkeys_get(self._box._h, int(action), None, None, 0)
        keys, mods = (ctypes.c_int * max(count, 1))(), (ctypes.c_int * max(count, 1))()
        n.lmb_hotkeys_get(self._box._h, int(action), keys, mods, count)
        return [KeyCombo(Key(keys[k]) if keys[k] in Key._value2member_map_ else keys[k], Modifiers(mods[k])) for k in range(count)]

    def setShortcut(self, action, value):
        combos = _combos(value)
        keys = (ctypes.c_int * max(len(combos), 1))(*[int(c.key) for c in combos])
        mods = (ctypes.c_int * max(len(combos), 1))(*[int(c.modifiers) for c in combos])
        if n.lmb_hotkeys_set(self._box._h, int(action), keys, mods, len(combos)) != 0:
            raise ValueError(f"invalid hotkey action {action!r}")

    def resetToDefaults(self): n.lmb_hotkeys_reset(self._box._h)
    def clear(self): n.lmb_hotkeys_clear(self._box._h)

    def actionFor(self, key, modifiers=0):
        """The HotkeyAction for a key combination, or None."""
        a = n.lmb_hotkeys_action_for(self._box._h, int(key), int(modifiers))
        return None if a < 0 else HotkeyAction(a)

    def trigger(self, action) -> bool:
        return bool(n.lmb_hotkeys_trigger(self._box._h, int(action)))

    def conflicts(self) -> list:
        """[(KeyCombo, [HotkeyAction, ...])] for combinations bound to several actions."""
        out = []
        for k in range(n.lmb_hotkeys_conflict_count(self._box._h)):
            key, mods = ctypes.c_int(), ctypes.c_int()
            cnt = n.lmb_hotkeys_get_conflict(self._box._h, k, ctypes.byref(key), ctypes.byref(mods), None, 0)
            acts = (ctypes.c_int * max(cnt, 1))()
            n.lmb_hotkeys_get_conflict(self._box._h, k, ctypes.byref(key), ctypes.byref(mods), acts, cnt)
            out.append((KeyCombo(key.value, Modifiers(mods.value)), [HotkeyAction(acts[j]) for j in range(cnt)]))
        return out


for _a in HotkeyAction:
    setattr(Hotkeys, _a.name[0].lower() + _a.name[1:], _HotkeyBinding(_a))


class DockSide(IntEnum):
    Left = 0
    Top = 1
    Right = 2
    Bottom = 3


class DockMode(IntEnum):
    AutoReveal = 0   # shown while the cursor touches that edge or rests on the area (default)
    Pinned = 1       # always shown, the image area gets smaller
    Hidden = 2       # only through show() / toggle()


class DockRole(IntEnum):
    Tools = 0
    ControlPanel = 1  # follows the built-in panel's rules; the built-in panel steps back


def _rect(fn, *args):
    x, y, w, h = ctypes.c_double(), ctypes.c_double(), ctypes.c_double(), ctypes.c_double()
    fn(*args, ctypes.byref(x), ctypes.byref(y), ctypes.byref(w), ctypes.byref(h))
    return (x.value, y.value, w.value, h.value)


class _DockInt:
    def __init__(self, name, kind=int):
        self.pid = n.DOCK_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_dock_get_int(obj._box._h, obj._side, self.pid))

    def __set__(self, obj, value):
        if n.lmb_dock_set_int(obj._box._h, obj._side, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


class _DockDouble:
    def __init__(self, name):
        self.pid = n.DOCK_DOUBLE[name]

    def __get__(self, obj, owner=None):
        return self if obj is None else n.lmb_dock_get_double(obj._box._h, obj._side, self.pid)

    def __set__(self, obj, value):
        n.lmb_dock_set_double(obj._box._h, obj._side, self.pid, float(value))


class Dock:
    """One dock area (lmb/docks.h): the host's tool window at an edge of the box."""

    enabled = _DockInt("enabled", bool)    # the area has content (adapters set it)
    mode = _DockInt("mode", DockMode)
    role = _DockInt("role", DockRole)
    size = _DockDouble("size")             # logical pixels
    revealZone = _DockDouble("revealZone")
    hideDelay = _DockDouble("hideDelay")
    slideTime = _DockDouble("slideTime")

    def __init__(self, box, side):
        self._box, self._side = box, int(side)

    def side(self) -> DockSide: return DockSide(self._side)
    def show(self): n.lmb_dock_show(self._box._h, self._side)
    def hide(self): n.lmb_dock_hide(self._box._h, self._side)
    def toggle(self): n.lmb_dock_toggle(self._box._h, self._side)
    def isShown(self) -> bool: return bool(n.lmb_dock_get_int(self._box._h, self._side, n.DOCK_INT["shown"]))
    def progress(self) -> float: return n.lmb_dock_get_double(self._box._h, self._side, n.DOCK_DOUBLE["progress"])

    def geometry(self):
        """(x, y, width, height) in widget pixels where the content goes now (empty while hidden)."""
        return _rect(n.lmb_dock_geometry, self._box._h, self._side)


class PanLimit(IntEnum):
    """zoom.panLimit: how far the image may be moved out of the view."""
    None_ = 0   # anywhere (default)
    Visible = 1  # at least zoom.panLimitMargin pixels stay in view
    Contain = 2  # a larger image covers the view, a smaller one stays inside
    Center = 3   # like Contain, a smaller image centered


class DownscaleFilter(IntEnum):
    """zoom.downscaleFilter: below 100 % (not with Interpolation.Nearest)."""
    Mipmap = 0     # the mipmap level just above the factor, bilinear (default)
    Trilinear = 1  # the two levels around the factor blended (no jump while zooming)
    Lanczos = 2    # Lanczos-3 from the level above (the sharpest)


class ColorModel(IntEnum):
    Unknown = 0
    Rgb = 1
    Gray = 2
    Cmyk = 3
    Lab = 4
    Xyz = 5


def _bytes_getter(fn, handle):
    size = fn(handle, None, 0)
    if size <= 0:
        return b""
    buf = ctypes.create_string_buffer(size)
    fn(handle, buf, size)
    return buf.raw[:size]


class ColorProfile:
    """An ICC color profile (lmb/color_profile.h), held as its ICC data.
    ColorProfile(icc_bytes) raises ValueError for data that isn't a usable profile."""

    def __init__(self, icc: bytes):
        icc = bytes(icc)
        model, out = ctypes.c_int(0), ctypes.c_int(0)
        err = ctypes.create_string_buffer(256)
        if not n.lmb_color_profile_info(icc, len(icc), ctypes.byref(model), ctypes.byref(out), err, len(err)):
            raise ValueError(err.value.decode("utf-8", "replace") or "not an ICC profile")
        self._icc, self._model, self._output = icc, ColorModel(model.value), bool(out.value)

    @classmethod
    def builtin(cls, name: str) -> "ColorProfile":
        """"sRGB", "Display P3", "Adobe RGB", "ProPhoto RGB", "Rec. 2020", "Linear sRGB"."""
        size = n.lmb_color_profile_builtin(name.encode("utf-8"), None, 0)
        if size <= 0:
            raise ValueError(f"unknown built-in profile {name!r}")
        buf = ctypes.create_string_buffer(size)
        n.lmb_color_profile_builtin(name.encode("utf-8"), buf, size)
        return cls(buf.raw[:size])

    @classmethod
    def load(cls, path) -> "ColorProfile":
        with open(path, "rb") as f:
            return cls(f.read())

    @classmethod
    def srgb(cls): return cls.builtin("sRGB")
    @classmethod
    def displayP3(cls): return cls.builtin("Display P3")
    @classmethod
    def adobeRgb(cls): return cls.builtin("Adobe RGB")
    @classmethod
    def proPhotoRgb(cls): return cls.builtin("ProPhoto RGB")
    @classmethod
    def rec2020(cls): return cls.builtin("Rec. 2020")
    @classmethod
    def linearSrgb(cls): return cls.builtin("Linear sRGB")

    @property
    def iccData(self) -> bytes:
        return self._icc

    @property
    def description(self) -> str:
        size = n.lmb_color_profile_description(self._icc, len(self._icc), None, 0)
        buf = ctypes.create_string_buffer(max(1, size + 1))
        n.lmb_color_profile_description(self._icc, len(self._icc), buf, len(buf))
        return buf.value.decode("utf-8", "replace")

    @property
    def colorModel(self) -> ColorModel:
        return self._model

    def canBeOutput(self) -> bool:
        """Usable as a document or display profile (matrix/TRC RGB)."""
        return self._output

    def __eq__(self, other):
        return isinstance(other, ColorProfile) and other._icc == self._icc

    def __hash__(self):
        return hash(self._icc)

    def __repr__(self):
        return f"<ColorProfile {self.description!r}>"


def _profile_or_none(data: bytes):
    return ColorProfile(data) if data else None


def _icc_of(profile):
    return (None, 0) if profile is None else (profile.iccData, len(profile.iccData))


def convertColors(bgra, width: int, height: int, stride: int, source=None, destination=None) -> None:
    """Converts premultiplied BGRA pixels (a writable buffer) in place between two
    profiles (None: sRGB)."""
    buf = (ctypes.c_ubyte * (stride * height)).from_buffer(bgra)
    if not n.lmb_convert_colors(buf, width, height, stride, *_icc_of(source), *_icc_of(destination)):
        raise ValueError("convertColors: bad buffer or profile")


class Document:
    """`box.document` (lmb/document.h): the canvas the layers are shown and saved on.
    box.document.width = 500 fixes it; without one the first layer sets it."""

    def __init__(self, box):
        self._box = box

    def size(self):
        w, h = ctypes.c_int(0), ctypes.c_int(0)
        n.lmb_document_get_size(self._box._h, ctypes.byref(w), ctypes.byref(h))
        return (w.value, h.value)

    def _light(self):
        a, alt = ctypes.c_double(), ctypes.c_double()
        n.lmb_document_get_global_light(self._box._h, ctypes.byref(a), ctypes.byref(alt))
        return a.value, alt.value

    @property
    def globalLightAngle(self) -> float:
        """The layer styles' global light (degrees, default 120)."""
        return self._light()[0]

    @globalLightAngle.setter
    def globalLightAngle(self, value: float):
        n.lmb_document_set_global_light(self._box._h, float(value), self._light()[1])

    @property
    def globalLightAltitude(self) -> float:
        return self._light()[1]

    @globalLightAltitude.setter
    def globalLightAltitude(self, value: float):
        n.lmb_document_set_global_light(self._box._h, self._light()[0], float(value))

    @property
    def width(self) -> int:
        return self.size()[0]

    @width.setter
    def width(self, value: int):
        n.lmb_document_set_width(self._box._h, int(value))

    @property
    def height(self) -> int:
        return self.size()[1]

    @height.setter
    def height(self, value: int):
        n.lmb_document_set_height(self._box._h, int(value))

    def setSize(self, width: int, height: int):
        n.lmb_document_set_width(self._box._h, int(width))
        n.lmb_document_set_height(self._box._h, int(height))

    @property
    def colorProfile(self) -> ColorProfile:
        """The working space, default sRGB; None sets sRGB. ValueError for a
        profile that can't be one (only matrix/TRC RGB)."""
        return ColorProfile(_bytes_getter(n.lmb_document_get_color_profile, self._box._h))

    @colorProfile.setter
    def colorProfile(self, profile):
        if not n.lmb_document_set_color_profile(self._box._h, *_icc_of(profile)):
            raise ValueError("this profile can't be a working space (only matrix/TRC RGB profiles)")

    def isDefined(self) -> bool:
        return self.size() != (0, 0)

    def isAutomatic(self) -> bool:
        return bool(n.lmb_document_is_automatic(self._box._h))

    def reset(self):
        n.lmb_document_reset(self._box._h)

    def turn(self, quarterTurns: int):
        """The whole picture (document, layers, markers) turned clockwise."""
        n.lmb_document_turn(self._box._h, int(quarterTurns))

    def revision(self) -> int:
        """Saves of this document's .lmb file (0: never saved)."""
        return n.lmb_document_revision(self._box._h)

    def save(self, path, layerImages: bool = True, preview: bool = True, pngCompression: int = 0):
        """Saves the work as a .lmb file. Raises OSError on failure."""
        err = ctypes.create_string_buffer(1024)
        if n.lmb_document_save(self._box._h, str(path).encode("utf-8"), int(bool(layerImages)), int(bool(preview)),
                               int(pngCompression), err, len(err)) != 0:
            raise OSError(err.value.decode("utf-8", "replace"))

    def load(self, path):
        """Opens a .lmb file; returns the warnings (missing sources shown from their saved pictures).
        Raises OSError when the file can't be read."""
        err = ctypes.create_string_buffer(1024)
        warn = ctypes.create_string_buffer(65536)
        rc = n.lmb_document_load(self._box._h, str(path).encode("utf-8"), err, len(err), warn, len(warn))
        if rc != 0:
            raise OSError(err.value.decode("utf-8", "replace"))
        text = warn.value.decode("utf-8", "replace")
        return [w for w in text.split("\n") if w]

    def loadDescription(self, description, baseDirectory="") -> "List[str]":
        """Builds the box from a description (the .lmb manifest's JSON without pictures; a str
        or a dict): "layers" replaces the layers, "document" the document, other settings change
        only when they are there. Sources are relative to `baseDirectory` ("" = the current
        directory) or absolute. Returns the warnings (missing sources); raises ValueError for
        JSON that is no description."""
        if not isinstance(description, str):
            description = json.dumps(description)
        err = ctypes.create_string_buffer(1024)
        warn = ctypes.create_string_buffer(65536)
        rc = n.lmb_document_load_description(self._box._h, description.encode("utf-8"), str(baseDirectory).encode("utf-8"),
                                             err, len(err), warn, len(warn))
        if rc != 0:
            raise ValueError(err.value.decode("utf-8", "replace"))
        text = warn.value.decode("utf-8", "replace")
        return [w for w in text.split("\n") if w]

    def description(self, baseDirectory="") -> str:
        """The box as a description (JSON text; sources relative to `baseDirectory` where possible)."""
        base = str(baseDirectory).encode("utf-8")
        size = n.lmb_document_description(self._box._h, base, None, 0)
        buf = ctypes.create_string_buffer(size + 1)
        n.lmb_document_description(self._box._h, base, buf, size + 1)
        return buf.value.decode("utf-8", "replace")

    @property
    def channels(self) -> int:
        return n.lmb_document_get_channels(self._box._h)

    @channels.setter
    def channels(self, value: int):
        n.lmb_document_set_channels(self._box._h, int(value))

    @property
    def name(self) -> str:
        return n.get_string(n.lmb_document_get_name, self._box._h)

    @name.setter
    def name(self, value: str):
        n.lmb_document_set_name(self._box._h, str(value).encode("utf-8"))


class Docks:
    """`box.docks`: left, top, right, bottom."""

    def __init__(self, box):
        self._box = box
        self.left, self.top, self.right, self.bottom = (Dock(box, s) for s in DockSide)

    def __getitem__(self, side) -> Dock:
        return (self.left, self.top, self.right, self.bottom)[int(side)]

    def hideAll(self): n.lmb_docks_hide_all(self._box._h)

    @property
    def allHidden(self) -> bool:
        """Every area out of the way, the pinned ones too (Photoshop's Tab)."""
        return bool(n.lmb_docks_get_all_hidden(self._box._h))

    @allHidden.setter
    def allHidden(self, value: bool):
        n.lmb_docks_set_all_hidden(self._box._h, int(bool(value)))

    def toggleAll(self): n.lmb_docks_toggle_all(self._box._h)

    def freeArea(self):
        """(x, y, width, height): the part not covered by pinned areas."""
        return _rect(n.lmb_docks_free_area, self._box._h)


class SyncMode(IntEnum):
    Relative = 0   # image-size independent (fractions of the image, zoom relative to "fit")
    Absolute = 1   # image pixels and zoom factor as they are


class _SyncInt:
    def __init__(self, name, kind=int):
        self.pid = n.SYNC_INT[name]
        self.kind = kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_sync_get_int(obj._box._h, self.pid))

    def __set__(self, obj, value):
        if n.lmb_sync_set_int(obj._box._h, self.pid, int(value)) != 0:
            raise ValueError(f"invalid value {value!r}")


class Sync:
    """`box.sync`: what this box shares with the boxes it is synced with (lmb/sync.h)."""

    zoom = _SyncInt("zoom", bool)
    pan = _SyncInt("pan", bool)
    markers = _SyncInt("markers", bool)
    mode = _SyncInt("mode", SyncMode)   # how this box follows the others

    def __init__(self, box):
        self._box = box


_boxes = weakref.WeakValueDictionary()  # native handle -> LoupeMediaBox (syncedBoxes)


class Zoom:
    """`box.zoom`: zoom and pan settings and actions (see lmb/zoom.h)."""

    factor = _ZoomDouble("factor")
    offsetX = _ZoomDouble("offsetX")
    offsetY = _ZoomDouble("offsetY")
    minFactor = _ZoomDouble("minFactor")
    maxFactor = _ZoomDouble("maxFactor")
    step = _ZoomDouble("step")
    panLimit = _ZoomInt("panLimit", PanLimit)          # PanLimit, default None (anywhere)
    panLimitMargin = _ZoomDouble("panLimitMargin")  # PanLimit.Visible: device pixels kept in view
    zoomLocked = _ZoomInt("zoomLocked", bool)
    panLocked = _ZoomInt("panLocked", bool)
    panAxis = _ZoomInt("panAxis", PanAxis)
    wheelModifiers = _ZoomInt("wheelModifiers", Modifiers)
    panModifiers = _ZoomInt("panModifiers", Modifiers)
    panButton = _ZoomInt("panButton", MouseButton)
    interpolation = _ZoomInt("interpolation", Interpolation)
    fitOnLoad = _ZoomInt("fitOnLoad", bool)
    autoFit = _ZoomInt("autoFit", bool)
    downscaleFilter = _ZoomInt("downscaleFilter", DownscaleFilter)  # DownscaleFilter (below 100 %), default Mipmap
    enhancedUpscaling = _ZoomInt("enhancedUpscaling", bool)  # Auto above 100 %: smooth instead of pixels (default True)

    def __init__(self, box):
        self._box = box

    def zoomIn(self): n.lmb_zoom_do(self._box._h, n.ZOOM_ACTION["zoomIn"])
    def zoomOut(self): n.lmb_zoom_do(self._box._h, n.ZOOM_ACTION["zoomOut"])
    def zoomOriginal(self): n.lmb_zoom_do(self._box._h, n.ZOOM_ACTION["zoomOriginal"])
    def zoomFit(self): n.lmb_zoom_do(self._box._h, n.ZOOM_ACTION["zoomFit"])
    def zoomFill(self): n.lmb_zoom_do(self._box._h, n.ZOOM_ACTION["zoomFill"])
    def zoomTo(self, factor): n.lmb_zoom_zoom_to(self._box._h, float(factor))
    def zoomAt(self, x, y, factor): n.lmb_zoom_zoom_at(self._box._h, float(x), float(y), float(factor))
    def panBy(self, dx, dy): n.lmb_zoom_pan_by(self._box._h, float(dx), float(dy))
    def centerOn(self, imageX, imageY): n.lmb_zoom_center_on(self._box._h, float(imageX), float(imageY))

    def enterZoomMode(self): n.lmb_zoom_set_int(self._box._h, n.ZOOM_INT["zoomMode"], 1)
    def exitZoomMode(self): n.lmb_zoom_set_int(self._box._h, n.ZOOM_INT["zoomMode"], 0)
    def zoomModeActive(self) -> bool: return bool(n.lmb_zoom_get_int(self._box._h, n.ZOOM_INT["zoomMode"]))
    def enterPanMode(self): n.lmb_zoom_set_int(self._box._h, n.ZOOM_INT["panMode"], 1)
    def exitPanMode(self): n.lmb_zoom_set_int(self._box._h, n.ZOOM_INT["panMode"], 0)
    def panModeActive(self) -> bool: return bool(n.lmb_zoom_get_int(self._box._h, n.ZOOM_INT["panMode"]))

    def widgetToImage(self, x, y):
        ix, iy = ctypes.c_double(), ctypes.c_double()
        n.lmb_zoom_widget_to_image(self._box._h, float(x), float(y), ctypes.byref(ix), ctypes.byref(iy))
        return ix.value, iy.value

    def imageToWidget(self, x, y):
        wx, wy = ctypes.c_double(), ctypes.c_double()
        n.lmb_zoom_image_to_widget(self._box._h, float(x), float(y), ctypes.byref(wx), ctypes.byref(wy))
        return wx.value, wy.value

    def visibleImageRect(self):
        v = [ctypes.c_double() for _ in range(4)]
        n.lmb_zoom_visible_image_rect(self._box._h, *(ctypes.byref(x) for x in v))
        return tuple(x.value for x in v)


# --------------------------------------------------------------------------- layers

class _Adjust:
    def __init__(self, name, kind=float):
        self.pid, self.kind = n.ADJUST[name], kind

    def __get__(self, obj, owner=None):
        return self if obj is None else self.kind(n.lmb_layer_get_adjustment(obj._layer._h(), self.pid))

    def __set__(self, obj, value):
        n.lmb_layer_set_adjustment(obj._layer._h(), self.pid, float(value))


class _TransformValue:
    def __init__(self, prop, kind=float):
        self._prop, self._kind = prop, kind

    def __get__(self, obj, owner=None):
        if obj is None:
            return self
        v = n.lmb_layer_get_transform(obj._layer._h(), self._prop)
        return bool(v) if self._kind is bool else v

    def __set__(self, obj, value):
        n.lmb_layer_set_transform(obj._layer._h(), self._prop, float(bool(value)) if self._kind is bool else float(value))


class Transform:
    """`layer.transform` (lmb/transform.h): position, scale, free rotation and
    mirroring on the document; the layer keeps all its pixels."""

    x = _TransformValue(0)
    y = _TransformValue(1)
    scaleX = _TransformValue(2)
    scaleY = _TransformValue(3)
    angle = _TransformValue(4)           # degrees clockwise around the layer's center
    flipHorizontal = _TransformValue(5, bool)
    flipVertical = _TransformValue(6, bool)

    def __init__(self, layer):
        self._layer = layer

    def reset(self):
        n.lmb_layer_reset_transform(self._layer._h())

    def isIdentity(self) -> bool:
        return (self.x, self.y, self.scaleX, self.scaleY, self.angle, self.flipHorizontal, self.flipVertical) == \
            (0.0, 0.0, 1.0, 1.0, 0.0, False, False)

    def _map(self, to_doc, x, y):
        cx, cy = ctypes.c_double(x), ctypes.c_double(y)
        n.lmb_layer_map_transform(self._layer._h(), int(to_doc), ctypes.byref(cx), ctypes.byref(cy))
        return (cx.value, cy.value)

    def mapToDocument(self, x, y):
        return self._map(True, x, y)

    def mapFromDocument(self, x, y):
        return self._map(False, x, y)

    def bounds(self):
        """(x, y, width, height) of the layer's corners in the document."""
        v = [ctypes.c_double() for _ in range(4)]
        n.lmb_layer_transform_bounds(self._layer._h(), *[ctypes.byref(c) for c in v])
        return tuple(c.value for c in v)


class Adjustments:
    """`layer.adjustments` (lmb/adjustments.h): non-destructive brightness,
    contrast, gamma, saturation, hue and threshold; layer pixels stay as they are."""

    enabled = _Adjust("enabled", bool)       # False shows the unadjusted image
    brightness = _Adjust("brightness")       # -1 .. 1, default 0
    contrast = _Adjust("contrast")           # 0 .. 4, default 1
    gamma = _Adjust("gamma")                 # 0.1 .. 10, default 1 (> 1 brightens)
    saturation = _Adjust("saturation")       # 0 .. 4, default 1
    hue = _Adjust("hue")                     # degrees, -180 < hue <= 180
    threshold = _Adjust("threshold", bool)   # black/white by luma
    thresholdLevel = _Adjust("thresholdLevel")  # 0 .. 1, default 0.5
    sharpen = _Adjust("sharpen")             # 0 .. 5, default 0 (off)
    sharpenRadius = _Adjust("sharpenRadius") # sigma in image pixels, 0.3 .. 10, default 1
    grainVariance = _Adjust("grainVariance") # 0 .. 1000 (8-bit levels squared), default 0 (off)
    deblock = _Adjust("deblock")             # 0 .. 1: smooth 8x8 compression block edges, default 0 (off)
    dering = _Adjust("dering")               # 0 .. 1: ripples next to hard edges, default 0 (off)
    deband = _Adjust("deband")               # 0 .. 1: steps in smooth gradients, default 0 (off)
    denoiseLumaSpatial = _Adjust("denoiseLumaSpatial")        # 0 .. 254 each, default 0 (off)
    denoiseLumaTemporal = _Adjust("denoiseLumaTemporal")      # temporal: playing video only
    denoiseChromaSpatial = _Adjust("denoiseChromaSpatial")
    denoiseChromaTemporal = _Adjust("denoiseChromaTemporal")
    antiFlicker = _Adjust("antiFlicker")     # 0 .. 100 frames of smoothing, default 0 (off)
    shadows = _Adjust("shadows")             # 0 .. 1: lift dark areas (local tone), default 0 (off)
    highlights = _Adjust("highlights")       # 0 .. 1: hold back bright areas, default 0 (off)
    shadowRadius = _Adjust("shadowRadius")   # image pixels, 0 = automatic (2 % of the image)
    deblur = _Adjust("deblur")               # 0 .. 1: only the enhanced still of a paused video
    deblurRadius = _Adjust("deblurRadius")   # sigma 0.3 .. 10, default 1.5
    motionDeblur = _Adjust("motionDeblur")   # 0 .. 1: along the motion measured from neighbor frames
    motionDeblurShutter = _Adjust("motionDeblurShutter")  # 0.05 .. 1, default 0.5
    repairBlocks = _Adjust("repairBlocks", bool)  # enhanced still: blocks broken by transmission errors

    def __init__(self, layer):
        self._layer = layer

    def reset(self):
        n.lmb_layer_reset_adjustments(self._layer._h())

    def isActive(self) -> bool:
        return bool(n.lmb_layer_adjustments_active(self._layer._h()))


class Rotation(IntEnum):
    """layer.rotation: clockwise."""
    None_ = 0
    Rotate90 = 1
    Rotate180 = 2
    Rotate270 = 3


class Layer:
    """One layer. The object becomes invalid once the layer is removed."""

    def __init__(self, box, handle):
        self._box = box
        self._handle = handle
        self.adjustments = Adjustments(self)
        self.transform = Transform(self)

    def _h(self):
        if self._handle is None:
            raise RuntimeError("the layer has been removed")
        return self._handle

    @property
    def valid(self) -> bool:
        return self._handle is not None

    @property
    def name(self) -> str:
        return n.get_string(n.lmb_layer_get_name, self._h())

    @name.setter
    def name(self, value: str):
        n.lmb_layer_set_name(self._h(), str(value).encode("utf-8"))

    @property
    def visible(self) -> bool:
        return bool(n.lmb_layer_get_visible(self._h()))

    @visible.setter
    def visible(self, value: bool):
        n.lmb_layer_set_visible(self._h(), 1 if value else 0)

    @property
    def opacity(self) -> float:
        return n.lmb_layer_get_opacity(self._h())

    @opacity.setter
    def opacity(self, value: float):
        n.lmb_layer_set_opacity(self._h(), float(value))

    @property
    def blendMode(self) -> BlendMode:
        return BlendMode(n.lmb_layer_get_blend_mode(self._h()))

    @blendMode.setter
    def blendMode(self, value):
        if n.lmb_layer_set_blend_mode(self._h(), int(value)) != 0:
            raise ValueError(f"invalid blend mode {value!r}")

    @property
    def blendScope(self) -> BlendScope:
        return BlendScope(n.lmb_layer_get_blend_scope(self._h()))

    @blendScope.setter
    def blendScope(self, value):
        if n.lmb_layer_set_blend_scope(self._h(), int(value)) != 0:
            raise ValueError(f"invalid blend scope {value!r}")

    # ---- tags ----
    @property
    def tags(self):
        out = []
        for k in range(n.lmb_layer_tag_count(self._h())):
            size = n.lmb_layer_get_tag(self._h(), k, None, 0)
            buf = ctypes.create_string_buffer(size + 1)
            n.lmb_layer_get_tag(self._h(), k, buf, size + 1)
            out.append(buf.value.decode("utf-8", "replace"))
        return out

    def hasTag(self, tag: str) -> bool:
        return bool(n.lmb_layer_has_tag(self._h(), tag.encode("utf-8")))

    def addTag(self, tag: str) -> bool:
        return bool(n.lmb_layer_add_tag(self._h(), tag.encode("utf-8")))

    def removeTag(self, tag: str) -> bool:
        return bool(n.lmb_layer_remove_tag(self._h(), tag.encode("utf-8")))

    def save(self, path, withAdjustments: bool = True):
        """Saves this layer or group composed at 100 % (format from the extension). Raises OSError.
        withAdjustments=False leaves out layer.adjustments (the rotation stays)."""
        err = ctypes.create_string_buffer(512)
        if n.lmb_layer_save_ex(self._h(), str(path).encode("utf-8"), int(bool(withAdjustments)), err, len(err)) != 0:
            raise OSError(err.value.decode("utf-8", "replace"))

    # ---- masks ----
    maskEnabled = property(lambda self: bool(n.lmb_layer_get_mask_enabled(self._h())),
                           lambda self, v: n.lmb_layer_set_mask_enabled(self._h(), 1 if v else 0))
    maskInverted = property(lambda self: bool(n.lmb_layer_get_mask_inverted(self._h())),
                            lambda self, v: n.lmb_layer_set_mask_inverted(self._h(), 1 if v else 0))

    def setMask(self, width: int, height: int, data, stride: Optional[int] = None) -> bool:
        """Pixel mask from BGRA8 premultiplied data (brightness x alpha = visibility)."""
        stride = stride or width * 4
        buf = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
        return bool(n.lmb_layer_set_mask(self._h(), buf, width, height, stride))

    def setMaskGray(self, width: int, height: int, gray) -> bool:
        """Pixel mask from one byte per pixel (0 hidden .. 255 visible)."""
        return self.setMask(width, height, bytes(b for v in gray for b in (v, v, v, 255)))

    def clearMask(self):
        n.lmb_layer_clear_mask(self._h())

    def hasMask(self) -> bool:
        return bool(n.lmb_layer_has_mask(self._h()))

    def setVectorMask(self, path: VectorPath, fillRule: FillRule = FillRule.NonZero) -> bool:
        cmds = (ctypes.c_int * len(path.commands))(*path.commands)
        coords = (ctypes.c_double * len(path.coords))(*path.coords)
        return bool(n.lmb_layer_set_vector_mask(self._h(), cmds, len(path.commands), coords, len(path.coords), int(fillRule)))

    def clearVectorMask(self):
        n.lmb_layer_clear_vector_mask(self._h())

    def hasVectorMask(self) -> bool:
        return bool(n.lmb_layer_has_vector_mask(self._h()))

    # ---- tree ----
    def isGroup(self) -> bool:
        return bool(n.lmb_layer_is_group(self._h()))

    # ---- media (animated images; later video/audio) ----
    # ---- pixel access for editing hosts ----
    def lockPixels(self) -> Optional[PixelLock]:
        """The layer's pixels to write into (image layers only, not editLocked), else None."""
        return self._lock(False)

    def lockMaskPixels(self) -> Optional[PixelLock]:
        """The pixel mask (gray: B = G = R = value) to write into, else None."""
        return self._lock(True)

    def _lock(self, mask):
        data, w, h, s = n._PU8(), ctypes.c_int(), ctypes.c_int(), ctypes.c_int()
        fn = n.lmb_layer_lock_mask_pixels if mask else n.lmb_layer_lock_pixels
        if fn(self._h(), ctypes.byref(data), ctypes.byref(w), ctypes.byref(h), ctypes.byref(s)) != 0:
            return None
        return PixelLock(self, mask, data, w.value, h.value, s.value)

    @property
    def editLocked(self) -> bool:
        return bool(n.lmb_layer_get_edit_locked(self._h()))

    @editLocked.setter
    def editLocked(self, value: bool):
        n.lmb_layer_set_edit_locked(self._h(), int(bool(value)))

    def pixelsModified(self) -> bool:
        return bool(n.lmb_layer_pixels_modified(self._h()))

    @property
    def colorProfile(self):
        """The profile of the layer's pixels (after load: the file's), None: none (sRGB)."""
        return _profile_or_none(_bytes_getter(n.lmb_layer_get_color_profile, self._h()))

    @colorProfile.setter
    def colorProfile(self, profile):
        n.lmb_layer_set_color_profile(self._h(), *_icc_of(profile))

    @property
    def colorManaged(self) -> bool:
        """False: the pixels are taken as they are (no conversion). Default True."""
        return bool(n.lmb_layer_get_color_managed(self._h()))

    @colorManaged.setter
    def colorManaged(self, value: bool):
        n.lmb_layer_set_color_managed(self._h(), int(bool(value)))

    def copyRegion(self, x, y, w, h, mask=False) -> Optional["Image"]:
        """An undo snapshot: the BGRA pixels of (x, y, w, h), clamped to the image; None when empty."""
        cw, ch = ctypes.c_int(w), ctypes.c_int(h)
        if n.lmb_layer_copy_region(self._h(), int(mask), x, y, ctypes.byref(cw), ctypes.byref(ch), None, 0) != 0:
            return None
        buf = (ctypes.c_ubyte * (cw.value * ch.value * 4))()
        cw2, ch2 = ctypes.c_int(cw.value), ctypes.c_int(ch.value)
        cx, cy = max(0, x), max(0, y)  # (the clamped corner)
        n.lmb_layer_copy_region(self._h(), int(mask), cx, cy, ctypes.byref(cw2), ctypes.byref(ch2), buf, cw.value * 4)
        return Image(cw.value, ch.value, bytes(buf))

    def pasteRegion(self, image, x, y, mask=False) -> bool:
        """Puts a snapshot (an Image from copyRegion) back at (x, y), like an edit."""
        return n.lmb_layer_paste_region(self._h(), int(mask), bytes(image.data), image.width, image.height, image.width * 4,
                                        int(x), int(y)) == 0

    # ---- layer style ----
    def style(self) -> "LayerStyle":
        """Photoshop's layer effects of this layer (a copy: change it and give it to setStyle)."""
        data = json.loads(n.get_string(n.lmb_layer_get_style_json, self._h()))
        h = self._h()

        def patterns(node):
            for k, v in node.items():
                if isinstance(v, dict):
                    patterns(v)
                elif isinstance(v, list) and k.startswith("more"):
                    for item in v:
                        patterns(item)
                elif k == "pattern" and isinstance(v, int):
                    w, ht = ctypes.c_int(), ctypes.c_int()
                    if n.lmb_layer_get_style_pattern(h, v, None, 0, ctypes.byref(w), ctypes.byref(ht)):
                        buf = ctypes.create_string_buffer(w.value * ht.value * 4)
                        n.lmb_layer_get_style_pattern(h, v, buf, w.value * 4, ctypes.byref(w), ctypes.byref(ht))
                        node[k] = Image(w.value, ht.value, buf.raw)
                    else:
                        node[k] = None
        patterns(data)
        return LayerStyle(data)

    def setStyle(self, style: "LayerStyle") -> None:
        data = copy.deepcopy(style._d)
        images = []

        def patterns(node):
            for k, v in node.items():
                if isinstance(v, dict):
                    patterns(v)
                elif isinstance(v, list) and k.startswith("more"):
                    for item in v:
                        patterns(item)
                elif k == "pattern" and isinstance(v, Image):
                    node[k] = len(images)
                    images.append(v)
        patterns(data)
        arr = (n.StylePatternC * max(1, len(images)))()
        keep = []
        for i, img in enumerate(images):
            raw = bytes(img.data)
            keep.append(raw)
            arr[i] = n.StylePatternC(raw, img.width, img.height, img.width * 4)
        err = ctypes.create_string_buffer(256)
        if not n.lmb_layer_set_style_json(self._h(), json.dumps(data).encode("utf-8"), arr, len(images), err, 256):
            raise ValueError("setStyle: " + (err.value.decode("utf-8", "replace") or "invalid style"))

    # ---- text layers ----
    def setText(self, settings: TextSettings) -> None:
        """Makes it a text layer (laid out and drawn by the library, sharp at any zoom); again to change it."""
        c = n.TextSettingsC()
        c.text = settings.text.encode("utf-8")
        c.font_family = settings.fontFamily.encode("utf-8")
        c.size, c.weight = float(settings.size), int(settings.weight)
        c.italic, c.underline = int(bool(settings.italic)), int(bool(settings.underline))
        c.color, c.align = Color(*settings.color)._argb(), int(settings.align)
        c.line_height, c.letter_spacing, c.box_width = float(settings.lineHeight), float(settings.letterSpacing), float(settings.boxWidth)
        c.stroke_color, c.stroke_width = Color(*settings.strokeColor)._argb(), float(settings.strokeWidth)
        if not n.lmb_layer_set_text(self._h(), ctypes.byref(c)):
            raise ValueError("setText: a group has no image")

    def isText(self) -> bool:
        return bool(n.lmb_layer_is_text(self._h()))

    def textSettings(self) -> TextSettings:
        c = n.TextSettingsC()
        n.lmb_layer_get_text_settings(self._h(), ctypes.byref(c))
        return TextSettings(n.get_string(n.lmb_layer_get_text, self._h()), n.get_string(n.lmb_layer_get_text_font_family, self._h()),
                            c.size, c.weight, bool(c.italic), bool(c.underline), Color._fromArgb(c.color), TextAlign(c.align),
                            c.line_height, c.letter_spacing, c.box_width, Color._fromArgb(c.stroke_color), c.stroke_width)

    # The caret geometry (layer pixels as shown, (x, y, width, height)); indexes are code points
    # (= Python str indexes of the text).
    def textLength(self) -> int:
        return n.lmb_layer_text_length(self._h())

    def textCaret(self, index: int):
        x, y, w, h = ctypes.c_double(), ctypes.c_double(), ctypes.c_double(), ctypes.c_double()
        n.lmb_layer_text_caret(self._h(), int(index), ctypes.byref(x), ctypes.byref(y), ctypes.byref(w), ctypes.byref(h))
        return (x.value, y.value, w.value, h.value)

    def textIndexAt(self, x: float, y: float) -> int:
        return n.lmb_layer_text_index_at(self._h(), float(x), float(y))

    def textRangeRects(self, start: int, end: int) -> list:
        count = n.lmb_layer_text_range_rects(self._h(), int(start), int(end), None, 0)
        buf = (ctypes.c_double * max(1, 4 * count))()
        n.lmb_layer_text_range_rects(self._h(), int(start), int(end), buf, count)
        return [(buf[4 * k], buf[4 * k + 1], buf[4 * k + 2], buf[4 * k + 3]) for k in range(count)]

    def textLineStart(self, index: int) -> int:
        return n.lmb_layer_text_line_start(self._h(), int(index))

    def textLineEnd(self, index: int) -> int:
        return n.lmb_layer_text_line_end(self._h(), int(index))

    def isMedia(self) -> bool:
        return bool(n.lmb_layer_is_media(self._h()))

    def isStillEnhanced(self) -> bool:
        """The shown video frame is the enhanced still (controlPanel.stillEnhancement)."""
        return bool(n.lmb_layer_is_still_enhanced(self._h()))

    def isHardwareDecoded(self) -> bool:
        """The video is decoded on the GPU right now."""
        return bool(n.lmb_layer_is_hardware_decoded(self._h()))

    def mediaDuration(self) -> float:
        return n.lmb_layer_get_media_duration(self._h())

    @property
    def delay(self) -> float:
        """Seconds after the timeline start this media begins."""
        return n.lmb_layer_get_delay(self._h())

    @delay.setter
    def delay(self, value: float):
        n.lmb_layer_set_delay(self._h(), float(value))

    @property
    def rotation(self) -> Rotation:
        """Clockwise; size() is the turned size, the masks turn along (lmb/layer.h)."""
        return Rotation(n.lmb_layer_get_rotation(self._h()))

    @rotation.setter
    def rotation(self, value):
        n.lmb_layer_set_rotation(self._h(), int(value))

    @property
    def volume(self) -> float:
        """Audio volume of this media layer, 0 .. 100."""
        return n.lmb_layer_get_volume(self._h())

    @volume.setter
    def volume(self, value: float):
        n.lmb_layer_set_volume(self._h(), float(value))

    @property
    def children(self) -> "Layers":
        """The child layers of a group (raises TypeError for a normal layer)."""
        if not self.isGroup():
            raise TypeError("not a group")
        return Layers(self._box, self._handle)

    @property
    def parent(self) -> Optional["Layer"]:
        h = n.lmb_layer_parent(self._h())
        return self._box._layerFor(h) if h else None

    def path(self) -> str:
        return n.get_string(n.lmb_layer_get_path, self._h())

    def index(self) -> Optional[int]:
        i = n.lmb_layers_index_of(self._box._h, self._h())
        return None if i < 0 else i

    def moveTo(self, target: "Layers", index: int) -> bool:
        """Moves into `target` (box.layers or a group's children) at index (clamped)."""
        return n.lmb_layer_move_to(self._box._h, self._h(), target._group, int(index)) == 0

    def load(self, path) -> bool:
        return bool(n.lmb_layer_load(self._h(), str(path).encode("utf-8")))

    def loadPage(self, path, page: int) -> bool:
        """A page of a PDF/AI (Ghostscript) or multi-page TIFF; 0 is the first."""
        return bool(n.lmb_layer_load_page(self._h(), str(path).encode("utf-8"), int(page)))

    @property
    def page(self) -> int:
        """The page shown (0 for files without pages)."""
        return int(n.lmb_layer_page(self._h()))

    @staticmethod
    def pageCount(path) -> int:
        """How many pages the file has (1 for other images; 0: unreadable / a PDF without Ghostscript)."""
        return int(n.lmb_page_count(str(path).encode("utf-8")))

    def loadFromMemory(self, data: Union[bytes, bytearray, memoryview, BinaryIO, Any]) -> bool:
        """An image, video or audio file in memory: bytes-like (bytes, bytearray, memoryview, a numpy
        array, ...) or a binary file object, read from its position to the end (io.BytesIO: its
        buffer without a copy). A video goes to a temporary file the layer keeps."""
        if hasattr(data, "getbuffer") and hasattr(data, "seek"):  # io.BytesIO
            start = data.tell()
            with data.getbuffer() as whole:
                ok = self._loadBuffer(whole[start:])
            data.seek(0, 2)
            return ok
        if hasattr(data, "read"):
            data = data.read()
        return self._loadBuffer(data)

    def _loadBuffer(self, data: Any) -> bool:
        view = memoryview(data).cast("B")
        if view.readonly:  # (ctypes wants a writable buffer for from_buffer; bytes are passed as they are)
            if isinstance(data, bytes):
                return bool(n.lmb_layer_load_from_memory(self._h(), data, len(data)))
            data = view.tobytes()
            return bool(n.lmb_layer_load_from_memory(self._h(), data, len(data)))
        if len(view) == 0:
            return bool(n.lmb_layer_load_from_memory(self._h(), None, 0))
        buf = (ctypes.c_ubyte * len(view)).from_buffer(view)
        try:
            return bool(n.lmb_layer_load_from_memory(self._h(), ctypes.addressof(buf), len(view)))
        finally:
            del buf

    def setImage(self, width: int, height: int, data, stride: Optional[int] = None) -> bool:
        """data: BGRA8 premultiplied bytes (or any buffer)."""
        stride = stride or width * 4
        buf = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
        return bool(n.lmb_layer_set_image(self._h(), buf, width, height, stride))

    def clearImage(self):
        n.lmb_layer_clear_image(self._h())

    def size(self):
        return n.size_pair(n.lmb_layer_get_size, self._h())

    def image(self) -> Optional[Image]:
        """A copy of the decoded pixels (unturned; a video playing zoomed out: reduced)."""
        w, h = n.size_pair(n.lmb_layer_get_image_size, self._h())
        if w <= 0 or h <= 0:
            return None
        buf = (ctypes.c_ubyte * (w * h * 4))()
        n.lmb_layer_copy_image(self._h(), buf, w, h, w * 4)
        return Image(w, h, bytes(buf))

    def hasError(self) -> bool:
        return bool(n.lmb_layer_has_error(self._h()))

    def errorMessage(self) -> str:
        return n.get_string(n.lmb_layer_get_error, self._h())

    def __repr__(self):
        return f"<Layer {self.name!r} valid={self.valid}>" if self.valid else "<Layer removed>"


class Layers:
    """A layer stack: `box.layers` or a group's `children`. Index 0 is the bottom layer."""

    def __init__(self, box, group=None):
        self._box = box
        self._group = group  # group layer handle, None for box.layers

    def _insert(self, index, as_group, name=None):
        h = n.lmb_stack_insert(self._box._h, self._group, int(index), 1 if as_group else 0,
                               None if name is None else str(name).encode("utf-8"))
        if not h:
            raise IndexError("Layers.insert: index out of range")
        return self._box._layerFor(h)

    def add(self) -> Layer:
        return self._insert(self.count(), False)

    def insert(self, index: int) -> Layer:
        return self._insert(index, False)

    def addGroup(self, name: str = "") -> Layer:
        return self._insert(self.count(), True, name)

    def insertGroup(self, index: int, name: str = "") -> Layer:
        return self._insert(index, True, name)

    def addLayered(self, path, warnings: Optional[List[str]] = None) -> Layer:
        """A PSD's layer tree as a group on top (other files: an image layer). Raises OSError.
        `warnings` (a list) receives what was left out (adjustment layers, effects, ...)."""
        err = ctypes.create_string_buffer(512)
        notes = ctypes.create_string_buffer(8192)
        h = n.lmb_stack_add_layered(self._box._h, self._group, str(path).encode("utf-8"), err, len(err), notes, len(notes))
        if warnings is not None and notes.value:
            warnings.extend(notes.value.decode("utf-8", "replace").split("\n"))
        if not h:
            raise OSError(err.value.decode("utf-8", "replace"))
        layer = self._box._layerFor(h)
        assert layer is not None
        return layer

    def remove(self, index: int) -> bool:
        """Returns False when an onBeforeLayerRemove slot canceled."""
        r = n.lmb_stack_remove(self._box._h, self._group, int(index))
        if r < 0:
            raise IndexError("Layers.remove: index out of range")
        return r == 0

    def move(self, src: int, dst: int) -> bool:
        """Returns False when an onBeforeLayerReorder slot canceled."""
        r = n.lmb_stack_move(self._box._h, self._group, int(src), int(dst))
        if r < 0:
            raise IndexError("Layers.move: index out of range")
        return r == 0

    def moveUp(self, index: int) -> bool:
        """One step toward the top; False at the top or when canceled."""
        if not 0 <= index < self.count():
            raise IndexError("Layers.moveUp: index out of range")
        return index + 1 < self.count() and self.move(index, index + 1)

    def moveDown(self, index: int) -> bool:
        """One step toward the bottom; False at the bottom or when canceled."""
        if not 0 <= index < self.count():
            raise IndexError("Layers.moveDown: index out of range")
        return index > 0 and self.move(index, index - 1)

    def clear(self):
        for i in range(self.count() - 1, -1, -1):
            if i < self.count():
                self.remove(i)

    def count(self) -> int:
        return n.lmb_stack_count(self._box._h, self._group)

    def empty(self) -> bool:
        return self.count() == 0

    def indexOf(self, layer: Layer) -> Optional[int]:
        if not layer.valid or layer.parent is not self.owner():
            return None
        return layer.index()

    def owner(self) -> Optional[Layer]:
        return None if self._group is None else self._box._layerFor(self._group)

    def find(self, path: str) -> Optional[Layer]:
        """Finds a layer by path ("Group/Sub/Name") below this stack."""
        h = n.lmb_stack_find(self._box._h, self._group, str(path).encode("utf-8"))
        return self._box._layerFor(h) if h else None

    def findByTag(self, tag: str):
        """All layers below this stack with the tag, bottom to top."""
        total = n.lmb_stack_find_by_tag(self._box._h, self._group, tag.encode("utf-8"), None, 0)
        arr = (ctypes.c_void_p * max(total, 1))()
        n.lmb_stack_find_by_tag(self._box._h, self._group, tag.encode("utf-8"), arr, total)
        return [self._box._layerFor(arr[k]) for k in range(total)]

    def __len__(self):
        return self.count()

    def __getitem__(self, index: int) -> Layer:
        if index < 0:
            index += self.count()
        h = n.lmb_stack_at(self._box._h, self._group, int(index))
        if not h:
            raise IndexError("Layers: index out of range")
        return self._box._layerFor(h)

    def __iter__(self):
        for i in range(self.count()):
            yield self[i]


# --------------------------------------------------------------------------- box

class LoupeMediaBox:
    """The toolkit-neutral core. Adapters (like loupemediabox.qt) forward input
    and resize events and draw render() output."""

    backgroundColor = _BoxColor("backgroundColor")
    transparencyColor = _BoxColor("transparencyColor")
    checkerColor1 = _BoxColor("checkerColor1")
    checkerColor2 = _BoxColor("checkerColor2")
    transparencyBackground = _BoxInt("transparencyBackground", TransparencyBackground)
    checkerSize = _BoxInt("checkerSize")
    showMessages = _BoxInt("showMessages", bool)
    fullscreen = _BoxInt("fullscreen", bool)   # the adapter shows the box fullscreen
    allowFullscreen = _BoxInt("allowFullscreen", bool)  # the built-in controls offer fullscreen
    # monitor for fullscreen: -1 = the one the box is on, n = QGuiApplication.screens()[n]
    fullscreenScreen = _BoxInt("fullscreenScreen")
    # GPU video decoding, default Off (GPU memory); a change switches loaded videos too
    hardwareDecoding = _BoxInt("hardwareDecoding", HardwareDecoding)
    doubleClickAction = _BoxInt("doubleClickAction", DoubleClickAction)
    fullscreenHideCursor = _BoxInt("fullscreenHideCursor", bool)  # no cursor while it rests in fullscreen
    fullscreenMenuOnAlt = _BoxInt("fullscreenMenuOnAlt", bool)    # Alt alone -> onFullscreenMenuRequest
    partialRendering = _BoxInt("partialRendering", bool)          # after pixel edits only their part of the view (default True)

    def __init__(self):
        self._h = n.lmb_box_create()
        if not self._h:
            raise MemoryError("lmb_box_create failed")
        self._layers = {}  # handle -> Layer (one Python object per layer)
        self.zoom = Zoom(self)
        self.layers = Layers(self)
        self.controlPanel = ControlPanel(self)
        self.markers = Markers(self)
        self.sync = Sync(self)
        self.minimap = Minimap(self)
        self.hotkeys = Hotkeys(self)
        self.docks = Docks(self)
        self.document = Document(self)
        self.editing = Editing(self)
        self.overlays = Overlays(self)
        # every frame after the overlays (a Painter, widget device pixels); only while connected
        self.onDrawOverlay = Signal()
        self._drawCallback = n.DRAW_OVERLAY_CALLBACK(self._onDrawOverlay)
        n.lmb_box_set_draw_overlay_callback(self._h, self._drawCallback, None)
        self._customPanel = None
        _boxes[self._h] = self

        self.onUpdateRequest = Signal()
        self.onZoomChange = Signal()          # (factor)
        self.onPan = Signal()                 # (offsetX, offsetY)
        self.onCursorChange = Signal()        # (CursorShape)
        self.onMouseMove = Signal()           # (PointerInfo)
        self.onLayerAdd = Signal()            # (Layer)
        self.onLayerRemove = Signal()         # (Layer), right before removal
        self.onLayerReorder = Signal()        # (Layer)
        self.onLayerVisibilityChange = Signal()  # (Layer)
        self.onLayerStyleChange = Signal()    # (Layer): opacity or blend mode
        self.onLayerAdjustmentChange = Signal()  # (Layer): layer.adjustments changed
        self.onLayerRotationChange = Signal()    # (Layer): layer.rotation changed
        self.onLayerTransformChange = Signal()   # (Layer): layer.transform changed
        self.onLayerPixelsChange = Signal()      # (Layer, (x, y, w, h)): pixels unlocked after a change
        self.onEditPress = Signal()              # (EditEvent): editing.enabled, the edit button
        self.onEditMove = Signal()               # (EditEvent)
        self.onEditRelease = Signal()            # (EditEvent)
        self.onEditHover = Signal()              # (EditEvent): moving without the edit button
        self.onEditLeave = Signal()              # (): the pointer left the widget
        self.onDoubleClick = Signal()            # (EditEvent): any button
        self.onEditKey = Signal()                # (key, modifiers, autoRepeat): editing.textInput, a key went down
        self.onEditText = Signal()               # (str): editing.textInput, typed characters
        self.onFullscreenMenuRequest = Signal()  # (): Alt tapped in fullscreen (the adapters show the host's menu)
        self.onMediaLoaded = Signal()         # (Layer)
        self.onMediaError = Signal()          # (Layer, message)

        # cancelable: the last argument is a Cancelable, cancel() stops the action
        self.onBeforeZoomChange = Signal()    # (newFactor, cancel)
        self.onBeforePan = Signal()           # (newOffsetX, newOffsetY, cancel)
        self.onBeforeLayerRemove = Signal()   # (Layer, cancel)
        self.onBeforeLayerReorder = Signal()  # (Layer, targetIndex, cancel)
        self.onBeforeLayerVisibilityChange = Signal()  # (Layer, newVisible, cancel)
        self.onBeforeMediaLoad = Signal()     # (Layer, path, cancel)
        # playback (controlPanel), times in seconds
        self.onPlay = Signal()
        self.onPause = Signal()
        self.onTimeSkip = Signal()            # (from, to)
        self.onFrameSkip = Signal()           # (+1 / -1)
        self.onTimeUpdate = Signal()          # (time)
        self.onMediaEnd = Signal()
        self.onRepeat = Signal()
        self.onDurationChange = Signal()      # (duration)
        self.onVolumeChange = Signal()        # (volume)
        self.onMuteChange = Signal()          # (muted)
        self.onSpeedChange = Signal()         # (speed)
        self.onRepeatChange = Signal()        # (repeat)
        self.onTimeRangeEnter = Signal()      # (index)
        self.onTimeRangeLeave = Signal()      # (index)
        self.onTimeRangesChange = Signal()
        self.onTimeRangeSelect = Signal()  # (int): controlPanel.selectedTimeRange (-1: none)
        self.onTickRequest = Signal()         # start calling tick() from a timer
        self.onBeforePlay = Signal()          # (cancel)
        self.onBeforePause = Signal()         # (cancel)
        self.onBeforeTimeSkip = Signal()      # (from, to, cancel)
        self.onBeforeFrameSkip = Signal()     # (direction, cancel)
        self.onFullscreenChange = Signal()    # (fullscreen)
        self.onFullscreenScreenChange = Signal()  # (screen index, -1 = the box's)
        self.onBeforeFullscreenChange = Signal()  # (fullscreen, cancel)
        self.onControlPanelVisibilityChange = Signal()  # (shown)
        self.onMinimapVisibilityChange = Signal()  # (visible)
        self.onStillEnhanced = Signal()       # (Layer): its paused video frame is now the enhanced still
        self.onBeforeStillEnhance = Signal()  # (StillEnhanceEvent, cancel): leave steps out, or all (the host makes it)
        self.onStillEnhance = Signal()        # (StillEnhanceEvent): the frame and the built-in result (setResult)
        self.onStillEnhancingChange = Signal()  # (bool): enhanced stills are being made / done
        self.onDocumentSizeChange = Signal()    # (width, height): box.document's size (0, 0: none)
        self.onDockGeometryChange = Signal()  # (DockSide): move its content to docks[side].geometry()
        self.onDockVisibilityChange = Signal()  # (DockSide, shown)
        self.onBeforeDockShow = Signal()      # (DockSide, cancel)
        self.onHotkey = Signal()              # (HotkeyAction)
        self.onBeforeHotkey = Signal()        # (HotkeyAction, cancel)
        self.onMarkerAdd = Signal()           # (index)
        self.onMarkerRemove = Signal()        # (index), right before removal
        self.onMarkerMove = Signal()          # (index)
        self.onBeforeMarkerAdd = Signal()     # (imageX, imageY, cancel)
        self.onBeforeMarkerRemove = Signal()  # (index, cancel)
        self.onBeforeMarkerMove = Signal()    # (index, newX, newY, cancel)

        # The C callback holds only a weak reference, so the box can be collected.
        selfref = weakref.ref(self)

        def trampoline(_user, ev):
            box = selfref()
            if box is not None:
                try:
                    box._dispatch(ev.contents)
                except Exception:  # never let an exception unwind into C
                    import traceback
                    traceback.print_exc()

        self._callback = n.EVENT_CALLBACK(trampoline)
        n.lmb_box_set_event_callback(self._h, self._callback, None)
        self._finalizer = weakref.finalize(self, LoupeMediaBox._destroy, self._h, self._callback)

    @staticmethod
    def _destroy(handle, _callback):
        n.lmb_box_destroy(handle)  # _callback is kept alive until here

    # ---- minimap ----
    def showMinimap(self): self.minimap.visible = True
    def hideMinimap(self): self.minimap.visible = False
    def toggleMinimap(self): self.minimap.visible = not self.minimap.visible

    # ---- synchronized boxes ----
    def syncWith(self, other: "LoupeMediaBox"):
        """Joins other's group: zoom, pan and markers follow each other (see box.sync)."""
        n.lmb_box_sync_with(self._h, other._h)

    def unsync(self):
        n.lmb_box_unsync(self._h)

    def isSynced(self) -> bool:
        return n.lmb_box_synced_count(self._h) > 0

    def syncedBoxes(self) -> list:
        out = []
        for k in range(n.lmb_box_synced_count(self._h)):
            box = _boxes.get(n.lmb_box_synced_box(self._h, k))
            if box is not None:
                out.append(box)
        return out

    def close(self):
        """Frees the native box now (otherwise when the object is collected)."""
        _boxes.pop(self._h, None)
        for layer in self._layers.values():
            layer._handle = None
        self._layers.clear()
        self._finalizer()

    # ---- internals ----
    def _layerFor(self, handle) -> Layer:
        layer = self._layers.get(handle)
        if layer is None:
            layer = Layer(self, handle)
            self._layers[handle] = layer
        return layer

    def _dispatch(self, ev):
        t = ev.type
        if t == n.EVENT_UPDATE_REQUEST:
            self.onUpdateRequest.notify()
        elif t == n.EVENT_ZOOM_CHANGE:
            self.onZoomChange.notify(ev.value)
        elif t == n.EVENT_PAN:
            self.onPan.notify(ev.x, ev.y)
        elif t == n.EVENT_CURSOR_CHANGE:
            self.onCursorChange.notify(CursorShape(ev.flag))
        elif t == n.EVENT_MOUSE_MOVE:
            self.onMouseMove.notify(PointerInfo(ev.x, ev.y, ev.image_x, ev.image_y, bool(ev.flag), Modifiers(ev.modifiers)))
        elif t == n.EVENT_LAYER_ADD:
            self.onLayerAdd.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_REMOVE:
            layer = self._layerFor(ev.layer)
            self.onLayerRemove.notify(layer)
            layer._handle = None
            self._layers.pop(ev.layer, None)
        elif t == n.EVENT_LAYER_REORDER:
            self.onLayerReorder.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_VISIBILITY_CHANGE:
            self.onLayerVisibilityChange.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_STYLE_CHANGE:
            self.onLayerStyleChange.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_ADJUSTMENT_CHANGE:
            self.onLayerAdjustmentChange.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_PIXELS_CHANGE:
            self.onLayerPixelsChange.notify(self._layerFor(ev.layer), (int(ev.x), int(ev.y), int(ev.image_x), int(ev.image_y)))
        elif t in (n.EVENT_EDIT_PRESS, n.EVENT_EDIT_MOVE, n.EVENT_EDIT_RELEASE, n.EVENT_EDIT_HOVER, n.EVENT_DOUBLE_CLICK):
            import math
            e = EditEvent(ev.image_x, ev.image_y, math.floor(ev.image_x), math.floor(ev.image_y), ev.x, ev.y,
                          MouseButton(ev.flag), ev.modifiers)
            {n.EVENT_EDIT_PRESS: self.onEditPress, n.EVENT_EDIT_MOVE: self.onEditMove, n.EVENT_EDIT_RELEASE: self.onEditRelease,
             n.EVENT_EDIT_HOVER: self.onEditHover, n.EVENT_DOUBLE_CLICK: self.onDoubleClick}[t].notify(e)
        elif t == n.EVENT_FULLSCREEN_MENU_REQUEST:
            self.onFullscreenMenuRequest.notify()
        elif t == n.EVENT_EDIT_LEAVE:
            self.onEditLeave.notify()
        elif t == n.EVENT_LAYER_TRANSFORM_CHANGE:
            self.onLayerTransformChange.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_LAYER_ROTATION_CHANGE:
            self.onLayerRotationChange.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_MEDIA_LOADED:
            self.onMediaLoaded.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_MEDIA_ERROR:
            self.onMediaError.notify(self._layerFor(ev.layer), (ev.message or b"").decode("utf-8", "replace"))
        elif n.EVENT_BEFORE_ZOOM_CHANGE <= t <= n.EVENT_BEFORE_MEDIA_LOAD:
            cancel = Cancelable()
            if t == n.EVENT_BEFORE_ZOOM_CHANGE:
                self.onBeforeZoomChange.notify(ev.value, cancel)
            elif t == n.EVENT_BEFORE_PAN:
                self.onBeforePan.notify(ev.x, ev.y, cancel)
            elif t == n.EVENT_BEFORE_LAYER_REMOVE:
                self.onBeforeLayerRemove.notify(self._layerFor(ev.layer), cancel)
            elif t == n.EVENT_BEFORE_LAYER_REORDER:
                self.onBeforeLayerReorder.notify(self._layerFor(ev.layer), ev.flag, cancel)
            elif t == n.EVENT_BEFORE_LAYER_VISIBILITY_CHANGE:
                self.onBeforeLayerVisibilityChange.notify(self._layerFor(ev.layer), bool(ev.flag), cancel)
            else:
                self.onBeforeMediaLoad.notify(self._layerFor(ev.layer), (ev.message or b"").decode("utf-8", "replace"), cancel)
            if cancel.canceled():
                ev.cancel = 1
        elif t == n.EVENT_BEFORE_FULLSCREEN_CHANGE:
            cancel = Cancelable()
            self.onBeforeFullscreenChange.notify(bool(ev.flag), cancel)
            if cancel.canceled():
                ev.cancel = 1
        elif t == n.EVENT_DOCK_GEOMETRY_CHANGE:
            self.onDockGeometryChange.notify(DockSide(ev.flag))
        elif t == n.EVENT_DOCK_VISIBILITY_CHANGE:
            self.onDockVisibilityChange.notify(DockSide(ev.flag), bool(ev.value))
        elif t == n.EVENT_BEFORE_DOCK_SHOW:
            cancel = Cancelable()
            self.onBeforeDockShow.notify(DockSide(ev.flag), cancel)
            if cancel.canceled():
                ev.cancel = 1
        elif t == n.EVENT_STILL_ENHANCED:
            self.onStillEnhanced.notify(self._layerFor(ev.layer))
        elif t == n.EVENT_BEFORE_STILL_ENHANCE:
            e = StillEnhanceEvent(self, self._layerFor(ev.layer), ev, False)
            cancel = Cancelable()
            self.onBeforeStillEnhance.notify(e, cancel)
            ev.flag = e.steps
            if cancel.canceled() or e.allCanceled:
                ev.cancel = 1
        elif t == n.EVENT_EDIT_KEY:
            self.onEditKey.notify(Key(ev.flag) if ev.flag in Key._value2member_map_ else ev.flag, Modifiers(ev.modifiers), bool(ev.value))
        elif t == n.EVENT_EDIT_TEXT:
            self.onEditText.notify((ev.message or b"").decode("utf-8", "replace"))
        elif t == n.EVENT_STILL_ENHANCE:
            self.onStillEnhance.notify(StillEnhanceEvent(self, self._layerFor(ev.layer), ev, True))
        elif t == n.EVENT_STILL_ENHANCING_CHANGE:
            self.onStillEnhancingChange.notify(bool(ev.flag))
        elif t == n.EVENT_DOCUMENT_SIZE_CHANGE:
            self.onDocumentSizeChange.notify(int(ev.x), int(ev.y))
        elif t == n.EVENT_HOTKEY:
            self.onHotkey.notify(HotkeyAction(ev.flag))
        elif t == n.EVENT_BEFORE_HOTKEY:
            cancel = Cancelable()
            self.onBeforeHotkey.notify(HotkeyAction(ev.flag), cancel)
            if cancel.canceled():
                ev.cancel = 1
        elif n.EVENT_BEFORE_MARKER_ADD <= t <= n.EVENT_BEFORE_MARKER_MOVE:
            cancel = Cancelable()
            if t == n.EVENT_BEFORE_MARKER_ADD:
                self.onBeforeMarkerAdd.notify(ev.image_x, ev.image_y, cancel)
            elif t == n.EVENT_BEFORE_MARKER_REMOVE:
                self.onBeforeMarkerRemove.notify(ev.flag, cancel)
            else:
                self.onBeforeMarkerMove.notify(ev.flag, ev.image_x, ev.image_y, cancel)
            if cancel.canceled():
                ev.cancel = 1
        elif t == n.EVENT_MARKER_ADD:
            self.onMarkerAdd.notify(ev.flag)
        elif t == n.EVENT_MARKER_REMOVE:
            self.onMarkerRemove.notify(ev.flag)
        elif t == n.EVENT_MARKER_MOVE:
            self.onMarkerMove.notify(ev.flag)
        elif t in self._playbackEvents:
            self._playbackEvents[t](ev)
        elif n.EVENT_BEFORE_PLAY <= t <= n.EVENT_BEFORE_FRAME_SKIP:
            cancel = Cancelable()
            if t == n.EVENT_BEFORE_PLAY:
                self.onBeforePlay.notify(cancel)
            elif t == n.EVENT_BEFORE_PAUSE:
                self.onBeforePause.notify(cancel)
            elif t == n.EVENT_BEFORE_TIME_SKIP:
                self.onBeforeTimeSkip.notify(ev.x, ev.y, cancel)
            else:
                self.onBeforeFrameSkip.notify(ev.flag, cancel)
            if cancel.canceled():
                ev.cancel = 1

    @property
    def _playbackEvents(self):
        events = self.__dict__.get("_pbe")
        if events is None:
            events = {
                n.EVENT_PLAY: lambda ev: self.onPlay.notify(),
                n.EVENT_PAUSE: lambda ev: self.onPause.notify(),
                n.EVENT_TIME_SKIP: lambda ev: self.onTimeSkip.notify(ev.x, ev.y),
                n.EVENT_FRAME_SKIP: lambda ev: self.onFrameSkip.notify(ev.flag),
                n.EVENT_TIME_UPDATE: lambda ev: self.onTimeUpdate.notify(ev.value),
                n.EVENT_MEDIA_END: lambda ev: self.onMediaEnd.notify(),
                n.EVENT_REPEAT: lambda ev: self.onRepeat.notify(),
                n.EVENT_DURATION_CHANGE: lambda ev: self.onDurationChange.notify(ev.value),
                n.EVENT_VOLUME_CHANGE: lambda ev: self.onVolumeChange.notify(ev.value),
                n.EVENT_MUTE_CHANGE: lambda ev: self.onMuteChange.notify(bool(ev.flag)),
                n.EVENT_SPEED_CHANGE: lambda ev: self.onSpeedChange.notify(ev.value),
                n.EVENT_REPEAT_CHANGE: lambda ev: self.onRepeatChange.notify(bool(ev.flag)),
                n.EVENT_TIME_RANGE_ENTER: lambda ev: self.onTimeRangeEnter.notify(ev.flag),
                n.EVENT_TIME_RANGE_LEAVE: lambda ev: self.onTimeRangeLeave.notify(ev.flag),
                n.EVENT_TIME_RANGES_CHANGE: lambda ev: self.onTimeRangesChange.notify(),
                n.EVENT_TIME_RANGE_SELECT: lambda ev: self.onTimeRangeSelect.notify(ev.flag),
                n.EVENT_TICK_REQUEST: lambda ev: self.onTickRequest.notify(),
                n.EVENT_FULLSCREEN_CHANGE: lambda ev: self.onFullscreenChange.notify(bool(ev.flag)),
                n.EVENT_FULLSCREEN_SCREEN_CHANGE: lambda ev: self.onFullscreenScreenChange.notify(ev.flag),
                n.EVENT_CONTROL_PANEL_VISIBILITY_CHANGE: lambda ev: self.onControlPanelVisibilityChange.notify(bool(ev.flag)),
                n.EVENT_MINIMAP_VISIBILITY_CHANGE: lambda ev: self.onMinimapVisibilityChange.notify(bool(ev.flag)),
            }
            self.__dict__["_pbe"] = events
        return events

    def tick(self):
        """Advances playback; call from a timer while needsTick()."""
        n.lmb_box_tick(self._h)

    def needsTick(self) -> bool:
        return bool(n.lmb_box_needs_tick(self._h))

    # ---- adapter interface ----
    def setViewportSize(self, width: int, height: int):
        n.lmb_box_set_viewport_size(self._h, int(width), int(height))

    def setDevicePixelRatio(self, ratio: float):
        """Physical pixels per logical pixel (HiDPI); scales the built-in panel."""
        n.lmb_box_set_device_pixel_ratio(self._h, float(ratio))

    def devicePixelRatio(self) -> float:
        return n.lmb_box_get_device_pixel_ratio(self._h)

    def enterFullscreen(self):
        self.fullscreen = True

    def exitFullscreen(self):
        self.fullscreen = False

    def toggleFullscreen(self):
        self.fullscreen = not self.fullscreen

    def viewportSize(self):
        return n.size_pair(n.lmb_box_get_viewport_size, self._h)

    def contentSize(self):
        return n.size_pair(n.lmb_box_get_content_size, self._h)

    def processMousePress(self, x, y, button=MouseButton.Left, modifiers=Modifiers.None_) -> bool:
        return bool(n.lmb_box_mouse_press(self._h, float(x), float(y), int(button), int(modifiers)))

    def processMouseDoubleClick(self, x, y, button=MouseButton.Left, modifiers=Modifiers.None_) -> bool:
        """The second press of a double click (instead of processMousePress for it)."""
        return bool(n.lmb_box_mouse_double_click(self._h, float(x), float(y), int(button), int(modifiers)))

    def processMouseMove(self, x, y, modifiers=Modifiers.None_) -> bool:
        return bool(n.lmb_box_mouse_move(self._h, float(x), float(y), int(modifiers)))

    def processMouseRelease(self, x, y, button=MouseButton.Left, modifiers=Modifiers.None_) -> bool:
        return bool(n.lmb_box_mouse_release(self._h, float(x), float(y), int(button), int(modifiers)))

    def processWheel(self, x, y, delta, modifiers=Modifiers.None_) -> bool:
        """delta in notches (+1 = one notch away from the user = zoom in)."""
        return bool(n.lmb_box_wheel(self._h, float(x), float(y), float(delta), int(modifiers)))

    def processDockHover(self, side, inside: bool):
        """Adapters: the pointer is in the native content of a dock area (keeps it open)."""
        n.lmb_box_dock_hover(self._h, int(side), int(bool(inside)))

    def processDockFocus(self, side, inside: bool):
        n.lmb_box_dock_focus(self._h, int(side), int(bool(inside)))

    def processMouseLeave(self):
        n.lmb_box_mouse_leave(self._h)

    def processKeyPress(self, key, modifiers=Modifiers.None_, autoRepeat=False) -> bool:
        """True when the core used the key. Tab returning False: move the focus to the next widget."""
        return bool(n.lmb_box_key_press(self._h, int(key), int(modifiers), int(bool(autoRepeat))))

    def processTextInput(self, text: str) -> bool:
        """Typed text from the toolkit (input method included): onEditText while editing.textInput is on."""
        return bool(text) and bool(n.lmb_box_text_input(self._h, text.encode("utf-8")))

    def processKeyRelease(self, key, modifiers=Modifiers.None_, autoRepeat=False) -> bool:
        return bool(n.lmb_box_key_release(self._h, int(key), int(modifiers), int(bool(autoRepeat))))

    def wantsKey(self, key, modifiers=Modifiers.None_) -> bool:
        return bool(n.lmb_box_wants_key(self._h, int(key), int(modifiers)))

    def processFocusIn(self, reason=FocusReason.Other):
        n.lmb_box_focus_in(self._h, int(reason))

    def processFocusOut(self):
        n.lmb_box_focus_out(self._h)

    def cursor(self) -> CursorShape:
        return CursorShape(n.lmb_box_cursor(self._h))

    def messages(self):
        """Texts to draw on top of the view (load errors etc.), see StatusMessage in C++."""
        out = []
        for i in range(n.lmb_box_message_count(self._h)):
            size = n.lmb_box_get_message(self._h, i, None, 0)
            buf = ctypes.create_string_buffer(size + 1)
            n.lmb_box_get_message(self._h, i, buf, size + 1)
            out.append(buf.value.decode("utf-8", "replace"))
        return out

    def render(self, address: int, width: int, height: int, stride: int):
        """Renders into memory at `address` (BGRA8 premultiplied)."""
        if n.lmb_box_render(self._h, address, width, height, stride) != 0:
            raise ValueError("invalid render target")

    @property
    def displayProfile(self):
        """The monitor's profile (None: an sRGB monitor). ValueError for one that can't describe a display."""
        return _profile_or_none(_bytes_getter(n.lmb_box_get_display_profile, self._h))

    @displayProfile.setter
    def displayProfile(self, profile):
        if not n.lmb_box_set_display_profile(self._h, *_icc_of(profile)):
            raise ValueError("this profile can't describe a display (only matrix/TRC RGB profiles)")

    def renderPpm(self) -> Optional[bytes]:
        """The view as binary PPM (P6) data, e.g. for tkinter.PhotoImage(data=..., format="PPM")."""
        w, h = self.viewportSize()
        if w <= 0 or h <= 0:
            return None
        header = b"P6 %d %d 255\n" % (w, h)
        out = bytearray(len(header) + w * h * 3)
        out[:len(header)] = header
        target = (ctypes.c_char * (w * h * 3)).from_buffer(out, len(header))
        if n.lmb_box_render_rgb(self._h, ctypes.addressof(target), w, h, w * 3) != 0:
            return None
        del target  # (releases the buffer export before the bytes conversion)
        return bytes(out)

    def renderToImage(self) -> Optional[Image]:
        w, h = self.viewportSize()
        if w <= 0 or h <= 0:
            return None
        buf = (ctypes.c_ubyte * (w * h * 4))()
        n.lmb_box_render(self._h, buf, w, h, w * 4)
        return Image(w, h, bytes(buf))

    def composite(self) -> Optional[Image]:
        w, h = self.contentSize()
        if w <= 0 or h <= 0:
            return None
        buf = (ctypes.c_ubyte * (w * h * 4))()
        n.lmb_box_render_composite(self._h, buf, w, h, w * 4)
        return Image(w, h, bytes(buf))

    def _onDrawOverlay(self, _user, painter, _w, _h):
        if not self.onDrawOverlay.connectionCount():
            return
        try:
            self.onDrawOverlay.notify(Painter._borrow(painter))
        except Exception:  # never across the C boundary
            import traceback
            traceback.print_exc()

    def requestUpdate(self):
        """Asks the adapter to repaint (custom panels, overlays)."""
        n.lmb_box_request_update(self._h)

    def requestTick(self):
        """Asks the adapter to start ticking (a custom panel's fade)."""
        n.lmb_box_request_tick(self._h)

    def save(self, path, withAdjustments: bool = True):
        """Saves the composite; the format comes from the extension. Raises OSError on failure.
        withAdjustments=False leaves out the layers' adjustments (the rotation stays)."""
        err = ctypes.create_string_buffer(512)
        if n.lmb_box_save_ex(self._h, str(path).encode("utf-8"), int(bool(withAdjustments)), err, len(err)) != 0:
            raise OSError(err.value.decode("utf-8", "replace"))

    def saveAnimation(self, path, start: float = 0.0, end: float = -1.0, frameRate: float = 0.0, loops: int = 0,
                      colors: int = 256, dither: bool = True):
        """The timeline as an animated GIF (end -1: to the end; frameRate 0: a frame per change,
        at most 50 per second; loops 0: forever, -1: once). Raises OSError on failure."""
        err = ctypes.create_string_buffer(512)
        if n.lmb_box_save_animation(self._h, str(path).encode("utf-8"), float(start), float(end), float(frameRate), int(loops),
                                    int(colors), int(bool(dither)), err, len(err)) != 0:
            raise OSError(err.value.decode("utf-8", "replace"))


class ImageLoader:
    """A decoder for a still image format, registered with registerImageLoader().

    Subclass it (the C++ IImageLoader): `name` (unique, e.g. "AVIF"), `extensions`
    (".avif", ...: files with them count as images even when canLoad can't tell),
    canLoad(data) (data: bytes, at least the first 64 KB of a file) and load(data)
    returning (width, height, pixels) with pixels straight RGBA (Pillow's
    `img.convert("RGBA").tobytes()`), or (width, height, pixels, "bgra") for
    premultiplied BGRA. Raise an exception to report an error. The registry asks
    the host's loaders before the built-in ones; it may call them from the
    library's worker threads."""

    name = ""
    extensions = ()

    def canLoad(self, data: bytes) -> bool:
        raise NotImplementedError

    def load(self, data: bytes):
        raise NotImplementedError

    def loadFrames(self, data: bytes):
        """Animated formats: a list of frames (width, height, pixels, durationMs[, "bgra"]),
        composed and all of the same size; None (the default) means load() gives a still image."""
        return None

    def pageCount(self, data: bytes) -> int:
        """Documents with pages: how many (layer.loadPage, Layer.pageCount); the default 1."""
        return 1

    def loadPage(self, data: bytes, page: int):
        """One page (0-based) like load(); the default: load() for page 0."""
        if page != 0:
            raise ValueError(f"{self.name}: there is no page {page + 1}")
        return self.load(data)


_image_loaders = {}  # name -> (loader, C callbacks): kept alive while registered


def registerImageLoader(loader: ImageLoader) -> None:
    """Adds the loader in front of all others; the same name replaces (also a built-in one)."""
    name = str(loader.name)
    if not name:
        raise ValueError("an image loader needs a name")

    def probe(_user, data, size):
        try:
            return 1 if loader.canLoad(ctypes.string_at(data, size)) else 0
        except Exception:
            return 0

    def load(_user, data, size, sink):
        try:
            raw = ctypes.string_at(data, size)
            frames = loader.loadFrames(raw)
            if frames:
                for f in frames:
                    width, height, pixels, duration = f[0], f[1], bytes(f[2]), int(f[3])
                    fmt = n.PIXELS_BGRA_PREMULTIPLIED if len(f) > 4 and f[4] == "bgra" else n.PIXELS_RGBA
                    if len(pixels) < width * height * 4:
                        raise ValueError(f"{name}: {len(pixels)} bytes for {width} x {height} pixels")
                    if not n.lmb_image_sink_add_frame(sink, pixels, width, height, width * 4, fmt, duration):
                        raise ValueError(f"{name}: bad frame")
                return 1
            result = loader.load(raw)
            width, height, pixels = result[0], result[1], bytes(result[2])
            fmt = n.PIXELS_BGRA_PREMULTIPLIED if len(result) > 3 and result[3] == "bgra" else n.PIXELS_RGBA
            if len(pixels) < width * height * 4:
                raise ValueError(f"{name}: {len(pixels)} bytes for {width} x {height} pixels")
            return n.lmb_image_sink_set_pixels(sink, pixels, width, height, width * 4, fmt)
        except Exception as e:  # (nothing may unwind into C)
            n.lmb_image_sink_set_error(sink, str(e).encode("utf-8", "replace"))
            return 0

    def store(sink, result):
        width, height, pixels = result[0], result[1], bytes(result[2])
        fmt = n.PIXELS_BGRA_PREMULTIPLIED if len(result) > 3 and result[3] == "bgra" else n.PIXELS_RGBA
        if len(pixels) < width * height * 4:
            raise ValueError(f"{name}: {len(pixels)} bytes for {width} x {height} pixels")
        return n.lmb_image_sink_set_pixels(sink, pixels, width, height, width * 4, fmt)

    def page_count(_user, data, size):
        try:
            return max(0, int(loader.pageCount(ctypes.string_at(data, size))))
        except Exception:
            return 0

    def load_page(_user, data, size, page, sink):
        try:
            return store(sink, loader.loadPage(ctypes.string_at(data, size), int(page)))
        except Exception as e:  # (nothing may unwind into C)
            n.lmb_image_sink_set_error(sink, str(e).encode("utf-8", "replace"))
            return 0

    callbacks = (n.IMAGE_LOADER_PROBE(probe), n.IMAGE_LOADER_LOAD(load), n.IMAGE_LOADER_PAGE_COUNT(page_count),
                 n.IMAGE_LOADER_LOAD_PAGE(load_page))
    exts = ";".join(loader.extensions).encode("utf-8")
    if not n.lmb_register_paged_image_loader(name.encode("utf-8"), exts, callbacks[0], callbacks[1], callbacks[2], callbacks[3], None):
        raise ValueError(f"cannot register the image loader {name!r}")
    _image_loaders[name] = (loader, callbacks)


def unregisterImageLoader(name: str) -> bool:
    """Removes the loader with that name (also a built-in one, e.g. "EPS")."""
    ok = bool(n.lmb_unregister_image_loader(str(name).encode("utf-8")))
    _image_loaders.pop(name, None)
    return ok


def imageLoaders() -> list:
    """The names of the registered loaders in the order they are asked."""
    out = []
    for index in range(n.lmb_image_loader_count()):
        size = n.lmb_image_loader_name(index, None, 0)
        buf = ctypes.create_string_buffer(size + 1)
        n.lmb_image_loader_name(index, buf, size + 1)
        out.append(buf.value.decode("utf-8", "replace"))
    return out


def resetImageLoaders() -> None:
    """Only the built-in loaders again."""
    n.lmb_reset_image_loaders()
    _image_loaders.clear()


def ffmpegVersion() -> str:
    """The FFmpeg version used for video/audio, "" when FFmpeg was not found."""
    size = n.lmb_ffmpeg_version(None, 0)
    buf = ctypes.create_string_buffer(size + 1)
    n.lmb_ffmpeg_version(buf, size + 1)
    return buf.value.decode("utf-8", "replace")


def version() -> str:
    return n.lmb_version().decode()
