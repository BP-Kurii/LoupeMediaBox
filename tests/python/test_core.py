"""Tests of the Python binding (ctypes over the C API). Standard library only.

Run: PYTHONPATH=adapters/python python3 -m unittest discover -s tests/python
(CTest sets LMB_CORE_LIBRARY to the freshly built library.)
"""
import os
import tempfile
import time
import unittest
from pathlib import Path

import loupemediabox as lmb

DATA = Path(__file__).resolve().parents[1] / "data"


def solid(w, h, r, g, b, a=255):
    """BGRA premultiplied bytes."""
    pr, pg, pb = (r * a + 127) // 255, (g * a + 127) // 255, (b * a + 127) // 255
    return bytes([pb, pg, pr, a]) * (w * h)


def make_box(viewport=(200, 100)):
    box = lmb.LoupeMediaBox()
    box.zoom.fitOnLoad = False
    box.setViewportSize(*viewport)
    return box


class CoreTests(unittest.TestCase):
    def test_version(self):
        self.assertRegex(lmb.version(), r"^\d+\.\d+\.\d+$")

    def test_properties_validate_like_cpp(self):
        box = make_box()
        box.zoom.maxFactor = 4.0
        box.zoom.factor = 10.0
        self.assertEqual(box.zoom.factor, 4.0)
        box.zoom.step = 0.5  # ignored, must be > 1
        self.assertEqual(box.zoom.step, 1.25)
        box.zoom.panAxis = lmb.PanAxis.HorizontalOnly
        self.assertIs(box.zoom.panAxis, lmb.PanAxis.HorizontalOnly)
        box.zoom.wheelModifiers = lmb.Modifiers.Ctrl | lmb.Modifiers.Alt
        self.assertEqual(box.zoom.wheelModifiers, lmb.Modifiers.Ctrl | lmb.Modifiers.Alt)
        with self.assertRaises(ValueError):
            box.zoom.panAxis = 7
        box.backgroundColor = lmb.Color.fromHex(0x102030)
        self.assertEqual(box.backgroundColor, lmb.Color(0x10, 0x20, 0x30, 255))
        box.checkerSize = 0
        self.assertEqual(box.checkerSize, 1)

    def test_wheel_zooms_toward_the_cursor(self):
        box = make_box()
        box.layers.add().setImage(50, 40, solid(50, 40, 255, 0, 0))
        before = box.zoom.widgetToImage(37, 21)
        self.assertTrue(box.processWheel(37, 21, 2))
        self.assertAlmostEqual(box.zoom.factor, 1.25 ** 2)
        after = box.zoom.widgetToImage(37, 21)
        self.assertAlmostEqual(before[0], after[0])
        self.assertAlmostEqual(before[1], after[1])
        box.zoom.wheelModifiers = lmb.Modifiers.Ctrl
        self.assertFalse(box.processWheel(37, 21, 1))
        self.assertTrue(box.processWheel(37, 21, 1, lmb.Modifiers.Ctrl))

    def test_pan_by_dragging(self):
        box = make_box()
        box.layers.add().setImage(50, 40, solid(50, 40, 0, 255, 0))
        self.assertTrue(box.processMousePress(10, 10))
        self.assertIs(box.cursor(), lmb.CursorShape.ClosedHand)
        box.processMouseMove(25, 4)
        box.processMouseRelease(25, 4)
        self.assertEqual((box.zoom.offsetX, box.zoom.offsetY), (15.0, -6.0))
        box.zoom.panAxis = lmb.PanAxis.VerticalOnly
        box.processMousePress(0, 0)
        box.processMouseMove(10, 10)
        box.processMouseRelease(10, 10)
        self.assertEqual((box.zoom.offsetX, box.zoom.offsetY), (15.0, 4.0))

    def test_fit_waits_for_the_viewport(self):
        box = lmb.LoupeMediaBox()
        box.layers.add().setImage(50, 40, solid(50, 40, 1, 2, 3))
        self.assertEqual(box.zoom.factor, 1.0)
        box.setViewportSize(100, 100)
        self.assertAlmostEqual(box.zoom.factor, 2.0)

    def test_color_profiles(self):
        here = os.path.dirname(os.path.abspath(__file__))
        data = os.path.join(here, "..", "data", "icc")
        p3 = lmb.ColorProfile.displayP3()
        self.assertEqual(p3.description, "Display P3")
        self.assertEqual(p3.colorModel, lmb.ColorModel.Rgb)
        self.assertTrue(p3.canBeOutput())
        with self.assertRaises(ValueError):
            lmb.ColorProfile(b"not a profile")
        box = make_box((64, 48))
        self.assertEqual(box.document.colorProfile, lmb.ColorProfile.srgb())
        layer = box.layers.add()
        self.assertTrue(layer.load(os.path.join(data, "embedded_adobe.png")))
        self.assertEqual(layer.colorProfile.description, "lmb test Adobe RGB")
        self.assertTrue(layer.colorManaged)
        layer.colorManaged = False
        self.assertFalse(layer.colorManaged)
        box.document.colorProfile = p3
        self.assertEqual(box.document.colorProfile, p3)
        with self.assertRaises(ValueError):
            box.document.colorProfile = lmb.ColorProfile.load(os.path.join(data, "lut16_lab.icc"))
        self.assertIsNone(box.displayProfile)
        box.displayProfile = lmb.ColorProfile.adobeRgb()
        self.assertEqual(box.displayProfile.description, "Adobe RGB (1998) compatible")
        layer.colorProfile = None
        self.assertIsNone(layer.colorProfile)
        px = bytearray([0, 0, 255, 255])  # sRGB red, BGRA
        lmb.convertColors(px, 1, 1, 4, None, p3)
        self.assertTrue(200 < px[2] < 255 and px[1] > 20)

    def test_paged_image_loader(self):
        class Paged(lmb.ImageLoader):
            name = "PYPAGED"
            extensions = (".pyp",)

            def canLoad(self, data):
                return data[:4] == b"PYPG"

            def load(self, data):
                return self.loadPage(data, 0)

            def pageCount(self, data):
                return data[4]

            def loadPage(self, data, page):
                if page >= data[4]:
                    raise ValueError("no such page")
                return (1, 1, bytes((page * 20, 0, 0, 255)))

        lmb.registerImageLoader(Paged())
        try:
            with tempfile.TemporaryDirectory() as d:
                path = os.path.join(d, "doc.pyp")
                with open(path, "wb") as f:
                    f.write(b"PYPG\x04")
                self.assertEqual(lmb.Layer.pageCount(path), 4)
                layer = make_box().layers.add()
                self.assertTrue(layer.loadPage(path, 2))
                self.assertEqual(layer.page, 2)
                self.assertFalse(layer.loadPage(path, 9))
        finally:
            lmb.resetImageLoaders()

    def test_decode_limits(self):
        before = lmb.decodeLimits()
        self.assertEqual(before.maxPixels, 1 << 28)
        try:
            lmb.setDecodeLimits(lmb.DecodeLimits(1000, 10))
            self.assertEqual(lmb.decodeLimits(), lmb.DecodeLimits(1000, 1000))
        finally:
            lmb.setDecodeLimits(before)
        self.assertEqual(lmb.decodeLimits(), before)

    def test_image_loaders(self):
        class Lmbx(lmb.ImageLoader):
            name = "LMBX"
            extensions = (".lmbx",)

            def canLoad(self, data):
                return data[:4] == b"LMBX"

            def load(self, data):
                if len(data) < 6:
                    raise ValueError("lmbx: too short")
                return data[4], data[5], data[6:]

        self.assertEqual(lmb.imageLoaders()[0], "PNG")
        lmb.registerImageLoader(Lmbx())
        try:
            self.assertEqual(lmb.imageLoaders()[0], "LMBX")
            box = make_box()
            layer = box.layers.add()
            self.assertTrue(layer.loadFromMemory(b"LMBX\x01\x01" + bytes([10, 20, 30, 255])))
            self.assertEqual(layer.size(), (1, 1))
            self.assertEqual(layer.image().data[:4], bytes([30, 20, 10, 255]))  # BGRA
            self.assertFalse(layer.loadFromMemory(b"LMBX"))
            self.assertEqual(layer.errorMessage(), "lmbx: too short")
            self.assertTrue(lmb.unregisterImageLoader("LMBX"))
            self.assertFalse(layer.loadFromMemory(b"LMBX\x01\x01" + bytes(4)))
        finally:
            lmb.resetImageLoaders()
        self.assertEqual(len(lmb.imageLoaders()), 15)

    def test_animated_image_loader(self):
        class Anim(lmb.ImageLoader):
            name = "ANIM"

            def canLoad(self, data):
                return data[:4] == b"ANIM"

            def loadFrames(self, data):
                return [(1, 1, bytes([v, v, v, 255]), 200) for v in (0, 100, 200)]

        lmb.registerImageLoader(Anim())
        try:
            box = make_box()
            layer = box.layers.add()
            self.assertTrue(layer.loadFromMemory(b"ANIM"))
            self.assertTrue(layer.isMedia())
            self.assertAlmostEqual(layer.mediaDuration(), 0.6)
        finally:
            lmb.resetImageLoaders()

    def test_layers_move_up_and_down(self):
        box = make_box()
        for name in "abc":
            box.layers.add().name = name
        self.assertTrue(box.layers.moveUp(0))
        self.assertEqual([box.layers[i].name for i in range(3)], ["b", "a", "c"])
        self.assertFalse(box.layers.moveUp(2))
        self.assertFalse(box.layers.moveDown(0))
        self.assertTrue(box.layers.moveDown(2))
        self.assertEqual([box.layers[i].name for i in range(3)], ["b", "c", "a"])
        with self.assertRaises(IndexError):
            box.layers.moveUp(3)

    def test_pages(self):
        box = make_box()
        pages = Path(__file__).resolve().parents[1] / "data" / "tiff_ext" / "pages.tif"
        self.assertEqual(lmb.Layer.pageCount(pages), 3)
        layer = box.layers.add()
        self.assertTrue(layer.loadPage(pages, 2))
        self.assertEqual(layer.page, 2)

    def test_add_layered_psd(self):
        box = make_box()
        data = Path(__file__).resolve().parents[1] / "data" / "psd_layers"
        warnings = []
        root = box.layers.addLayered(data / "layers8.psd", warnings)
        self.assertTrue(root.isGroup())
        self.assertEqual(root.children.count(), 7)
        self.assertEqual(root.children[4].children[0].name, "Ébène ✓")
        self.assertTrue(any("levl" in w for w in warnings))
        with self.assertRaises(OSError):
            box.layers.addLayered(data / "missing.psd")

    def test_save_animation(self):
        box = make_box()
        box.layers.add().setImage(20, 10, solid(20, 10, 255, 0, 0))
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "a.gif")
            box.saveAnimation(out, loops=-1)
            with open(out, "rb") as f:
                self.assertEqual(f.read(6), b"GIF89a")
        with self.assertRaises(OSError):
            lmb.LoupeMediaBox().saveAnimation(os.path.join(tempfile.gettempdir(), "never.gif"))

    def test_partial_rendering_switch(self):
        box = make_box()
        self.assertTrue(box.partialRendering)
        box.partialRendering = False
        self.assertFalse(box.partialRendering)

    def test_pan_limit(self):
        box = make_box()
        box.layers.add().setImage(50, 40, solid(50, 40, 1, 2, 3))
        self.assertEqual(box.zoom.panLimit, lmb.PanLimit.None_)
        box.zoom.panLimit = lmb.PanLimit.Visible
        box.zoom.panLimitMargin = 10
        box.zoom.offsetX = -1000
        self.assertAlmostEqual(box.zoom.offsetX, 10 - 50)
        box.zoom.panLimit = lmb.PanLimit.Center
        self.assertAlmostEqual(box.zoom.offsetX, (200 - 50) / 2)

    def test_downscale_filter(self):
        box = make_box()
        self.assertEqual(box.zoom.downscaleFilter, lmb.DownscaleFilter.Mipmap)
        box.zoom.downscaleFilter = lmb.DownscaleFilter.Lanczos
        self.assertEqual(box.zoom.downscaleFilter, lmb.DownscaleFilter.Lanczos)
        with self.assertRaises(ValueError):
            box.zoom.downscaleFilter = 7

    def test_auto_fit_keeps_the_fit_on_resizes(self):
        box = make_box()
        box.layers.add().setImage(50, 40, solid(50, 40, 1, 2, 3))
        box.zoom.zoomFit()
        self.assertAlmostEqual(box.zoom.factor, 2.5)
        self.assertFalse(box.zoom.autoFit)
        box.zoom.autoFit = True
        box.setViewportSize(400, 400)
        self.assertAlmostEqual(box.zoom.factor, 8.0)
        box.zoom.zoomIn()  # zooming ends it
        f = box.zoom.factor
        box.setViewportSize(100, 100)
        self.assertAlmostEqual(box.zoom.factor, f)

    def test_layers_identity_order_and_events(self):
        box = make_box()
        log = []
        box.onLayerAdd.connect(lambda l: log.append(("add", l.name)))
        box.onLayerRemove.connect(lambda l: log.append(("remove", l.name)))
        box.onLayerReorder.connect(lambda l: log.append(("reorder", l.name)))
        box.onLayerVisibilityChange.connect(lambda l: log.append(("visible", l.visible)))
        a = box.layers.add()
        a.name = "a"
        b = box.layers.add()
        b.name = "b"
        self.assertIs(box.layers[0], a)
        self.assertIs(box.layers[-1], b)
        self.assertEqual([l.name for l in box.layers], ["a", "b"])
        a.visible = False
        box.layers.move(1, 0)
        self.assertEqual(box.layers.indexOf(b), 0)
        self.assertTrue(box.layers.remove(0))
        self.assertFalse(b.valid)
        with self.assertRaises(RuntimeError):
            b.name
        with self.assertRaises(IndexError):
            box.layers[5]
        self.assertEqual(log, [("add", ""), ("add", ""), ("visible", False), ("reorder", "b"), ("remove", "b")])

    def test_load_fixture_matches_expected_pixels(self):
        box = make_box()
        layer = box.layers.add()
        self.assertTrue(layer.load(DATA / "png" / "rgba8.png"), layer.errorMessage())
        img = layer.image()
        expected = (DATA / "png" / "rgba8.rgba").read_bytes()
        self.assertEqual((img.width, img.height), (13, 11))
        for i in range(0, len(expected), 4):
            r, g, b, a = expected[i:i + 4]
            want = bytes([(b * a + 127) // 255, (g * a + 127) // 255, (r * a + 127) // 255, a])
            self.assertEqual(img.data[i:i + 4], want, f"pixel {i // 4}")

    def test_load_errors(self):
        box = make_box()
        errors = []
        box.onMediaError.connect(lambda l, m: errors.append(m))
        layer = box.layers.add()
        self.assertFalse(layer.load("/no/such/file.png"))
        self.assertTrue(layer.hasError())
        self.assertTrue(layer.errorMessage().startswith("cannot open file"))
        self.assertEqual(errors, [layer.errorMessage()])
        self.assertFalse(layer.loadFromMemory(b"not an image"))
        self.assertIn(layer.errorMessage(), ("unsupported image or media format", "unsupported image format"))

    def test_load_video_from_memory(self):
        video = (DATA / "video" / "frames_h264.mp4").read_bytes()
        import io
        for source in (video, bytearray(video), memoryview(video), io.BytesIO(video)):
            box = make_box()
            layer = box.layers.add()
            ok = layer.loadFromMemory(source)
            if not ok and layer.errorMessage() == "ffmpeg not found":
                self.skipTest("no FFmpeg")
            self.assertTrue(ok, layer.errorMessage())
            self.assertTrue(layer.isMedia())
            self.assertEqual(tuple(layer.size()), (64, 48))
            self.assertAlmostEqual(layer.mediaDuration(), 2.0, delta=0.05)
            if isinstance(source, io.BytesIO):
                self.assertEqual(source.tell(), len(video))  # read to the end
                source.write(b"")  # (the buffer is free again)
        # file objects from their position on: an image after a prefix, and an open file
        png = (DATA / "png" / "gray1_37x5.png").read_bytes()
        f = io.BytesIO(b"junk" + png)
        f.seek(4)
        layer = make_box().layers.add()
        self.assertTrue(layer.loadFromMemory(f), layer.errorMessage())
        self.assertEqual(layer.size()[0], 37)
        with open(DATA / "video" / "frames_h264.mp4", "rb") as fh:
            layer = make_box().layers.add()
            self.assertTrue(layer.loadFromMemory(fh), layer.errorMessage())
            self.assertTrue(layer.isMedia())

    def test_render_and_composite(self):
        box = make_box((6, 5))
        box.backgroundColor = lmb.Color.fromHex(0x0000FF)
        box.layers.add().setImage(4, 3, solid(4, 3, 255, 0, 0))
        img = box.renderToImage()
        self.assertEqual((img.width, img.height), (6, 5))
        self.assertEqual(img.data[0:4], bytes([0, 0, 255, 255]))           # red (BGRA)
        self.assertEqual(img.data[4 * 5:4 * 5 + 4], bytes([255, 0, 0, 255]))  # background blue
        comp = box.composite()
        self.assertEqual((comp.width, comp.height), (4, 3))

    def test_layer_adjustments(self):
        box = make_box((4, 3))
        layer = box.layers.add()
        layer.setImage(4, 3, solid(4, 3, 100, 100, 100))
        events = []
        box.onLayerAdjustmentChange.connect(lambda l: events.append(l))
        adj = layer.adjustments
        self.assertTrue(adj.enabled)
        self.assertFalse(adj.isActive())
        adj.brightness = 0.2
        adj.brightness = 0.2  # unchanged: no event
        self.assertEqual(events, [layer])
        self.assertTrue(adj.isActive())
        self.assertEqual(box.composite().data[0:4], bytes([151, 151, 151, 255]))
        self.assertEqual(layer.image().data[0:4], bytes([100, 100, 100, 255]))  # non-destructive
        adj.hue = 270
        self.assertEqual(adj.hue, -90.0)
        adj.threshold = True
        self.assertIs(adj.threshold, True)
        self.assertEqual(box.composite().data[0:4], bytes([255, 255, 255, 255]))
        adj.enabled = False
        self.assertEqual(box.composite().data[0:4], bytes([100, 100, 100, 255]))
        adj.enabled = True
        adj.reset()
        self.assertFalse(adj.isActive())
        self.assertEqual(adj.contrast, 1.0)
        adj.sharpen = 9
        self.assertEqual(adj.sharpen, 5.0)
        adj.grainVariance = 16
        self.assertTrue(adj.isActive())
        adj.reset()
        # rotation
        rotations = []
        box.onLayerRotationChange.connect(lambda l: rotations.append(l.rotation))
        layer.setImage(4, 2, solid(4, 2, 1, 2, 3))
        layer.rotation = lmb.Rotation.Rotate90
        self.assertEqual(rotations, [lmb.Rotation.Rotate90])
        self.assertEqual(layer.size(), (2, 4))
        # a layer's turn leaves the document: the picture keeps its size
        self.assertEqual((box.composite().width, box.composite().height), box.document.size())
        # saving without the adjustments
        adj.brightness = 0.5
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "raw.png")
            box.save(path, withAdjustments=False)
            other = make_box()
            back = other.layers.add()
            self.assertTrue(back.load(path))
            self.assertEqual(back.image().data[0:4], bytes([3, 2, 1, 255]))
            layer.save(path)
            back.load(path)
            self.assertNotEqual(back.image().data[0:4], bytes([3, 2, 1, 255]))
        adj.motionDeblur = 3
        self.assertEqual(adj.motionDeblur, 1.0)
        adj.shadows = 2
        self.assertEqual(adj.shadows, 1.0)
        adj.reset()
        # the enhanced upscaling (on by default; Nearest stays pixel-exact)
        self.assertTrue(box.zoom.enhancedUpscaling)
        box.zoom.enhancedUpscaling = False
        self.assertFalse(box.zoom.enhancedUpscaling)

    def test_document(self):
        box = make_box((40, 30))
        sizes = []
        box.onDocumentSizeChange.connect(lambda w, h: sizes.append((w, h)))
        self.assertFalse(box.document.isDefined())
        box.layers.add().setImage(6, 4, solid(6, 4, 1, 2, 3))
        box.layers.add().setImage(9, 9, solid(9, 9, 1, 2, 3))
        self.assertEqual(box.document.size(), (6, 4))
        self.assertTrue(box.document.isAutomatic())
        box.document.width = 12
        self.assertEqual((box.document.width, box.document.height), (12, 4))
        self.assertFalse(box.document.isAutomatic())
        self.assertEqual((box.composite().width, box.composite().height), (12, 4))
        box.document.turn(1)
        self.assertEqual(box.document.size(), (4, 12))
        box.document.channels = 1
        self.assertEqual(box.document.channels, 1)
        box.document.name = "Szene"
        self.assertEqual(box.document.name, "Szene")
        self.assertEqual(sizes, [(6, 4), (12, 4), (4, 12)])

    def test_custom_control_panel(self):
        box = make_box((40, 40))

        class Bar(lmb.CustomControlPanel):
            clicks = 0
            detached = False

            def available(self): return True
            def area(self): return (0, 30, 40, 10)
            def render(self, painter, width, height):
                painter.fill(painter.rect(0, 30, 40, 10), (255, 0, 0))
                self.textWidth = lmb.Painter.textWidth("12", 10)
            def mousePress(self, x, y, button, modifiers):
                if y < 30:
                    return False
                self.clicks += 1
                return True
            def detach(self):
                self.detached = True
                super().detach()

        bar = Bar()
        box.controlPanel.setImplementation(bar)
        self.assertIs(box.controlPanel.implementation(), bar)
        self.assertIs(bar.box, box)
        img = box.renderToImage()
        o = (35 * 40 + 20) * 4
        self.assertEqual(tuple(img.data[o:o + 4]), (0, 0, 255, 255))  # BGRA: red
        self.assertGreater(bar.textWidth, 0)
        self.assertTrue(box.processMousePress(10, 35))
        self.assertEqual(bar.clicks, 1)
        box.controlPanel.setImplementation(None)
        self.assertTrue(bar.detached)
        self.assertIsNone(box.controlPanel.implementation())

    def test_time_range_selection(self):
        box = make_box()
        cp = box.controlPanel
        seen = []
        box.onTimeRangeSelect.connect(seen.append)
        cp.addTimeRange(0.0, 1.0)
        cp.addTimeRange(2.0, 3.0)
        cp.selectedTimeRange = 1
        cp.playSelectedTimeRangeOnly = True
        self.assertEqual(cp.selectedTimeRange, 1)
        self.assertTrue(cp.playSelectedTimeRangeOnly)
        self.assertTrue(cp.removeSelectedTimeRange())
        self.assertEqual(cp.selectedTimeRange, -1)
        self.assertTrue(cp.selectNextTimeRange())
        self.assertEqual(seen, [1, -1, 0])
        self.assertEqual(int(lmb.HotkeyAction.ToggleSelectedTimeRangeOnly), 30)
        self.assertTrue(cp.hoverPreview)
        cp.hoverPreview = False
        self.assertFalse(cp.hoverPreview)
        self.assertFalse(cp.hoverPreviewExact)
        cp.hoverPreviewExact = True
        self.assertTrue(cp.hoverPreviewExact)
        cp.hoverPreviewWidth = 200
        self.assertEqual(cp.hoverPreviewWidth, 200)

    def test_editing_hooks(self):
        box = make_box((100, 100))
        layer = box.layers.add()
        layer.setImage(4, 4, solid(4, 4, 10, 20, 30))
        changes, edits = [], []
        box.onLayerPixelsChange.connect(lambda l, r: changes.append(r))
        with layer.lockPixels() as px:
            self.assertEqual((px.width, px.height, px.stride), (4, 4, 16))
            px.buffer[0:4] = bytes([0, 0, 255, 255])   # BGRA: red at (0, 0)
            px.changed(0, 0, 1, 1)
        self.assertEqual(changes, [(0, 0, 1, 1)])
        self.assertTrue(layer.pixelsModified())
        self.assertEqual(tuple(box.composite().data[0:4]), (0, 0, 255, 255))
        snap = layer.copyRegion(0, 0, 2, 2)
        self.assertEqual((snap.width, snap.height), (2, 2))
        with layer.lockPixels() as px:
            px.buffer[0:4] = bytes([9, 9, 9, 255])
            px.changed(0, 0, 1, 1)
        self.assertTrue(layer.pasteRegion(snap, 0, 0))   # undo
        self.assertEqual(tuple(box.composite().data[0:4]), (0, 0, 255, 255))
        layer.editLocked = True
        self.assertIsNone(layer.lockPixels())
        layer.editLocked = False
        # edit events in image coordinates
        box.zoom.factor = 10.0
        box.zoom.offsetX = 0.0
        box.zoom.offsetY = 0.0
        box.editing.enabled = True
        box.onEditPress.connect(edits.append)
        box.onDoubleClick.connect(edits.append)
        self.assertTrue(box.processMousePress(25, 35))
        box.processMouseRelease(25, 35)
        self.assertEqual((edits[0].x, edits[0].y, edits[0].imageX), (2, 3, 2.5))
        box.editing.pixelGrid = True
        box.editing.brushCursor = True
        box.editing.brushRadius = 3
        box.editing.pixelGridColor = (1, 2, 3, 4)
        self.assertEqual(tuple(box.editing.pixelGridColor), (1, 2, 3, 4))
        self.assertEqual(box.editing.brushRadius, 3)
        self.assertTrue(box.editing.pixelGrid and box.editing.brushCursor)
        box.editing.setBrushStamp(bytes([0, 1, 0, 1, 1, 1, 0, 1, 0]), 3, 3)
        box.editing.setBrushStamp(None)
        box.doubleClickAction = lmb.DoubleClickAction.Fit
        box.processMouseDoubleClick(25, 35)
        self.assertEqual(len(edits), 2)
        self.assertEqual(box.doubleClickAction, lmb.DoubleClickAction.Fit)

    def test_overlays(self):
        box = make_box((40, 30))
        box.layers.add().setImage(4, 3, solid(4, 3, 100, 100, 100))
        box.zoom.factor = 10.0
        box.zoom.offsetX = 0.0
        box.zoom.offsetY = 0.0
        o = box.overlays.add()
        o.fillColor = (0, 0, 200)
        o.strokeWidth = 0
        o.setRect(1, 1, 2, 1)       # widget 10 .. 30 x 10 .. 20
        self.assertEqual(len(box.overlays), 1)
        self.assertEqual(tuple(o.fillColor), (0, 0, 200, 255))
        o.blinkInterval = 0.5
        self.assertEqual(o.blinkInterval, 0.5)
        o.restartBlink()
        o.blinkInterval = 0
        img = box.renderToImage()
        p = (15 * 40 + 20) * 4
        self.assertEqual(tuple(img.data[p:p + 4]), (200, 0, 0, 255))  # BGRA
        calls = []
        box.onDrawOverlay.connect(lambda painter: (calls.append(1), painter.fill(painter.rect(0, 0, 5, 5), (1, 2, 3))))
        img = box.renderToImage()
        self.assertEqual(calls, [1])
        self.assertEqual(tuple(img.data[0:4]), (3, 2, 1, 255))
        self.assertTrue(box.overlays.remove(o))
        self.assertEqual(len(box.overlays), 0)

    def test_docks_all_hidden(self):
        box = make_box((400, 300))
        box.docks.left.enabled = True
        self.assertFalse(box.docks.allHidden)
        box.docks.toggleAll()
        self.assertTrue(box.docks.allHidden)
        box.docks.allHidden = False
        self.assertFalse(box.docks.allHidden)
        self.assertEqual(int(lmb.HotkeyAction.ToggleDocks), 24)

    def test_layer_transform(self):
        box = make_box((40, 30))
        box.document.setSize(20, 10)
        layer = box.layers.add()
        layer.setImage(4, 2, solid(4, 2, 200, 10, 10))
        changes = []
        box.onLayerTransformChange.connect(lambda l: changes.append(l))
        layer.transform.x = 10
        layer.transform.scaleX = 2
        layer.transform.flipHorizontal = True
        self.assertEqual(len(changes), 3)
        self.assertEqual(layer.transform.bounds(), (10.0, 0.0, 8.0, 2.0))
        self.assertTrue(layer.transform.flipHorizontal)
        x, y = layer.transform.mapFromDocument(*layer.transform.mapToDocument(1.5, 0.5))
        self.assertAlmostEqual(x, 1.5)
        layer.transform.reset()
        self.assertTrue(layer.transform.isIdentity())

    def test_document_file(self):
        import os
        import tempfile
        box = make_box((40, 30))
        box.layers.add().setImage(6, 4, solid(6, 4, 9, 8, 7))
        box.markers.add(2.5, 1.5)
        box.controlPanel.addTimeRange(0.5, 1.0)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "work.lmb")
            box.document.save(path)
            self.assertEqual(box.document.revision(), 1)
            other = make_box((40, 30))
            self.assertEqual(other.document.load(path), [])
            self.assertEqual(other.document.size(), (6, 4))
            self.assertEqual(len(other.layers), 1)
            self.assertEqual(other.markers[0].x, 2.5)
            self.assertEqual(other.controlPanel.timeRangeCount(), 1)
            with self.assertRaises(OSError):
                other.document.load(os.path.join(d, "missing.lmb"))

    def test_document_description(self):
        import os
        import tempfile
        box = make_box((40, 30))
        with tempfile.TemporaryDirectory() as d:
            box.layers.add().setImage(6, 4, solid(6, 4, 9, 8, 7))
            box.layers[0].save(os.path.join(d, "a.png"))
            warnings = box.document.loadDescription(
                {"document": {"name": "Card"},
                 "layers": [{"source": "a.png", "opacity": 0.5, "style": {"stroke": {"enabled": True}}},
                            {"source": "missing.png"}]}, d)
            self.assertEqual(len(warnings), 1)
            self.assertEqual(box.document.name, "Card")
            self.assertEqual(len(box.layers), 2)
            self.assertEqual(box.layers[0].opacity, 0.5)
            text = box.document.description(d)
            self.assertIn('"a.png"', text)
            with self.assertRaises(ValueError):
                box.document.loadDescription("[1,", d)

    def test_save_png_round_trip(self):
        box = make_box()
        box.layers.add().setImage(3, 2, solid(3, 2, 10, 200, 30))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "out_äöü.png")
            box.save(path)
            other = make_box()
            layer = other.layers.add()
            self.assertTrue(layer.load(path), layer.errorMessage())
            self.assertEqual(layer.image().data, box.composite().data)
        with self.assertRaises(OSError):
            lmb.LoupeMediaBox().save("/tmp/nothing.png")
        with self.assertRaises(OSError):
            box.save("/tmp/unknown.xyz")

    def test_before_events_cancel(self):
        box = make_box()
        layer = box.layers.add()
        layer.setImage(10, 10, solid(10, 10, 1, 1, 1))
        box.onBeforeZoomChange.connect(lambda f, c: c.cancel() if f > 2 else None)
        box.zoom.zoomTo(1.5)
        box.zoom.zoomTo(3)
        self.assertEqual(box.zoom.factor, 1.5)

        seen = []
        box.onBeforeLayerRemove.connect(lambda l, c: (seen.append(l), c.cancel()))
        self.assertFalse(box.layers.remove(0))
        self.assertEqual(seen, [layer])
        self.assertTrue(layer.valid)

        box.onBeforeLayerVisibilityChange.connect(lambda l, v, c: c.cancel())
        layer.visible = False
        self.assertTrue(layer.visible)

        box.onBeforeMediaLoad.connect(lambda l, p, c: c.cancel() if "forbidden" in p else None)
        self.assertFalse(layer.load("/forbidden.png"))
        self.assertFalse(layer.hasError())

        other = box.layers.add()
        box.onBeforeLayerReorder.connect(lambda l, to, c: c.cancel())
        self.assertFalse(box.layers.move(1, 0))
        self.assertIs(box.layers[1], other)

    def test_exception_in_slot_does_not_crash(self):
        box = make_box()
        box.layers.add().setImage(4, 4, solid(4, 4, 1, 1, 1))
        box.onBeforeZoomChange.connect(lambda f, c: 1 / 0)
        import contextlib
        import io
        with contextlib.redirect_stderr(io.StringIO()):
            box.zoom.zoomIn()  # the traceback is printed, the zoom still happens
        self.assertAlmostEqual(box.zoom.factor, 1.25)

    def test_blend_mode(self):
        box = make_box((1, 1))
        box.layers.add().setImage(1, 1, solid(1, 1, 100, 200, 250))
        top = box.layers.add()
        top.setImage(1, 1, solid(1, 1, 200, 100, 50))
        styles = []
        box.onLayerStyleChange.connect(lambda l: styles.append(l.blendMode))
        top.blendMode = lmb.BlendMode.Darken
        self.assertEqual(box.renderToImage().data[:3], bytes([50, 100, 100]))  # BGR of min()
        self.assertEqual(styles, [lmb.BlendMode.Darken])
        with self.assertRaises(ValueError):
            top.blendMode = 99

    def test_groups(self):
        box = make_box((1, 1))
        base = box.layers.add()
        base.setImage(1, 1, solid(1, 1, 255, 0, 0))
        fx = box.layers.addGroup("Effects")
        self.assertTrue(fx.isGroup())
        v = fx.children.add()
        v.name = "Vignette"
        v.setImage(1, 1, solid(1, 1, 0, 0, 255))
        self.assertIs(v.parent, fx)
        self.assertIsNone(fx.parent)
        self.assertEqual(v.path(), "Effects/Vignette")
        self.assertIs(box.layers.find("Effects/Vignette"), v)
        self.assertIs(fx.children[0], v)
        with self.assertRaises(TypeError):
            base.children
        self.assertEqual(box.renderToImage().data[:3], bytes([255, 0, 0]))  # blue on top (BGR)
        fx.visible = False
        self.assertEqual(box.renderToImage().data[:3], bytes([0, 0, 255]))  # red
        fx.visible = True
        self.assertTrue(v.moveTo(box.layers, 0))
        self.assertIsNone(v.parent)
        self.assertEqual(v.index(), 0)
        self.assertFalse(fx.moveTo(fx.children, 0))
        v.blendScope = lmb.BlendScope.BelowOnly
        self.assertIs(v.blendScope, lmb.BlendScope.BelowOnly)
        # removing a group invalidates its children too
        w = fx.children.add()
        box.layers.remove(box.layers.indexOf(fx))
        self.assertFalse(w.valid)

    def test_masks(self):
        box = make_box((4, 1))
        box.transparencyBackground = lmb.TransparencyBackground.SolidColor
        box.transparencyColor = lmb.Color(0, 0, 0)
        layer = box.layers.add()
        layer.setImage(4, 1, solid(4, 1, 255, 255, 255))
        self.assertTrue(layer.setMaskGray(4, 1, [255, 128, 0, 255]))
        reds = [box.renderToImage().data[i * 4 + 2] for i in range(4)]
        self.assertEqual(reds[0], 255)
        self.assertAlmostEqual(reds[1], 128, delta=1)
        self.assertEqual(reds[2], 0)
        layer.clearMask()
        self.assertTrue(layer.setVectorMask(lmb.VectorPath().addRect(0, 0, 2, 1)))
        self.assertTrue(layer.hasVectorMask())
        data = box.renderToImage().data
        self.assertEqual((data[2], data[14]), (255, 0))
        layer.maskInverted = True
        data = box.renderToImage().data
        self.assertEqual((data[2], data[14]), (0, 255))
        layer.maskEnabled = False
        self.assertFalse(layer.maskEnabled)

    def test_tags_and_layer_save(self):
        box = make_box()
        a = box.layers.add()
        a.setImage(2, 2, solid(2, 2, 10, 20, 30))
        g = box.layers.addGroup("G")
        b = g.children.add()
        self.assertTrue(a.addTag("overlay"))
        self.assertFalse(a.addTag("overlay"))
        b.addTag("overlay")
        self.assertEqual(a.tags, ["overlay"])
        self.assertEqual(box.layers.findByTag("overlay"), [a, b])
        self.assertTrue(a.removeTag("overlay"))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "layer.bmp")
            a.save(path)
            self.assertTrue(os.path.getsize(path) > 0)
            with self.assertRaises(OSError):
                b.save(os.path.join(d, "empty.png"))

    def test_messages(self):
        box = make_box()
        layer = box.layers.add()
        layer.name = "clip.mp4"
        self.assertEqual(box.messages(), [])
        layer.load("/nope/clip.mp4")
        self.assertEqual(len(box.messages()), 1)
        self.assertTrue(box.messages()[0].startswith("clip.mp4: cannot open file"))
        box.showMessages = False
        self.assertEqual(box.messages(), [])

    def test_signal_disconnect(self):
        box = make_box()
        box.layers.add().setImage(10, 10, solid(10, 10, 1, 1, 1))
        calls = []
        c = box.onZoomChange.connect(calls.append)
        box.zoom.zoomIn()
        c.disconnect()
        self.assertFalse(c.connected)
        box.zoom.zoomIn()
        self.assertEqual(len(calls), 1)

    def test_box_can_be_closed_and_collected(self):
        box = make_box()
        layer = box.layers.add()
        box.close()
        self.assertFalse(layer.valid)
        import gc
        import weakref
        ref = weakref.ref(make_box())
        gc.collect()
        self.assertIsNone(ref())


