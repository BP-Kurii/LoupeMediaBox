#!/usr/bin/env python3
"""Makes the README's screenshots from the demo programs, without a window on the screen
(Qt's offscreen platform). Pass three photos: for the image editor, for the zoom view (and the
video), for the before/after comparison (a dark one shows the shadow lift best). Optionally a
video; without one a short clip is made from the second photo with ffmpeg.

    QT_QPA_PLATFORM=offscreen .venv/bin/python tools/docs/make_screenshots.py photo1.jpg photo2.jpg photo3.jpg [video]

Writes assets/screenshots/{editor,zoom,compare,mediaplayer,controlpanel}.png (the README) and the
same files into manual/images (the manual).
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "adapters", "python"))
sys.path.insert(0, os.path.join(ROOT, "demo", "python"))
sys.path.insert(0, os.path.join(ROOT, "demo", "python", "imageeditor"))
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
os.environ.setdefault("LMB_HWDEC", "off")
os.environ.setdefault("LMB_AUDIO", "none")

from PySide6.QtCore import QPoint, Qt  # noqa: E402
from PySide6.QtWidgets import QApplication, QHBoxLayout, QWidget  # noqa: E402

import loupemediabox as lmb  # noqa: E402
from loupemediabox.qt import LoupeMediaBoxWidget  # noqa: E402

OUT = os.path.join(ROOT, "assets", "screenshots")
MANUAL = os.path.join(ROOT, "manual", "images")


def pump(app, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        app.processEvents()
        time.sleep(0.01)


def grab(app, widget, name):
    pump(app, 0.3)
    path = os.path.join(OUT, name)
    widget.grab().save(path)
    publish(path)


def publish(path):
    """reports a written screenshot and copies it into the manual's images"""
    os.makedirs(MANUAL, exist_ok=True)
    shutil.copyfile(path, os.path.join(MANUAL, os.path.basename(path)))
    print("wrote", os.path.relpath(path, ROOT), "and manual/images")


def luma_stats(img):
    """mean and spread of the luma of a rendered frame (a sample of its pixels)"""
    d = img.data
    values = [(d[i + 2] * 3 + d[i + 1] * 6 + d[i]) / 10 for i in range(0, len(d) - 3, 4 * 97)]
    mean = sum(values) / len(values)
    return mean, (sum((v - mean) ** 2 for v in values) / len(values)) ** 0.5


def load_module(path, name):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def editor_shot(app, photo):
    """The image editor: a photo, a text layer with a layer style, the layer panel."""
    editor_qt = load_module(os.path.join(ROOT, "demo", "python", "imageeditor", "qt", "imageeditor_qt.py"), "imageeditor_qt")
    ed = editor_qt.Editor()
    ed.resize(1400, 860)
    ed.show()
    core, box = ed.core, ed.box
    core.open_image(photo)
    w, h = box.document.width, box.document.height
    text = box.layers.add()
    text.name = "Title"
    size = max(24.0, h / 9)
    text.setText(lmb.TextSettings(text="LoupeMediaBox", size=size, weight=700, color=lmb.Color(255, 255, 255)))
    tw, th = text.size()
    text.transform.x = (w - tw) / 2
    text.transform.y = h * 0.12
    style = lmb.LayerStyle()
    style.dropShadow.enabled = True
    style.dropShadow.distance = size / 12
    style.dropShadow.size = size / 8
    style.dropShadow.opacity = 0.7
    style.stroke.enabled = True
    style.stroke.size = max(2.0, size / 30)
    style.stroke.color = "#1e3c78ff"
    text.setStyle(style)
    core.select(text)
    ed.refresh()
    box.zoom.zoomFit()
    grab(app, ed, "editor.png")
    ed.close()


