# loupemediabox

A **picture box for images, video and audio** for Python: zoom, pan, layers, a built-in
media player and editing hooks. Widgets for **PySide6** and **Tkinter**, and the box
without any toolkit (render into an image, save, convert).

The package wraps the LoupeMediaBox C++ library (included in the wheel, loaded with
`ctypes`; no compiler needed).

```bash
pip install loupemediabox          # the core and the Tkinter widget
pip install "loupemediabox[qt]"    # plus PySide6 for the Qt widget
```

```python
from PySide6.QtWidgets import QApplication
from loupemediabox.qt import LoupeMediaBoxWidget

app = QApplication([])
view = LoupeMediaBoxWidget()
view.layers.add().load("photo.jpg")      # also video, audio, PSD, SVG, PDF, ...
view.resize(900, 600)
view.show()
app.exec()
```

- **Images:** JPEG, PNG, GIF, WebP, TIFF, BMP, PSD (with layers), SVG, ... (HEIC/AVIF with FFmpeg) with
  zoom from 1 % to 25 600 % (pixel-exact or smooth) and a minimap.
- **Video and audio** through FFmpeg (if installed): a control panel, frame steps, time
  ranges, a sharper still frame when paused.
- **Layers** with blend modes, masks, adjustments, layer styles and text; `.lmb` documents.
- **Markers, synced boxes, docks, hotkeys, fullscreen**, editing hooks for painting tools.

Python 3.9 or newer. Linux x86-64 (glibc 2.38 or newer) and Windows x86-64.
FFmpeg and Ghostscript are optional and found at run time.

- Documentation: [manual](https://github.com/BP-Kurii/LoupeMediaBox/blob/main/manual/README.md),
  [Python integration](https://github.com/BP-Kurii/LoupeMediaBox/blob/main/manual/integration-python.md)
- Source, issues: [github.com/BP-Kurii/LoupeMediaBox](https://github.com/BP-Kurii/LoupeMediaBox)
- License: Apache-2.0