class PanelTests(unittest.TestCase):
    def test_panel_properties_fullscreen_and_events(self):
        box = lmb.LoupeMediaBox()
        shown, fullscreen = [], []
        box.onControlPanelVisibilityChange.connect(shown.append)
        box.onFullscreenChange.connect(fullscreen.append)
        box.setViewportSize(800, 600)
        box.setDevicePixelRatio(1.5)
        self.assertEqual(box.devicePixelRatio(), 1.5)
        self.assertFalse(box.controlPanel.isShown())
        self.assertTrue(box.layers.add().load(DATA / "gif" / "anim_keep.gif"))
        self.assertTrue(box.controlPanel.isShown())
        self.assertEqual(shown, [True])
        self.assertTrue(box.controlPanel.enabled and box.controlPanel.autoHide)
        box.controlPanel.opacity = 0.5
        self.assertAlmostEqual(box.controlPanel.opacity, 0.5)
        box.controlPanel.autoHideDelay = 4.0
        self.assertAlmostEqual(box.controlPanel.autoHideDelay, 4.0)
        self.assertFalse(box.controlPanel.hasAudio())
        # keyboard: Tab into the panel, through it, Escape out
        box.processFocusIn(lmb.FocusReason.Tab)
        self.assertTrue(box.wantsKey(lmb.Key.Tab))
        self.assertTrue(box.processKeyPress(lmb.Key.Tab))
        self.assertTrue(box.processKeyPress(lmb.Key.Tab, lmb.Modifiers.Shift))
        self.assertTrue(box.processKeyPress(lmb.Key.Space))  # the timeline: play / pause
        self.assertTrue(box.controlPanel.isPlaying())
        box.controlPanel.pause()
        self.assertTrue(box.processKeyPress(lmb.Key.Escape))
        self.assertFalse(box.processKeyPress(lmb.Key.Tab))
        self.assertFalse(box.processKeyPress(lmb.Key.A))
        self.assertEqual(int(lmb.Key.F5), 304)
        box.controlPanel.allowSpeedChange = False
        self.assertFalse(box.controlPanel.allowSpeedChange)
        box.allowFullscreen = False
        self.assertFalse(box.allowFullscreen)
        # hardware decoding: off by default (nothing decoded here: the GPU stays untouched)
        self.assertEqual(box.hardwareDecoding, lmb.HardwareDecoding.Off)
        box.hardwareDecoding = lmb.HardwareDecoding.Vaapi
        self.assertEqual(box.hardwareDecoding, lmb.HardwareDecoding.Vaapi)
        box.hardwareDecoding = lmb.HardwareDecoding.Off
        self.assertFalse(box.layers.add().isHardwareDecoded())
        box.allowFullscreen = True
        box.controlPanel.enabled = False
        self.assertEqual(shown, [True, False])
        # fullscreen with a veto
        c = box.onBeforeFullscreenChange.connect(lambda on, cancel: cancel.cancel())
        box.enterFullscreen()
        self.assertFalse(box.fullscreen)
        c.disconnect()
        box.toggleFullscreen()
        self.assertTrue(box.fullscreen)
        box.exitFullscreen()
        self.assertEqual(fullscreen, [True, False])


