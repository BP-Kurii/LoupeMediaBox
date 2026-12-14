# Editing hooks

[← Manual](README.md)

- [The idea](#the-idea)
- [Mouse events in image coordinates](#mouse-events-in-image-coordinates)
- [Pixel access](#pixel-access)
- [Undo with snapshots](#undo-with-snapshots)
- [Brush cursor and pixel grid](#brush-cursor-and-pixel-grid)
- [Overlays](#overlays)
- [Drawing your own overlays](#drawing-your-own-overlays)
- [Text input](#text-input)
- [Example: a simple brush](#example-a-simple-brush)

## The idea

LoupeMediaBox ships **no editing tools**. It gives an application the pieces to build its
own: brushes, erasers, selections, shape tools, text tools, measuring tools. The box keeps
handling zoom, pan and display; the application decides what a click means.

![The Mask Paint demo: two classes painted pixel-exact over a photo](images/demo-mask-paint.png)

The demo programs show complete tools built on these hooks: the **image editor** (brush,
eraser, selections with marching ants, text tool, layer styles) and **Mask Paint**
(pixel-exact label masks with classes, fill, undo), each in C++, Python and .NET.

## Mouse events in image coordinates

```cpp
box.editing.enabled = true;                 // the left button now edits instead of panning
box.editing.button = lmb::MouseButton::Left;
box.zoom.panButton = lmb::MouseButton::Middle;   // pan with the middle button instead

box.onEditPress.connect([&](const lmb::EditEvent& e) {
    // e.image: sub-pixel image coordinates (for vector tools)
    // e.x, e.y: the pixel under the pointer (for raster tools)
    // e.widget, e.modifiers, e.button, e.insideImage
});
box.onEditMove.connect(...);      // while the button is held (also outside the widget)
box.onEditRelease.connect(...);
box.onEditHover.connect(...);     // moving without the button (previews)
box.onEditLeave.connect(...);     // the pointer left the widget
```

```python
box.editing.enabled = True
box.onEditPress.connect(lambda e: print(e.x, e.y, e.image))
```

```csharp
Box.Editing.Enabled = true;
Box.EditPress += (_, e) => Console.WriteLine($"{e.X} {e.Y}");
```

The coordinates are already converted through the zoom and pan, so the tool works the same
at every zoom. Clicks on the control panel, the minimap and markers still go to them first.
`box.onDoubleClick` reports double clicks (for "finish polygon" and the like).

## Pixel access

Image layers can be changed pixel by pixel. Lock the pixels, change them, and tell the box
which rectangle changed:

```cpp
lmb::Image* px = layer.lockPixels();       // nullptr for groups, videos, editLocked layers
if (px) {
    px->setPixelColor(10, 20, lmb::Color::fromRgb(255, 0, 0));
    std::uint8_t* row = px->scanLine(21);  // BGRA, premultiplied alpha
    // ...
    layer.unlockPixels({10, 20, 1, 2});    // only this part is redrawn
}
```

```python
with layer.lockPixels() as lock:           # PixelLock
    buf = lock.buffer                      # writable buffer (a ctypes array)
    # with numpy:
    import numpy as np
    a = np.frombuffer(buf, np.uint8).reshape(lock.height, lock.stride)[:, :lock.width * 4]
    a[20:40, 10:30] = (0, 0, 255, 255)     # B, G, R, A
    lock.changed(10, 20, 20, 20)
```

```csharp
using (var lk = layer.LockPixels()!) {
    Span<byte> p = lk.Pixels;              // BGRA premultiplied, lk.Stride bytes per row
    // ...
    lk.MarkChanged(10, 20, 20, 20);
}
```

Pixels are **BGRA with premultiplied alpha** (the layout of Qt's
`Format_ARGB32_Premultiplied` and of a 32-bit Windows DIB), so they can be handed to most
toolkits without conversion.

Masks work the same: `lockMaskPixels()` / `unlockMaskPixels(rect)`, with one gray value per
pixel in all four channels.

**Why the rectangle matters:** only the changed part of the view is composed again, the
layer's mipmaps, adjustments and layer styles are updated only around it. Painting stays
fast even on large pictures with effects (`box.partialRendering`, default on).

`layer.editLocked = true` blocks pixel access for a layer; `editing.enabled = false` turns
editing off for the whole box. Edited pixels are kept in `.lmb` files.

## Undo with snapshots

```cpp
lmb::Image before = layer.copyRegion({x, y, w, h});   // before the change
// ... paint ...
layer.pasteRegion(before, x, y);                      // undo: put it back
```

`copyMaskRegion` / `pasteMaskRegion` do the same for masks. Python: `copyRegion(x, y, w, h,
mask=False)`, `pasteRegion(image, x, y, mask=False)`.

## Brush cursor and pixel grid

![Zoomed in to 2400 % with the pixel grid and the pixel-exact brush cursor](images/editing-pixel-grid.png)

```cpp
box.editing.brushCursor = true;
box.editing.brushRadius = 3;          // image pixels (0: one pixel)
box.editing.hidePointer = true;       // hide the system pointer over the image
box.editing.pixelGrid = true;         // lines between the pixels from 800 % on
box.zoom.interpolation = lmb::Interpolation::Nearest;   // hard pixels for pixel work
```

| Setting | Default | Meaning |
|---|---|---|
| `brushCursor` | false | an outline around the brush at the pointer |
| `brushRadius` | 12 | image pixels |
| `brushExactMinZoom` | 8 | from this zoom on, the outline follows exactly the pixels the brush covers |
| `setBrushStamp(image)` | disk | your own brush shape (gray: nonzero = covered) |
| `pixelGrid` | false | thin lines between pixels |
| `pixelGridMinZoom` | 8 | from 800 % |
| `pixelGridColor` | white, alpha 40 | |
| `hidePointer` | false | hide the system pointer while the brush cursor shows |

The brush cursor is drawn by the box itself and follows the mouse without redrawing the
picture.

## Overlays

Overlays are shapes, texts and pictures the application puts over the image: selections,
previews of a shape being drawn, bounding boxes of detected objects, crop frames, labels.
They stay on the right spot when the view is zoomed or panned.

![Overlays: a selection with marching ants, a polygon with a label, a dashed crop frame](images/editing-overlays.png)

```cpp
lmb::Overlay& sel = box.overlays.add();
lmb::VectorPath rect;
rect.addRect({100, 80, 300, 200});
sel.setPath(rect);
sel.strokeColor = lmb::Color::fromRgb(255, 255, 255);
sel.gapColor = lmb::Color::fromRgb(0, 0, 0);
sel.dashLength = 5;
sel.dashSpeed = 20;            // moving dashes: marching ants
sel.antialiased = false;       // crisp lines on the pixel grid

lmb::Overlay& label = box.overlays.add();
label.setText("cat 0.93", {100, 80}, 14);
label.fillColor = lmb::Color::fromRgba(255, 210, 63, 230);   // a chip behind the text
label.textOffsetY = -24;
```

```python
sel = box.overlays.add()
sel.setRect(100, 80, 300, 200)                  # also setPolyline(points, closed), setPath
sel.dashLength = 5
sel.gapColor = lmb.Color(0, 0, 0)
```

| Property | Default | Meaning |
|---|---|---|
| `space` | Image | `Image`: moves with the picture; `Widget`: fixed in the widget |
| `z` | 0 | higher is on top |
| `visible`, `opacity` | true, 1 | |
| `strokeColor`, `strokeWidth` | white, 1 | the line (logical pixels, the same at every zoom) |
| `fillColor` | transparent | the inside; for texts the chip behind them |
| `antialiased` | true | false: crisp lines snapped to the pixel grid |
| `dashLength`, `dashOffset`, `gapColor` | solid | dashes; the gaps in their own color |
| `dashSpeed` | 0 | moving dashes per second |
| `blinkInterval` | 0 | blinking (a text caret: 0.53) |
| `textAlign`, `textPadding`, `textOffsetX/Y`, `keepInView` | | text placement |

`setImage(image, rect)` puts a picture (for example a preview of a pasted part) at a
rectangle. `box.overlays.remove(o)` and `clear()` remove them.

## Drawing your own overlays

For anything overlays don't cover, `onDrawOverlay` hands you a painter for every frame:

```cpp
box.onDrawOverlay.connect([&](lmb::Painter& p) {
    lmb::VectorPath line;
    line.moveTo(10, 10).lineTo(200, 120);
    p.stroke(line, 2.0, lmb::Color::fromRgb(255, 0, 0));
    p.text("Measuring: 231 px", 12, 30, 14, lmb::Color::fromRgb(255, 255, 255));
});
```

The painter draws in widget coordinates (device pixels); `box.zoom` converts image
coordinates. Call `box.requestUpdate()` when what you draw changes.

## Text input

A text tool needs the keyboard while the user types. With `editing.textInput` on, every key
(except Tab) goes to the application before the hotkeys, and typed characters arrive as
UTF-8, including those from input methods (IME) for Chinese, Japanese and Korean:

```cpp
box.editing.textInput = true;          // while the text tool edits
box.onEditKey.connect([&](const lmb::KeyEvent& k) { /* arrows, Backspace, Enter, ... */ });
box.onEditText.connect([&](const std::string& utf8) { /* insert it */ });
box.editing.setTextCursor(layer.textCaret(index));    // where the IME window goes
```

Text layers give the caret geometry for this (`textCaret`, `textIndexAt`,
`textLineStart/End`), see [Text layers](layers.md#text-layers). A blinking caret is an
overlay with `blinkInterval`.

## Example: a simple brush

A complete round brush in Python, painting red onto the top layer:

```python
import loupemediabox as lmb

box = view.box
box.editing.enabled = True
box.editing.brushCursor = True
box.editing.brushRadius = 6
box.zoom.panButton = lmb.MouseButton.Middle

def dab(e):
    layer = box.layers[box.layers.count() - 1]
    r = int(box.editing.brushRadius)
    lock = layer.lockPixels()
    if lock is None:
        return
    with lock:
        w, h, stride, buf = lock.width, lock.height, lock.stride, lock.buffer
        x0, y0 = max(0, e.x - r), max(0, e.y - r)
        x1, y1 = min(w, e.x + r + 1), min(h, e.y + r + 1)
        for y in range(y0, y1):
            for x in range(x0, x1):
                if (x - e.x) ** 2 + (y - e.y) ** 2 <= r * r:
                    i = y * stride + x * 4
                    buf[i:i + 4] = bytes((0, 0, 255, 255))   # B, G, R, A
        lock.changed(x0, y0, x1 - x0, y1 - y0)

box.onEditPress.connect(dab)
box.onEditMove.connect(dab)
```

A real tool would draw lines between the event positions and keep snapshots for undo; the
Mask Paint demo (`demo/python/mask_paint/mask_core.py`) shows both.
