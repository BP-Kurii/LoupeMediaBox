#!/usr/bin/env python3
"""Makes the manual's screenshots (manual/images/) without a window on the screen (Qt's
offscreen platform). Pass one to three photos (the second for masks and adjustments, the
third for transforms and Mask Paint; missing ones repeat the first); the other pictures (shapes, gradients, text) are made by
the library itself.

    QT_QPA_PLATFORM=offscreen .venv/bin/python tools/docs/make_manual_screenshots.py photo.jpg [photo2.jpg [photo3.jpg]]

The manual also shows the README's screenshots (editor, zoom, compare, mediaplayer,
controlpanel): tools/docs/make_screenshots.py writes them into manual/images too.
"""
import math
import os
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "adapters", "python"))
sys.path.insert(0, os.path.join(ROOT, "demo", "python", "mask_paint"))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("LMB_HWDEC", "off")
os.environ.setdefault("LMB_AUDIO", "none")

from PySide6.QtCore import QRect, Qt  # noqa: E402
from PySide6.QtGui import QColor, QFont, QImage, QPainter  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

import loupemediabox as lmb  # noqa: E402
from loupemediabox.qt import LoupeMediaBoxWidget  # noqa: E402

OUT = os.path.join(ROOT, "manual", "images")
WRITTEN = []