class PlaybackTests(unittest.TestCase):
    def test_animated_gif_plays_on_the_timeline(self):
        import time
        box = lmb.LoupeMediaBox()
        events = []
        box.onPlay.connect(lambda: events.append("play"))
        box.onMediaEnd.connect(lambda: events.append("end"))
        box.onTimeSkip.connect(lambda a, b: events.append(("skip", a, b)))
        layer = box.layers.add()
        self.assertTrue(layer.load(DATA / "gif" / "anim_keep.gif"))
        self.assertTrue(layer.isMedia())
        self.assertAlmostEqual(layer.mediaDuration(), 0.6)
        layer.delay = 0.2
        self.assertAlmostEqual(box.controlPanel.duration, 0.8)
        with self.assertRaises(AttributeError):
            box.controlPanel.duration = 3
        layer.delay = 0.0
        box.controlPanel.currentTime = 0.25
        self.assertIn(("skip", 0.0, 0.25), events)
        box.controlPanel.nextFrame()
        self.assertAlmostEqual(box.controlPanel.currentTime, 0.3)
        index = box.controlPanel.addTimeRange(0.1, None)
        self.assertEqual(box.controlPanel.timeRange(index), lmb.TimeRange(0.1, None))
        box.controlPanel.clearTimeRanges()
        box.controlPanel.speed = 2.0
        box.controlPanel.play()
        self.assertTrue(box.needsTick())
        start = time.monotonic()
        while box.needsTick() and time.monotonic() - start < 3:
            box.tick()
            time.sleep(0.005)
        self.assertEqual(events.count("play"), 1)
        self.assertEqual(events.count("end"), 1)
        self.assertFalse(box.controlPanel.isPlaying())