def zoom_shot(app, photo):
    """Zoomed in far (pixel exact), the minimap in the corner, numbered markers."""
    view = LoupeMediaBoxWidget()
    view.resize(1200, 700)
    view.show()
    box = view.box
    box.zoom.fitOnLoad = False
    layer = box.layers.add()
    layer.load(photo)
    w, h = layer.size()
    box.minimap.visible = True
    box.minimap.autoHide = False
    box.markers.enabled = True
    box.markers.numbered = True
    # the spot: bright enough and with the most detail
    best = None
    for fx in (0.2, 0.35, 0.5, 0.65, 0.8):
        for fy in (0.25, 0.4, 0.55, 0.7):
            box.zoom.zoomTo(6.0)
            box.zoom.centerOn(w * fx, h * fy)
            mean, sd = luma_stats(box.renderToImage())
            score = sd if 70 <= mean <= 200 else sd / 4
            if best is None or score > best[0]:
                best = (score, fx, fy)
    cx, cy = w * best[1], h * best[2]
    box.zoom.zoomTo(6.0)
    box.zoom.centerOn(cx, cy)
    for dx, dy in ((-40, -20), (25, -30), (5, 25)):
        box.markers.add(cx + dx, cy + dy)
    grab(app, view, "zoom.png")
    view.close()


def compare_shot(app, photo):
    """Two synchronized boxes: the photo as it is and with adjustments (zoom and pan follow)."""
    host = QWidget()
    row = QHBoxLayout(host)
    row.setContentsMargins(0, 0, 0, 0)
    row.setSpacing(4)
    left, right = LoupeMediaBoxWidget(), LoupeMediaBoxWidget()
    row.addWidget(left)
    row.addWidget(right)
    host.resize(1400, 560)
    host.show()
    for v in (left, right):
        v.box.layers.add().load(photo)
    a = right.box.layers[0].adjustments
    a.shadows = 0.6
    a.highlights = 0.2
    a.saturation = 1.3
    a.sharpen = 0.6
    left.box.syncWith(right.box)
    pump(app, 0.2)
    w, h = left.box.layers[0].size()
    left.box.zoom.zoomTo(0.5 if w > 3000 else 1.0)
    left.box.zoom.centerOn(w * 0.45, h * 0.5)
    grab(app, host, "compare.png")
    host.close()


def make_clip(photo, folder):
    clip = os.path.join(folder, "clip.mp4")
    # a slow zoom over the photo, 8 s, with a quiet tone (so the panel shows its volume control)
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-loop", "1", "-i", photo, "-f", "lavfi", "-i", "sine=frequency=440:duration=8",
                    "-vf", "scale=2400:-2,zoompan=z='min(zoom+0.0008,1.25)':d=200:s=1280x720:fps=25", "-t", "8",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", clip], check=True)
    return clip


def mediaplayer_shot(app, video):
    """The media player with the built-in control panel (paused, a time range marked)."""
    player_qt = load_module(os.path.join(ROOT, "demo", "python", "mediaplayer", "qt", "mediaplayer_qt.py"), "mediaplayer_qt")
    p = player_qt.Player()
    p.resize(1300, 760)
    p.show()
    p.add_files([video], True)
    pump(app, 1.0)
    cp = p.box.controlPanel
    cp.pause()
    d = cp.duration
    cp.currentTime = d * 0.25
    pump(app, 0.3)
    cp.markTimeRangeStart()
    cp.currentTime = d * 0.55
    pump(app, 0.3)
    cp.markTimeRangeEnd()
    cp.currentTime = d * 0.4
    pump(app, 0.8)
    view = p.view
    # the pointer over the video: the panel fades in
    vw, vh = view.width(), view.height()
    for i in range(6):
        p.box.processMouseMove(vw * (0.4 + i * 0.02), vh * 0.6)
        pump(app, 0.1)
    pump(app, 0.6)
    if not cp.isShown():
        print("warning: the control panel is not shown")
    grab(app, p, "mediaplayer.png")
    # a close-up of the panel: the bottom of the video area
    shot = view.grab()
    strip = min(150, shot.height())
    shot.copy(0, shot.height() - strip, shot.width(), strip).save(os.path.join(OUT, "controlpanel.png"))
    publish(os.path.join(OUT, "controlpanel.png"))
    p.close()


def main():
    args = sys.argv[1:]
    if len(args) not in (3, 4):
        print(__doc__)
        return 2
    os.makedirs(OUT, exist_ok=True)
    app = QApplication(sys.argv[:1])
    editor_shot(app, args[0])
    zoom_shot(app, args[1])
    compare_shot(app, args[2])
    with tempfile.TemporaryDirectory() as tmp:
        mediaplayer_shot(app, args[3] if len(args) == 4 else make_clip(args[1], tmp))
    return 0


if __name__ == "__main__":
    sys.exit(main())
