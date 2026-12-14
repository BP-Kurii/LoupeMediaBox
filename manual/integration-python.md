# Python: PySide6 and Tkinter

[← Manual](README.md)

- [Installing](#installing)
- [PySide6 widget](#pyside6-widget)
- [Tkinter widget](#tkinter-widget)
- [The box without a widget](#the-box-without-a-widget)
- [Events](#events)
- [Pixels and numpy](#pixels-and-numpy)
- [Qt Designer for PySide6](#qt-designer-for-pyside6)
- [Type hints](#type-hints)

The Python package `loupemediabox` uses the core library through `ctypes`: no compiler is
needed, and it works with any Python 3.9+. The names are the same as in C++.

## Installing

```bash
pip install loupemediabox                    # from PyPI: Linux x86-64 (glibc 2.38+), Windows x64
pip install "loupemediabox[qt]"              # plus PySide6 for the Qt widget
```

From the source tree:

```bash
python3 tools/python/build_wheel.py          # builds dist/loupemediabox-<version>-py3-none-<platform>.whl
pip install dist/loupemediabox-*.whl
pip install PySide6                          # only for the Qt widget
```

The wheel contains the core library for its platform. From a source tree without
installing, set `PYTHONPATH=adapters/python`; the package then finds the library in
`build/*/bin`. `LMB_CORE_LIBRARY=/path/to/liblmb_core.so` names a library explicitly.

## PySide6 widget

```python
import sys
from PySide6.QtWidgets import QApplication, QMainWindow
import loupemediabox as lmb
from loupemediabox.qt import LoupeMediaBoxWidget

app = QApplication(sys.argv)
win = QMainWindow()
view = LoupeMediaBoxWidget()
win.setCentralWidget(view)

box = view.box                              # the complete API
layer = box.layers.add()
if not layer.load("photo.jpg"):
    print(layer.errorMessage())
box.zoom.panLimit = lmb.PanLimit.Center
box.minimap.visible = True
view.onZoomChange.connect(lambda f: win.statusBar().showMessage(f"{f * 100:.0f} %"))

win.resize(1200, 800)
win.show()
app.exec()
```

- `view.box` is the box; the widget also has `syncWith(other)`, `setDockWidget(side,
  widget)`, `setCustomControlPanel(widget)`, `addLayerFromFile(path)` and
  `LoupeMediaBoxWidget.toQImage(image)`.
- The widget renders straight into a `QImage` and handles HiDPI, keyboard focus, input
  methods and fullscreen (with the window's menu bar on Alt).
- The common events are Qt signals of the widget (`view.onZoomChange`, `view.onLayerAdd`,
  `view.onPlay`, ...), so they work with Qt's connection types.

## Tkinter widget

The same box in Tkinter, without Qt:

```python
import tkinter as tk
from loupemediabox.tk import LoupeMediaBoxWidget

root = tk.Tk()
view = LoupeMediaBoxWidget(root)
view.pack(fill="both", expand=True)
view.box.layers.add().load("video.mp4")
view.box.controlPanel.play()
root.geometry("1000x700")
root.mainloop()
```

`setDockWidget(side, widget)` takes a Tk widget, or a function that creates one inside the
dock (`lambda parent: tk.Listbox(parent)`), and `setCustomControlPanel` the same. Tk shows
the frames as one PhotoImage; for large videos at high frame rates the PySide6 widget is
faster.

`loupemediabox.tk` is not imported by `import loupemediabox`, so applications without Tk
don't load it.

## The box without a widget

```python
import loupemediabox as lmb

box = lmb.LoupeMediaBox()
box.setViewportSize(800, 600)
box.layers.add().load("photo.jpg")
box.zoom.zoomTo(2.0)
img = box.renderToImage()           # lmb.Image: width, height, data (BGRA premultiplied)
box.save("out.png")
```

For a batch job this is all you need: load, adjust, save. `lmb.Image.load(path)` decodes a
picture without a box.

## Events

Every event of the box is a `Signal` with `connect`:

```python
conn = box.onZoomChange.connect(lambda factor: print(factor))
conn.disconnect()

def ask(layer, cancelable):
    if layer.name == "Background":
        cancelable.cancel()          # the layer is not removed
box.onBeforeLayerRemove.connect(ask)

box.onEditPress.connect(lambda e: print(e.x, e.y))
box.onMarkerAdd.connect(lambda m: print(m.index(), m.x, m.y))
```

The arguments are the same as in C++ (see [docs/events.md](../docs/events.md)). All events
come on the thread that uses the box.

## Pixels and numpy

`layer.lockPixels()` gives a `PixelLock` with a writable buffer; numpy can work on it
without copying:

```python
import numpy as np

with layer.lockPixels() as lock:
    a = np.frombuffer(lock.buffer, np.uint8).reshape(lock.height, lock.stride)[:, :lock.width * 4]
    a = a.reshape(lock.height, lock.width, 4)          # B, G, R, A (premultiplied)
    a[..., :3] = 255 - a[..., :3]                       # invert (for opaque pictures)
    lock.changedAll()
```

From numpy into a new layer:

```python
rgba = ...                                   # an (h, w, 4) uint8 array, straight RGBA
bgra = rgba[..., [2, 1, 0, 3]].astype(np.uint16)
bgra[..., :3] = bgra[..., :3] * bgra[..., 3:] // 255   # premultiply
layer = box.layers.add()
layer.setImage(w, h, bgra.astype(np.uint8).tobytes())
```

`layer.loadFromMemory(data)` takes bytes, bytearrays, memoryviews and open binary files, in
any supported format.

## Qt Designer for PySide6

```bash
python -m loupemediabox.designer [form.ui]     # pyside6-designer with the widget
```

or set `PYSIDE_DESIGNER_PLUGINS` to `loupemediabox.designer.plugin_dir()`. `pyside6-uic`
writes `from loupemediabox.qt import LoupeMediaBoxWidget`; with `QUiLoader`, call
`loader.registerCustomWidget(LoupeMediaBoxWidget)` first.

The properties are the C++ widget's (enums are ints here), including **Edit Layers...** on
the widget's context menu and the content properties `layerDefinitions`,
`layerBaseDirectory`, `documentFile` and `syncWithName`; see
[Qt Designer](integration-cpp.md#qt-designer). Relative sources are found next to the
program's main script; `widget.setDefaultBaseDirectory(folder)` changes that, and
`widget.contentWarnings` lists what was missing.

## Type hints

The package ships `.pyi` stubs: editors complete the names and show the documentation, and
`mypy` checks your code. Enums are `IntEnum`s (`lmb.BlendMode.Multiply`), colors
`lmb.Color(r, g, b, a)` or strings like `"#1e3c78ff"` where noted.