class MarkerTests(unittest.TestCase):
    def test_markers_api_events_and_mouse(self):
        box = lmb.LoupeMediaBox()
        box.setViewportSize(200, 100)
        box.zoom.fitOnLoad = False
        box.layers.add().setImage(100, 80, solid(100, 80, 128, 128, 128))
        m = box.markers
        self.assertFalse(m.enabled)
        self.assertEqual(m.style, lmb.MarkerStyle.Crosshair)
        self.assertEqual(m.modifiers, lmb.Modifiers.Ctrl)
        log = []
        box.onMarkerAdd.connect(lambda i: log.append(("add", i)))
        box.onMarkerRemove.connect(lambda i: log.append(("remove", i)))
        box.onMarkerMove.connect(lambda i: log.append(("move", i)))
        box.onBeforeMarkerAdd.connect(lambda x, y, c: c.cancel() if x < 0 else None)
        box.onBeforeMarkerMove.connect(lambda i, x, y, c: c.cancel() if x > 1000 else None)
        a = m.add(10, 20)
        self.assertEqual((a.x, a.y), (10.0, 20.0))
        self.assertIsNone(m.add(-1, 5))
        m.add(30, 40)
        m[0].x = 15
        self.assertEqual(m[0].x, 15.0)
        self.assertFalse(m[1].moveTo(5000, 1))
        self.assertEqual(len(m), 2)
        self.assertEqual(m.nearest(29, 39), 1)
        self.assertEqual(m.removeNear(29, 39), 1)
        self.assertEqual(log, [("add", 0), ("add", 1), ("move", 0), ("remove", 1)])
        with self.assertRaises(IndexError):
            m[5]
        m.colorSequence = [lmb.Color(255, 0, 0), lmb.Color(0, 0, 255)]
        m.colorMode = lmb.MarkerColorMode.Sequence
        self.assertEqual(m[0].color(), lmb.Color(255, 0, 0))
        m.style = lmb.MarkerStyle.Dot
        m.size = 9
        self.assertEqual(m.size, 9.0)
        # the mouse (Ctrl+click) once enabled
        self.assertFalse(box.processMousePress(50, 50, lmb.MouseButton.Left, lmb.Modifiers.Ctrl))
        m.enabled = True
        self.assertTrue(box.processMousePress(50, 50, lmb.MouseButton.Left, lmb.Modifiers.Ctrl))
        self.assertEqual(len(m), 2)
        self.assertEqual((m[1].x, m[1].y), (50.0, 50.0))
        m.enterMarkerMode()
        self.assertTrue(m.markerModeActive())
        self.assertTrue(box.processMousePress(52, 48, lmb.MouseButton.Right))
        self.assertEqual(len(m), 1)
        m.removeAll()
        self.assertTrue(m.isEmpty())
        box.close()


    def test_sync_zoom_pan_markers(self):
        def make(w, h):
            box = lmb.LoupeMediaBox()
            box.setViewportSize(200, 100)
            box.layers.add().setImage(w, h, solid(w, h, 128, 128, 128))
            return box
        a, b = make(100, 80), make(200, 160)
        b.syncWith(a)
        self.assertTrue(a.isSynced())
        self.assertEqual(a.syncedBoxes(), [b])
        self.assertEqual(b.sync.mode, lmb.SyncMode.Relative)
        a.zoom.zoomTo(a.zoom.factor * 2)
        self.assertAlmostEqual(b.zoom.factor, a.zoom.factor / 2)
        a.markers.add(10, 20)
        self.assertEqual((b.markers[0].x, b.markers[0].y), (20.0, 40.0))
        b.sync.mode = lmb.SyncMode.Absolute
        a.zoom.zoomTo(3.0)
        self.assertAlmostEqual(b.zoom.factor, 3.0)
        b.sync.markers = False
        a.markers.add(1, 1)
        self.assertEqual(len(b.markers), 1)
        b.unsync()
        self.assertFalse(a.isSynced())
        a.close()
        b.close()


    def test_minimap(self):
        box = lmb.LoupeMediaBox()
        box.setViewportSize(200, 100)
        box.layers.add().setImage(400, 200, solid(400, 200, 30, 90, 200))
        events = []
        box.onMinimapVisibilityChange.connect(events.append)
        self.assertFalse(box.minimap.visible)
        box.showMinimap()
        self.assertEqual(events, [True])
        self.assertFalse(box.minimap.isShown())  # whole image in view
        box.minimap.size = 80                    # (200 doesn't fit into 200x100)
        box.zoom.zoomTo(1.0)
        self.assertTrue(box.minimap.isShown())
        box.minimap.corner = lmb.MinimapCorner.BottomLeft
        self.assertEqual(box.minimap.corner, lmb.MinimapCorner.BottomLeft)
        box.minimap.size = 120
        self.assertEqual(box.minimap.size, 120.0)
        box.toggleMinimap()
        self.assertEqual(events, [True, False])
        box.close()


    def test_hotkeys(self):
        box = lmb.LoupeMediaBox()
        box.setViewportSize(200, 100)
        box.zoom.fitOnLoad = False
        box.layers.add().setImage(100, 80, solid(100, 80, 1, 2, 3))
        h = box.hotkeys
        self.assertTrue(h.enabled)
        self.assertIn(lmb.KeyCombo(lmb.Key.Space, lmb.Modifiers.None_), h.playPause)
        self.assertEqual(h.actionFor(lmb.Key.Plus), lmb.HotkeyAction.ZoomIn)
        self.assertEqual(h.conflicts(), [])
        h.zoomIn = (lmb.Key.Plus, lmb.Modifiers.Ctrl)
        self.assertEqual(h.zoomIn, [lmb.KeyCombo(lmb.Key.Plus, lmb.Modifiers.Ctrl)])
        h.toggleFullscreen = (lmb.Key.F, lmb.Key.F11)   # two keys, not key + modifiers
        self.assertEqual(len(h.toggleFullscreen), 2)
        h.panUp = None
        self.assertEqual(h.panUp, [])
        done = []
        box.onHotkey.connect(done.append)
        box.onBeforeHotkey.connect(lambda a, c: c.cancel() if a == lmb.HotkeyAction.ZoomOut else None)
        self.assertFalse(box.processKeyPress(lmb.Key.Plus))        # now Ctrl+Plus
        self.assertTrue(box.processKeyPress(lmb.Key.Plus, lmb.Modifiers.Ctrl))
        self.assertAlmostEqual(box.zoom.factor, 1.25)
        self.assertTrue(box.processKeyPress(lmb.Key.Minus))          # canceled, but used
        self.assertAlmostEqual(box.zoom.factor, 1.25)
        self.assertEqual(done, [lmb.HotkeyAction.ZoomIn])
        h.zoomFit = lmb.Key.Space
        self.assertEqual(h.conflicts(), [(lmb.KeyCombo(lmb.Key.Space, lmb.Modifiers.None_),
                                          [lmb.HotkeyAction.ZoomFit, lmb.HotkeyAction.PlayPause])])
        self.assertTrue(h.trigger(lmb.HotkeyAction.ToggleMinimap))
        self.assertTrue(box.minimap.visible)
        h.seekStep = 2.5
        self.assertEqual(h.seekStep, 2.5)
        h.resetToDefaults()
        self.assertEqual(h.actionFor(lmb.Key.Space), lmb.HotkeyAction.PlayPause)
        # enhanced still frames (settings; the video path is tested in C++)
        cp = box.controlPanel
        self.assertTrue(cp.stillEnhancement)
        self.assertEqual(cp.stillEnhancementRadius, 0)  # automatic
        cp.stillEnhancementRadius = 5
        self.assertEqual(cp.stillEnhancementRadius, 5)
        cp.stillEnhancement = False
        self.assertFalse(cp.stillEnhancement)
        self.assertFalse(box.layers[0].isStillEnhanced())
        box.close()


    def test_docks(self):
        box = lmb.LoupeMediaBox()
        box.setViewportSize(800, 600)
        box.layers.add().setImage(400, 300, solid(400, 300, 9, 9, 9))
        left = box.docks.left
        self.assertFalse(left.enabled)
        self.assertEqual(left.mode, lmb.DockMode.AutoReveal)
        self.assertIs(box.docks[lmb.DockSide.Left], left)
        events = []
        box.onDockVisibilityChange.connect(lambda s, v: events.append((s, v)))
        geometry = []
        box.onDockGeometryChange.connect(geometry.append)
        left.enabled = True
        left.size = 200
        left.slideTime = 0  # at once
        box.processMouseMove(2, 300)  # the edge
        self.assertTrue(left.isShown())
        self.assertEqual(left.geometry(), (0.0, 0.0, 200.0, 600.0))
        self.assertEqual(events, [(lmb.DockSide.Left, True)])
        self.assertIn(lmb.DockSide.Left, geometry)
        box.processDockHover(lmb.DockSide.Left, True)
        left.mode = lmb.DockMode.Pinned
        self.assertEqual(box.docks.freeArea(), (200.0, 0.0, 600.0, 600.0))
        box.onBeforeDockShow.connect(lambda s, c: c.cancel())
        top = box.docks.top
        top.enabled = True
        top.mode = lmb.DockMode.Hidden
        top.show()  # canceled
        self.assertFalse(top.isShown())
        box.close()


