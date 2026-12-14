# Viewing

[← Manual](README.md)

- [Zoom and pan](#zoom-and-pan)
- [Limiting the view](#limiting-the-view)
- [Picture quality when zoomed](#picture-quality-when-zoomed)
- [Background and transparency](#background-and-transparency)
- [Minimap](#minimap)
- [Markers](#markers)
- [Synced boxes](#synced-boxes)
- [Fullscreen](#fullscreen)
- [Dock areas](#dock-areas)
- [Hotkeys](#hotkeys)
- [Messages in the view](#messages-in-the-view)

The examples are in C++. Python uses the same names (`box.zoom.zoomFit()`,
`lmb.PanLimit.Contain`); .NET the same in PascalCase (`Box.Zoom.ZoomFit()`,
`PanLimit.Contain`).

## Zoom and pan

![Zoomed in far, pixel exact, with the minimap and numbered markers](images/zoom.png)

By default the user zooms with the **mouse wheel** (around the pointer) and pans by
**dragging with the left button**. In code:

```cpp
box.zoom.zoomFit();                 // the whole document visible, centered
box.zoom.zoomFill();                // the view completely covered
box.zoom.zoomOriginal();            // 100 %: one image pixel per screen pixel
box.zoom.zoomTo(4.0);               // 400 %, around the view's center
box.zoom.zoomAt({x, y}, 2.0);       // keeps the widget point (x, y) where it is
box.zoom.zoomIn();                  // one step (zoom.step, default 1.25)
box.zoom.panBy(-50, 0);             // move the picture by widget pixels
box.zoom.centerOn({1200, 800});     // an image point into the view's center
box.zoom.factor = 0.5;              // properties can be set directly
RectF seen = box.zoom.visibleImageRect();   // which part of the image is visible
```

The view transform is `widget = image × factor + offset`; `offsetX`/`offsetY` are the
widget position of the image's top-left corner.

**When content is loaded**, the view fits it (`zoom.fitOnLoad`, default true). With
`zoom.autoFit` the view stays fitted when the widget is resized, until the user zooms or pans.

**Mouse configuration:**

| Setting | Default | Meaning |
|---|---|---|
| `zoom.wheelModifiers` | none | keys that must be held to zoom with the wheel (e.g. `Modifiers::Ctrl`, so the wheel can scroll a page) |
| `zoom.panModifiers` | none | keys that must be held to pan by dragging |
| `zoom.panButton` | Left | the mouse button for panning (e.g. Middle, when Left is for painting) |
| `zoom.panAxis` | Both | `HorizontalOnly` / `VerticalOnly`: pan along one axis only |
| `zoom.zoomLocked`, `zoom.panLocked` | false | the user cannot zoom / pan |
| `zoom.minFactor`, `zoom.maxFactor` | 0.01, 256 | the zoom range |
| `zoom.step` | 1.25 | factor per wheel notch |

Modifier keys can be combined: `Modifiers::Shift`, `Ctrl`, `Alt` and `AltGr` (AltGr is a key
of its own, not Ctrl+Alt).

The locks restrict **only the user**. Your code can always change the view, so you can
build a "fixed" view that your application moves itself.

`zoom.enterZoomMode()` / `enterPanMode()` make the next drag zoom or pan without modifier
keys, for a toolbar button like "hand tool".

## Limiting the view

`zoom.panLimit` keeps the user (and synced boxes and your code) from moving the picture out
of sight:

| Value | Behavior |
|---|---|
| `None` | anywhere (default) |
| `Visible` | at least `zoom.panLimitMargin` pixels (default 32) of the picture stay visible |
| `Contain` | a picture larger than the view always covers it; a smaller one stays inside |
| `Center` | like Contain, but a smaller picture stays centered |

`Center` is what most photo viewers do.

## Picture quality when zoomed

LoupeMediaBox always uses the full resolution: a 4K video stays 4K when zoomed in, and
everything you see is computed from the original pixels.

| Setting | Values (default) | Meaning |
|---|---|---|
| `zoom.interpolation` | `Auto`, `Nearest`, `Bilinear` (Auto) | how pixels are drawn when zoomed in |
| `zoom.enhancedUpscaling` | (true) | with `Auto` above 100 %: smooth, sharp edges without halos; false shows the pixel grid |
| `zoom.downscaleFilter` | `Mipmap`, `Trilinear`, `Lanczos` (Mipmap) | how pictures are reduced below 100 % |

- **`Nearest`** shows every pixel as a sharp square at any zoom. This is the setting for
  pixel-exact work like painting masks; no quality feature ever changes it.
- **Below 100 %** the picture is reduced from precomputed smaller versions (mipmaps), so fine
  patterns do not shimmer (no moiré). `Trilinear` avoids a visible jump when zooming over a
  level, `Lanczos` is the sharpest and the slowest.
- Vector layers (SVG, PDF, EPS, text) are drawn again at the zoom and stay sharp.

## Background and transparency

| Setting | Default | Meaning |
|---|---|---|
| `box.backgroundColor` | #2b2b2b | outside the document |
| `box.transparencyBackground` | `Checkerboard` | behind transparent pixels: `Checkerboard` or `SolidColor` |
| `box.transparencyColor` | white | the color for `SolidColor` |
| `box.checkerColor1`, `checkerColor2`, `checkerSize` | white, #cccccc, 8 | the checkerboard |

The checkerboard is anchored at the image, so it moves with the picture.

## Minimap

A small overview of the whole picture in a corner, with a frame around the visible part.
Clicking or dragging in it moves the view.

```cpp
box.minimap.visible = true;
box.minimap.corner = lmb::MinimapCorner::BottomRight;
box.minimap.zoomSlider = true;      // a zoom slider below the picture
```

| Setting | Default | Meaning |
|---|---|---|
| `visible` | false | shown (hotkey `N` toggles it) |
| `corner` | TopRight | TopLeft, TopRight, BottomLeft, BottomRight |
| `size` | 200 | the longer side in logical pixels |
| `opacity` | 0.9 | |
| `clickToJump` | true | clicking moves the view |
| `zoomSlider` | false | a slider for the zoom factor (like an "interactive zoom") |
| `autoHide` | true | hidden while the whole picture is in view |

It moves up when the control panel is shown, so the two never overlap.

## Markers

Numbered points on the picture, for example to mark spots to compare or to collect points
for a measurement. Markers are **off by default**.

```cpp
box.markers.enabled = true;
box.markers.style = lmb::MarkerStyle::Crosshair;     // Crosshair, Cross, Circle, Dot
box.markers.colorMode = lmb::MarkerColorMode::Sequence;  // a color per marker
Marker* m = box.markers.add(420, 310);               // image coordinates
m->moveTo(430, 300);
box.markers.removeNear(425, 305, 10);                // the nearest within 10 pixels
box.onMarkerAdd.connect([](Marker& m) { /* m.index(), m.x, m.y */ });
```

The user adds markers with **Ctrl+click** (`markers.modifiers`), drags them to move them and
removes the nearest one with Ctrl+right-click. `markers.enterMarkerMode()` makes plain clicks add
markers (for a toolbar button).

| Setting | Default |
|---|---|
| `style` | Crosshair |
| `numbered` | true |
| `colorMode` | Single (`color`, #ffd23f) or Sequence (`colorSequence`) |
| `size` | 7 |
| `lineWidth` | 1.5 |
| `modifiers` | Ctrl |

Disabled markers are neither drawn nor clickable, but the API keeps working, so you can
prepare markers before showing them.

## Synced boxes

Several boxes can follow each other: zooming, panning and markers in one box happen in the
others too. This is how before/after comparisons are built.

![Two synced boxes: the photo as shot and with adjustments](images/compare.png)

```cpp
left.syncWith(right);           // C++ (box.syncWith), Python box.syncWith(other)
left.sync.markers = false;      // what is synced: zoom, pan, markers (all true by default)
left.sync.mode = lmb::SyncMode::Absolute;
left.unsync();
```

```csharp
LeftView.Box.Sync.With(RightView.Box);    // .NET
```

| `sync.mode` | Behavior |
|---|---|
| `Relative` (default) | positions are matched by image size: pictures of different sizes (a 4K and an HD version) show the same spot |
| `Absolute` | the same pixel coordinates and zoom factor |

A box that gets new content takes over the view of its partners. Any number of boxes can be
in one group.

## Fullscreen

```cpp
box.toggleFullscreen();               // or enterFullscreen() / exitFullscreen()
box.fullscreenScreen = 1;             // which monitor (-1 = the one the box is on)
```

The user presses `F` or `F11`, `Escape` leaves. The adapters move the widget into a
borderless window on the chosen monitor and back.

| Setting | Default | Meaning |
|---|---|---|
| `allowFullscreen` | true | false hides the fullscreen button and hotkey (the API still works) |
| `fullscreenHideCursor` | true | hides the mouse pointer while it rests and the control panel is hidden |
| `fullscreenMenuOnAlt` | true | pressing and releasing `Alt` in fullscreen shows the host window's menu bar |
| `doubleClickAction` | None | `Fit` or `Fullscreen` on a double click |

## Dock areas

The four edges of the box can hold the host's own tool panels (a layer list, tool buttons,
a playlist). In fullscreen they slide in when the mouse touches the edge, like the panels in
a video player or in Photoshop's fullscreen mode.

```cpp
widget.setDockWidget(lmb::DockSide::Right, layerPanel);   // Qt; .NET SetDockWidget, Win32 setDockWindow
box.docks.right.mode = lmb::DockMode::Pinned;             // AutoReveal, Pinned, Hidden
box.docks.right.size = 320;
```

| Setting per dock | Default | Meaning |
|---|---|---|
| `enabled` | false | set by `setDockWidget` |
| `mode` | AutoReveal | `AutoReveal` slides in at the edge, `Pinned` stays (the picture area gets smaller), `Hidden` |
| `role` | Tools | `ControlPanel`: the dock replaces the built-in panel's place |
| `size` | 240 | width or height in logical pixels |
| `revealZone` | 8 | pixels at the edge that reveal it |
| `hideDelay`, `slideTime` | 0.6 s, 0.15 s | |

`docks.hideAll()` / `toggleAll()` (hotkey `Tab`) hide all docks at once. Fitting, centering
and the minimap use the free area between pinned docks, so the picture is never hidden
behind a panel.

## Hotkeys

The box handles keys while it has the keyboard focus (with the Qt widgets,
`hotkeys.windowWide` makes them work anywhere in its window). All actions can be bound to other keys:

```cpp
box.hotkeys.zoomIn = Key::Plus | Modifiers::Ctrl;     // one key combination
box.hotkeys.toggleFullscreen = {Key::F, Key::F11};    // several
box.hotkeys.mute = Shortcut();                        // none
```

```python
box.hotkeys.zoomIn = lmb.KeyCombo(lmb.Key.Plus, lmb.Modifiers.Ctrl)
box.hotkeys.toggleFullscreen = [lmb.Key.F, lmb.Key.F11]
box.hotkeys.mute = None
```

| Action | Default | Action | Default |
|---|---|---|---|
| `zoomIn` / `zoomOut` | `+` / `-` | `playPause` | Space, media key |
| `zoomOriginal` | `1` | `nextFrame` / `prevFrame` | `.` / `,` |
| `zoomFit` | `0` | `seekForward` / `seekBackward` | → / ← |
| `zoomFill` | – | `goToBeginning` / `goToEnd` | Home / End |
| `panUp/Down/Left/Right` | Ctrl + arrows | `volumeUp` / `volumeDown` | ↑ / ↓, media keys |
| `toggleMinimap` | `N` | `mute` | `M`, media key |
| `toggleFullscreen` | `F`, F11 | `markTimeRangeStart` / `End` | `I` / `O` |
| `exitFullscreen` | Escape | `prevTimeRange` / `nextTimeRange` | PageUp / PageDown |
| `toggleDocks` | Tab | `removeTimeRange` | Delete |

Other settings: `hotkeys.enabled` (all on/off), `panStep` (50 logical pixels), `seekStep`
(10 seconds), `volumeStep` (5). `hotkeys.resetToDefaults()` restores the table. A hotkey
does nothing when it does not apply (frame steps without media), so the key stays free for
the host.

## Messages in the view

When a file cannot be loaded, the view shows a short message ("ffmpeg not found", "cannot
decode ...") in a dark box in the middle. `box.showMessages = false` turns this off when the
host shows errors itself (from `layer.errorMessage()` or the `onMediaError` event).