def pump(app, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        app.processEvents()
        time.sleep(0.01)


def save_widget(app, widget, name):
    pump(app, 0.3)
    widget.grab().save(os.path.join(OUT, name))
    WRITTEN.append(name)


def to_qimage(img):
    """An lmb.Image (BGRA premultiplied) as a QImage (a copy)."""
    return QImage(bytes(img.data), img.width, img.height, img.stride, QImage.Format_ARGB32_Premultiplied).copy()


def luma_spread(img):
    """the spread of the luma of a rendered frame (a sample of its pixels)"""
    d = img.data
    values = [(d[i + 2] * 3 + d[i + 1] * 6 + d[i]) / 10 for i in range(0, len(d) - 3, 4 * 97)]
    mean = sum(values) / len(values)
    return (sum((v - mean) ** 2 for v in values) / len(values)) ** 0.5


def offscreen_box(width, height):
    """A box without a window: the core renders into its own buffer."""
    box = lmb.LoupeMediaBox()
    box.setViewportSize(width, height)
    return box


def svg_layer(box, svg, name=""):
    layer = box.layers.add()
    layer.loadFromMemory(svg.encode())
    layer.name = name
    return layer


def stripes_svg(w, h):
    """Colorful diagonal bands with a soft fade, for the blend mode tiles."""
    return f"""<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}">
  <defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1">
    <stop offset="0" stop-color="#ff3b30"/><stop offset="0.25" stop-color="#ffcc00"/>
    <stop offset="0.5" stop-color="#34c759"/><stop offset="0.75" stop-color="#007aff"/>
    <stop offset="1" stop-color="#af52de"/></linearGradient>
  <linearGradient id="v" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff"/><stop offset="1" stop-color="#000"/></linearGradient></defs>
  <rect width="{w}" height="{h}" fill="url(#g)"/>
  <rect x="{w * 0.62}" width="{w * 0.38}" height="{h}" fill="url(#v)"/>
</svg>"""


def tile_grid(tiles, columns, tile_w, tile_h, label_h=26):
    """Puts (QImage, label) tiles into one picture with captions."""
    rows = (len(tiles) + columns - 1) // columns
    gap = 6
    out = QImage(columns * (tile_w + gap) + gap, rows * (tile_h + label_h + gap) + gap, QImage.Format_ARGB32_Premultiplied)
    out.fill(QColor(43, 43, 43))
    p = QPainter(out)
    font = QFont()
    font.setPixelSize(15)
    p.setFont(font)
    p.setPen(QColor(235, 235, 235))
    for i, (img, label) in enumerate(tiles):
        x = gap + (i % columns) * (tile_w + gap)
        y = gap + (i // columns) * (tile_h + label_h + gap)
        p.drawImage(x, y, img)
        p.drawText(QRect(x, y + tile_h, tile_w, label_h), Qt.AlignCenter, label)
    p.end()
    return out


def view_fit(app, photo):
    """The plain box: a photo fitted into the view."""
    view = LoupeMediaBoxWidget()
    view.resize(960, 600)
    view.show()
    view.box.layers.add().load(photo)
    view.box.zoom.zoomFit()
    save_widget(app, view, "view-fit.png")
    view.close()


def pixel_grid(app, photo):
    """Zoomed in far, pixel exact, with the pixel grid and the brush cursor."""
    view = LoupeMediaBoxWidget()
    view.resize(900, 560)
    view.show()
    box = view.box
    box.zoom.fitOnLoad = False
    layer = box.layers.add()
    layer.load(photo)
    w, h = layer.size()
    box.zoom.interpolation = lmb.Interpolation.Nearest
    box.editing.enabled = True
    box.editing.pixelGrid = True
    box.editing.brushCursor = True
    box.editing.brushRadius = 3
    box.zoom.zoomTo(24.0)
    # the spot with the most detail (a flat sky shows nothing of the grid's use)
    best = None
    for fx in (0.2, 0.35, 0.5, 0.65, 0.8):
        for fy in (0.25, 0.4, 0.55, 0.7):
            box.zoom.centerOn(w * fx, h * fy)
            score = luma_spread(box.renderToImage())
            if best is None or score > best[0]:
                best = (score, fx, fy)
    box.zoom.centerOn(w * best[1], h * best[2])
    pump(app, 0.2)
    box.processMouseMove(view.width() * 0.55 * view.devicePixelRatioF(), view.height() * 0.5 * view.devicePixelRatioF())
    save_widget(app, view, "editing-pixel-grid.png")
    view.close()


def blend_modes(app, photo):
    """All 20 blend modes: colored bands over the photo."""
    tw, th = 300, 190
    tiles = []
    for mode in lmb.BlendMode:
        box = offscreen_box(tw, th)
        box.layers.add().load(photo)
        top = svg_layer(box, stripes_svg(400, 400), "bands")
        top.blendMode = mode
        w, h = box.layers[0].size()  # (the photo, the first layer, set the document size)
        top.transform.scaleX = w / 400
        top.transform.scaleY = h / 400
        box.zoom.zoomFill()
        tiles.append((to_qimage(box.renderToImage()), mode.name))
    tile_grid(tiles, 5, tw, th).save(os.path.join(OUT, "layers-blend-modes.png"))
    WRITTEN.append("layers-blend-modes.png")


def masks(app, photo):
    """A vector mask (an ellipse and a star) and the same layer with the mask inverted."""
    tiles = []
    for inverted in (False, True):
        box = offscreen_box(560, 360)
        layer = box.layers.add()
        layer.load(photo)
        w, h = layer.size()
        path = lmb.VectorPath().addEllipse(w * 0.08, h * 0.15, w * 0.42, h * 0.7)
        cx, cy, r1, r2 = w * 0.72, h * 0.5, min(w, h) * 0.34, min(w, h) * 0.14
        star = []
        for i in range(10):
            a = -math.pi / 2 + i * math.pi / 5
            r = r1 if i % 2 == 0 else r2
            star.append((cx + r * math.cos(a), cy + r * math.sin(a)))
        path.addPolygon(star)
        layer.setVectorMask(path)
        layer.maskInverted = inverted
        box.zoom.zoomFit()
        tiles.append((to_qimage(box.renderToImage()), "maskInverted = " + ("true" if inverted else "false")))
    tile_grid(tiles, 2, 560, 360).save(os.path.join(OUT, "layers-masks.png"))
    WRITTEN.append("layers-masks.png")


def layer_styles(app):
    """Text layers with one layer style effect each, on a light background."""
    w, h = 1200, 560
    box = offscreen_box(w, h)
    svg_layer(box, f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}"><rect width="{w}" height="{h}" fill="#dfe6ee"/></svg>', "background")
    effects = ["Drop shadow", "Outer glow", "Bevel and emboss", "Stroke", "Inner shadow", "Color overlay"]
    for i, label in enumerate(effects):
        t = box.layers.add()
        t.name = label
        t.setText(lmb.TextSettings(text=label, size=58, weight=700, color=lmb.Color(70, 120, 200)))
        t.transform.x = 60 + (i % 2) * 580
        t.transform.y = 50 + (i // 2) * 170
        s = lmb.LayerStyle()
        if label == "Drop shadow":
            s.dropShadow.enabled = True
            s.dropShadow.distance = 8
            s.dropShadow.size = 8
        elif label == "Outer glow":
            t.setText(lmb.TextSettings(text=label, size=58, weight=700, color=lmb.Color(40, 50, 70)))
            s.outerGlow.enabled = True
            s.outerGlow.size = 16
            s.outerGlow.color = "#ffd23fff"
            s.outerGlow.blendMode = lmb.BlendMode.Normal
            s.outerGlow.opacity = 0.9
        elif label == "Bevel and emboss":
            s.bevel.enabled = True
            s.bevel.size = 6
            s.bevel.depth = 2.0
        elif label == "Stroke":
            t.setText(lmb.TextSettings(text=label, size=58, weight=700, color=lmb.Color(255, 255, 255)))
            s.stroke.enabled = True
            s.stroke.size = 4
            s.stroke.color = "#1e3c78ff"
        elif label == "Inner shadow":
            s.innerShadow.enabled = True
            s.innerShadow.distance = 5
            s.innerShadow.size = 6
        else:
            s.colorOverlay.enabled = True
            s.colorOverlay.color = "#e0475bff"
        t.setStyle(s)
    box.zoom.zoomOriginal()
    to_qimage(box.renderToImage()).save(os.path.join(OUT, "layers-styles.png"))
    WRITTEN.append("layers-styles.png")


def transforms(app, photo):
    """Two smaller copies of the photo: moved, scaled, turned and mirrored."""
    box = offscreen_box(1000, 600)
    base = box.layers.add()
    base.load(photo)
    w, h = base.size()
    base.adjustments.saturation = 0.2
    base.adjustments.brightness = -0.15
    for angle, flip, fx in ((-12, False, 0.12), (10, True, 0.55)):
        copy = box.layers.add()
        copy.load(photo)
        t = copy.transform
        t.scaleX = t.scaleY = 0.38
        t.angle = angle
        t.flipHorizontal = flip
        t.x = w * fx
        t.y = h * 0.28
        s = lmb.LayerStyle()
        s.stroke.enabled = True
        s.stroke.size = max(3.0, w / 300)
        s.stroke.color = "#ffffffff"
        s.dropShadow.enabled = True
        s.dropShadow.distance = w / 150
        s.dropShadow.size = w / 120
        copy.setStyle(s)
    box.zoom.zoomFit()
    to_qimage(box.renderToImage()).save(os.path.join(OUT, "layers-transforms.png"))
    WRITTEN.append("layers-transforms.png")


def adjustments(app, photo):
    """The same photo with a few adjustments, as tiles."""
    settings = [
        ("original", {}),
        ("shadows 0.6, highlights 0.3", {"shadows": 0.6, "highlights": 0.3}),
        ("saturation 1.6, contrast 1.2", {"saturation": 1.6, "contrast": 1.2}),
        ("hue 120", {"hue": 120.0}),
        ("gamma 0.6", {"gamma": 0.6}),
        ("threshold", {"threshold": True}),
    ]
    tiles = []
    for label, values in settings:
        box = offscreen_box(380, 240)
        layer = box.layers.add()
        layer.load(photo)
        for k, v in values.items():
            setattr(layer.adjustments, k, v)
        box.zoom.zoomFill()
        tiles.append((to_qimage(box.renderToImage()), label))
    tile_grid(tiles, 3, 380, 240).save(os.path.join(OUT, "layers-adjustments.png"))
    WRITTEN.append("layers-adjustments.png")


def overlays(app, photo):
    """Host overlays: a selection with marching ants, a polygon with a label, a crop frame."""
    view = LoupeMediaBoxWidget()
    view.resize(960, 600)
    view.show()
    box = view.box
    layer = box.layers.add()
    layer.load(photo)
    w, h = layer.size()
    box.zoom.zoomFit()
    sel = box.overlays.add()
    sel.setRect(w * 0.08, h * 0.12, w * 0.3, h * 0.36)
    sel.strokeColor = lmb.Color(255, 255, 255)
    sel.gapColor = lmb.Color(0, 0, 0)
    sel.dashLength = 5
    sel.antialiased = False
    poly = box.overlays.add()
    poly.setPolyline([(w * 0.55, h * 0.2), (w * 0.85, h * 0.28), (w * 0.8, h * 0.62), (w * 0.6, h * 0.55)], closed=True)
    poly.strokeColor = lmb.Color(255, 210, 63)
    poly.strokeWidth = 2
    poly.fillColor = lmb.Color(255, 210, 63, 60)
    label = box.overlays.add()
    label.setText("object 1  (0.93)", w * 0.55, h * 0.2, 14)
    label.textOffsetY = -24
    label.strokeColor = lmb.Color(0, 0, 0)
    label.fillColor = lmb.Color(255, 210, 63, 230)
    crop = box.overlays.add()
    crop.setRect(w * 0.2, h * 0.6, w * 0.32, h * 0.3)
    crop.strokeColor = lmb.Color(80, 200, 255)
    crop.strokeWidth = 2
    crop.dashLength = 10
    save_widget(app, view, "editing-overlays.png")
    view.close()


def mask_paint(app, photo):
    """The Mask Paint demo: two classes painted over the photo."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("maskpaint_qt", os.path.join(ROOT, "demo", "python", "mask_paint", "qt", "maskpaint_qt.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    win = module.MaskPaint()
    win.resize(1200, 760)
    win.show()
    core = win.core
    core.open_image(photo)
    w, h = win.view.box.layers[0].size()
    core.set_tool("Brush")
    core.set_radius(max(6, int(w / 80)))
    for cls, (y0, amp) in ((1, (0.3, 0.08)), (2, (0.65, 0.1))):
        core.active_class = cls
        pts = [(w * (0.15 + 0.7 * i / 40), h * (y0 + amp * math.sin(i / 5))) for i in range(41)]
        core.press(*[int(v) for v in pts[0]])
        for p in pts[1:]:
            core.move(int(p[0]), int(p[1]))
        core.release()
    win.refresh()
    win.view.box.zoom.zoomFit()
    save_widget(app, win, "demo-mask-paint.png")
    win.close()


def main():
    if not 2 <= len(sys.argv) <= 4:
        print(__doc__)
        return 2
    photo = sys.argv[1]
    second = sys.argv[2] if len(sys.argv) > 2 else photo
    third = sys.argv[3] if len(sys.argv) > 3 else second
    os.makedirs(OUT, exist_ok=True)
    app = QApplication(sys.argv[:1])
    view_fit(app, photo)
    pixel_grid(app, photo)
    blend_modes(app, photo)
    masks(app, second)
    layer_styles(app)
    transforms(app, third)
    adjustments(app, second)
    overlays(app, photo)
    mask_paint(app, third)
    for name in WRITTEN:
        print("wrote", os.path.join("manual", "images", name))
    return 0


if __name__ == "__main__":
    sys.exit(main())