if __name__ == "__main__":
    unittest.main()


class StillHookTest(unittest.TestCase):
    def test_cancel_all_and_provide(self):
        video = os.path.join(DATA, "video", "noisy_static.mp4")
        box = lmb.LoupeMediaBox()
        layer = box.layers.add()
        if not layer.load(video):
            self.skipTest("no FFmpeg")
        seen = {}

        def before(e, cancel):
            seen["id"] = e.id
            seen["merge"] = e.runs(lmb.EnhanceStep.Merge)
            seen["frame"] = e.source()
            seen["region"] = e.visibleRegion
            e.cancelAll()

        box.onBeforeStillEnhance.connect(before)
        box.controlPanel.currentTime = 0.2
        end = time.monotonic() + 5
        while "id" not in seen and time.monotonic() < end:
            box.tick()
            time.sleep(0.005)
        self.assertIn("id", seen)
        self.assertTrue(seen["merge"])
        frame = seen["frame"]
        self.assertEqual((frame.width, frame.height), layer.size())
        data = bytearray(frame.data)
        data[1::4] = bytes([9]) * (len(data) // 4)
        self.assertTrue(box.controlPanel.provideStill(seen["id"], lmb.Image(frame.width, frame.height, bytes(data))))
        end = time.monotonic() + 5
        while box.needsTick() and time.monotonic() < end:
            box.tick()
            time.sleep(0.005)
        self.assertTrue(layer.isStillEnhanced())
        self.assertEqual(layer.image().data[1], 9)

    def test_after_sees_both_and_changes_the_result(self):
        video = os.path.join(DATA, "video", "noisy_static.mp4")
        box = lmb.LoupeMediaBox()
        layer = box.layers.add()
        if not layer.load(video):
            self.skipTest("no FFmpeg")
        seen = {}

        def after(e):
            src, res = e.source(), e.result()
            seen["both"] = src is not None and res is not None and (src.width, src.height) == (res.width, res.height)
            data = bytearray(res.data)
            data[0:4] = bytes([0, 0, 200, 255])
            self.assertTrue(e.setResult(lmb.Image(res.width, res.height, bytes(data))))

        box.onStillEnhance.connect(after)
        box.controlPanel.currentTime = 0.2
        end = time.monotonic() + 10
        while box.needsTick() and time.monotonic() < end:
            box.tick()
            time.sleep(0.005)
        self.assertTrue(seen.get("both"))
        self.assertEqual(layer.image().data[2], 200)


class TextTests(unittest.TestCase):
    """Text layers and the keyboard hooks."""

    def test_text_input(self):
        box = make_box()
        keys, typed = [], []
        box.onEditKey.connect(lambda k, m, r: keys.append((k, m)))
        box.onEditText.connect(typed.append)
        self.assertFalse(box.processTextInput("a"))
        box.editing.textInput = True
        self.assertTrue(box.editing.textInput)
        self.assertTrue(box.processKeyPress(lmb.Key.Left, lmb.Modifiers.Shift))
        self.assertFalse(box.processKeyPress(lmb.Key.Tab))
        self.assertTrue(box.processTextInput("Grüße 😀"))
        self.assertEqual(keys, [(lmb.Key.Left, lmb.Modifiers.Shift)])
        self.assertEqual(typed, ["Grüße 😀"])

    def test_text_layer(self):
        if not lmb.availableFontFamilies():
            self.skipTest("no system fonts")
        box = make_box()
        layer = box.layers.add()
        s = lmb.TextSettings(text="Größe\nab", size=30, color=lmb.Color(200, 0, 0), align=lmb.TextAlign.Center, weight=700)
        layer.setText(s)
        self.assertTrue(layer.isText())
        self.assertEqual(layer.textSettings(), s)
        self.assertEqual(layer.textLength(), len(s.text))  # code points = str indexes
        x0, y0, w, h = layer.textCaret(0)
        self.assertEqual(w, 0)
        self.assertGreater(layer.textCaret(3)[0], x0)
        self.assertGreater(layer.textCaret(7)[1], y0)
        self.assertEqual(layer.textIndexAt(layer.textCaret(3)[0] + 0.1, y0 + h / 2), 3)
        self.assertEqual(len(layer.textRangeRects(2, 7)), 2)
        self.assertEqual((layer.textLineStart(7), layer.textLineEnd(1)), (6, 5))
        img = layer.image()
        self.assertTrue(any(img.data[i + 3] for i in range(0, len(img.data), 4)))
        layer.setText(s.copy(text="x"))
        self.assertEqual(layer.textSettings().text, "x")
        self.assertEqual(layer.textSettings().align, lmb.TextAlign.Center)
        group = box.layers.addGroup("g")
        with self.assertRaises(ValueError):
            group.setText(s)


class LayerStyleTests(unittest.TestCase):
    """Layer styles through the JSON C API."""

    def test_style_round_trip_and_drawing(self):
        box = make_box((120, 120))
        box.document.setSize(120, 120)
        layer = box.layers.add()
        data = bytearray(120 * 120 * 4)
        for y in range(40, 80):
            for x in range(40, 80):
                data[(y * 120 + x) * 4:(y * 120 + x) * 4 + 4] = b"\xff\xff\xff\xff"
        layer.setImage(120, 120, bytes(data))
        style = lmb.LayerStyle()
        self.assertFalse(style.stroke.enabled)
        style.stroke.enabled = True
        style.stroke.size = 4
        style.stroke.color = lmb.Color(0, 0, 255)
        style.dropShadow.contour = [(0, 0), (0.5, 1), (1, 0)]
        style.outerGlow.gradient = [(0.0, lmb.Color(1, 2, 3, 4)), (1.0, lmb.Color(9, 8, 7))]
        style.bevel.style = "PillowEmboss"
        style.patternOverlay.enabled = True
        style.patternOverlay.fill.pattern = lmb.Image(2, 1, b"\x00\x00\xff\xff\xff\x00\x00\xff")
        with self.assertRaises(AttributeError):
            style.stroke.colour = lmb.Color(0, 0, 0)
        layer.setStyle(style)
        back = layer.style()
        self.assertEqual(back.stroke.color, lmb.Color(0, 0, 255, 255))
        self.assertEqual(back.dropShadow.contour, [(0.0, 0.0), (0.5, 1.0), (1.0, 0.0)])
        self.assertEqual(back.outerGlow.gradient[0], (0.0, lmb.Color(1, 2, 3, 4)))
        self.assertEqual(back.bevel.style, "PillowEmboss")
        self.assertEqual(back.patternOverlay.fill.pattern.width, 2)
        style.stroke.pattern.pattern = "Bricks"  # a built-in pattern by name
        layer.setStyle(style)
        self.assertEqual(layer.style().stroke.pattern.pattern, "Bricks")
        img = lmb.Image.load(DATA / "icc" / "embedded_adobe.png")
        self.assertTrue(img is not None and img.width > 0 and len(img.data) == img.width * img.height * 4)
        self.assertIsNone(lmb.Image.load(DATA / "missing.png"))
        img = box.composite()
        px = img.data[(60 * 120 + 38) * 4:(60 * 120 + 38) * 4 + 4]
        self.assertEqual(bytes(px), b"\xff\x00\x00\xff")  # the blue stroke (BGRA)
        box.document.globalLightAngle = 45
        self.assertEqual(box.document.globalLightAngle, 45)
        copy = back.copy()
        copy.stroke.size = 9
        self.assertEqual(back.stroke.size, 4)
        # more of a kind: a second stroke with its own pattern, drawn above
        thin = style.addMore("stroke")
        thin.size = 2
        thin.color = lmb.Color(255, 0, 0)
        thin.fillType = "Pattern"
        thin.pattern.pattern = lmb.Image(1, 1, b"\x00\x00\xff\xff")
        thin.fillType = "Color"
        layer.setStyle(style)
        again = layer.style()
        self.assertEqual(len(again.moreStrokes), 1)
        self.assertEqual(again.moreStrokes[0].size, 2)
        self.assertEqual(again.moreStrokes[0].pattern.pattern.width, 1)
        img = box.composite()
        self.assertEqual(bytes(img.data[(60 * 120 + 39) * 4:(60 * 120 + 39) * 4 + 4]), b"\x00\x00\xff\xff")  # red above blue
        again.moreStrokes = []
        layer.setStyle(again)
        self.assertEqual(layer.style().moreStrokes, [])
        with self.assertRaises(ValueError):
            style.addMore("satin")
