# Settings reference

[← Manual](README.md)

Every setting with its default, by sub-object. The names are the C++ and Python names; .NET
uses the same in PascalCase (`zoom.panLimit` → `Zoom.PanLimit`). All settings can be
changed at any time; values out of range are clamped.

- [Box](#box)
- [zoom](#zoom)
- [controlPanel](#controlpanel)
- [Layer](#layer)
- [markers](#markers)
- [minimap](#minimap)
- [sync](#sync)
- [docks](#docks)
- [hotkeys](#hotkeys)
- [editing](#editing)
- [document](#document)
- [Global settings](#global-settings)
- [Environment variables](#environment-variables)

## Box

| Setting | Default | Meaning |
|---|---|---|
| `backgroundColor` | #2b2b2b | outside the document |
| `transparencyBackground` | Checkerboard | behind transparent pixels: `Checkerboard`, `SolidColor` |
| `transparencyColor` | white | for `SolidColor` |
| `checkerColor1`, `checkerColor2` | white, #cccccc | |
| `checkerSize` | 8 | widget pixels |
| `showMessages` | true | error messages in the view |
| `fullscreen` | false | set it to enter/leave fullscreen |
| `allowFullscreen` | true | the user may switch to fullscreen |
| `fullscreenScreen` | -1 | monitor index; -1 = the box's monitor |
| `fullscreenHideCursor` | true | hide the resting pointer in fullscreen |
| `fullscreenMenuOnAlt` | true | Alt shows the host's menu in fullscreen |
| `doubleClickAction` | None | `None`, `Fit`, `Fullscreen` |
| `hardwareDecoding` | Off | `Off`, `Auto`, `Cuda`, `Vaapi`, `Vdpau`, `D3d11va`, `Dxva2` |
| `partialRendering` | true | redraw only the changed part after pixel edits |
| display profile | sRGB | `setDisplayProfile(profile)` |

## zoom

| Setting | Default | Meaning |
|---|---|---|
| `factor` | – | 1.0 = 100 % |
| `offsetX`, `offsetY` | – | widget position of the image's top-left corner |
| `minFactor`, `maxFactor` | 0.01, 256 | |
| `step` | 1.25 | per wheel notch / `zoomIn()` |
| `fitOnLoad` | true | fit when content first appears |
| `autoFit` | false | stay fitted on resize after fit/fill |
| `zoomLocked`, `panLocked` | false | for the user only |
| `panAxis` | Both | `Both`, `HorizontalOnly`, `VerticalOnly` |
| `panLimit` | None | `None`, `Visible`, `Contain`, `Center` |
| `panLimitMargin` | 32 | device pixels for `Visible` |
| `wheelModifiers`, `panModifiers` | none | keys to hold for wheel zoom / drag pan |
| `panButton` | Left | |
| `interpolation` | Auto | `Auto`, `Nearest`, `Bilinear` |
| `enhancedUpscaling` | true | smooth upscaling with `Auto` above 100 % |
| `downscaleFilter` | Mipmap | `Mipmap`, `Trilinear`, `Lanczos` |

## controlPanel

| Setting | Default | Meaning |
|---|---|---|
| `currentTime` | 0 | seconds; setting it seeks |
| `volume` | 100 | 0 … 100 |
| `muted` | false | |
| `speed` | 1.0 | 0.1 … 5.0 |
| `repeat` | false | |
| `autoPlay` | false | play when media is loaded |
| `enabled` | true | the built-in panel |
| `opacity` | 1.0 | |
| `autoHide` | true | fade out while playing |
| `autoHideDelay` | 2.0 | seconds |
| `allowSeek`, `allowFrameStep`, `allowSpeedChange`, `allowVolumeChange`, `allowRepeatChange`, `allowTimeRangeEdit` | true | which controls the panel shows |
| `timeRangesEnabled` | true | play only the time ranges (when there are any) |
| `selectedTimeRange` | -1 | |
| `playSelectedTimeRangeOnly` | false | |
| `hoverPreview` | true | picture over the timeline |
| `hoverPreviewWidth` | 160 | 48 … 480 |
| `hoverPreviewExact` | false | exact frame instead of the keyframe |
| `stillEnhancement` | true | improved frame when paused |
| `stillEnhancementRadius` | 0 | neighbors per side, 0 = automatic |

## Layer

| Setting | Default | Meaning |
|---|---|---|
| `name` | file name | |
| `visible` | true | |
| `opacity` | 1.0 | |
| `blendMode` | Normal | 20 modes, see [Layers](layers.md#opacity-and-blend-modes) |
| `blendScope` | Global | `Global`, `WithinGroup`, `BelowOnly` |
| `delay` | 0 | media: start on the timeline (seconds) |
| `volume` | 100 | media: 0 … 100 |
| `rotation` | None | `Rotate90`, `Rotate180`, `Rotate270` |
| `maskEnabled` | true | |
| `maskInverted` | false | |
| `editLocked` | false | no pixel access |
| `colorManaged` | true | |
| `transform.x`, `y` | 0 | position in the document |
| `transform.scaleX`, `scaleY` | 1 | |
| `transform.angle` | 0 | degrees clockwise |
| `transform.flipHorizontal`, `flipVertical` | false | |
| `adjustments.*` | neutral | see [Adjustments](layers.md#adjustments) |
| style | none | `setStyle(LayerStyle)`, see [Layer styles](layers.md#layer-styles) |

## markers

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | false | |
| `style` | Crosshair | `Crosshair`, `Cross`, `Circle`, `Dot` |
| `numbered` | true | |
| `colorMode` | Single | `Single`, `Sequence` |
| `color` | #ffd23f | for `Single` |
| `colorSequence` | a palette | for `Sequence` |
| `size` | 7 | screen pixels |
| `lineWidth` | 1.5 | |
| `modifiers` | Ctrl | keys for click-to-add |

## minimap

| Setting | Default | Meaning |
|---|---|---|
| `visible` | false | |
| `corner` | TopRight | `TopLeft`, `TopRight`, `BottomLeft`, `BottomRight` |
| `size` | 200 | logical pixels |
| `opacity` | 0.9 | |
| `clickToJump` | true | |
| `zoomSlider` | false | |
| `autoHide` | true | hidden while everything is visible |

## sync

| Setting | Default | Meaning |
|---|---|---|
| `zoom`, `pan`, `markers` | true | what is shared with synced boxes |
| `mode` | Relative | `Relative` (by image size), `Absolute` (same pixels) |

## docks

Per side (`docks.left`, `top`, `right`, `bottom`):

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | false | set by `setDockWidget` |
| `mode` | AutoReveal | `AutoReveal`, `Pinned`, `Hidden` |
| `role` | Tools | `Tools`, `ControlPanel` |
| `size` | 240 | logical pixels |
| `revealZone` | 8 | pixels at the edge |
| `hideDelay` | 0.6 | seconds |
| `slideTime` | 0.15 | seconds |

`docks.allHidden` (false) hides all at once.

## hotkeys

| Setting | Default |
|---|---|
| `enabled` | true |
| `windowWide` | false (Qt widgets: keys of the whole window) |
| `panStep` | 50 (logical pixels) |
| `seekStep` | 10 (seconds) |
| `volumeStep` | 5 |

The key bindings and their defaults are listed in [Viewing: hotkeys](viewing.md#hotkeys).

## editing

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | false | the edit button sends edit events instead of panning |
| `button` | Left | |
| `pixelGrid` | false | |
| `pixelGridMinZoom` | 8 | |
| `pixelGridColor` | white, alpha 40 | |
| `brushCursor` | false | |
| `brushRadius` | 12 | image pixels |
| `brushExactMinZoom` | 8 | |
| `hidePointer` | false | |
| `textInput` | false | keys go to the host's text tool |

## document

| Setting | Default | Meaning |
|---|---|---|
| `width`, `height` | automatic | from the first layer |
| `channels` | 4 | 1, 3, 4 |
| `name` | empty | |
| `globalLightAngle` | 120 | degrees |
| `globalLightAltitude` | 30 | degrees |
| color profile | sRGB | `setColorProfile(profile)` |

## Global settings

| Function | Default | Meaning |
|---|---|---|
| `setDecodeLimits({maxPixels, maxTotalPixels})` | 2^28, 2^32 | decoder limits, see [File formats](file-formats.md#limits-for-large-or-hostile-files) |
| `registerImageLoader(loader)` | – | your own formats |

## Environment variables

They are read when the library needs them, so set them before the program starts.

| Variable | Values | Meaning |
|---|---|---|
| `LMB_FFMPEG` | a folder, `process`, `none` | load FFmpeg from a folder; use the `ffmpeg`/`ffprobe` programs instead of the libraries; no FFmpeg |
| `LMB_GHOSTSCRIPT` | a path, `none` | the Ghostscript program; no Ghostscript (EPS shows its preview) |
| `LMB_HWDEC` | `off`, `auto`, `cuda`, `vaapi`, ... | overrides `box.hardwareDecoding` |
| `LMB_AUDIO` | `none`, `pulse`, `alsa` | the audio output on Linux; `none` plays silently (also on Windows) |
| `LMB_FONT_PATH` | folders (`:`/`;`-separated) | more font folders for text and SVG |
| `LMB_CORE_LIBRARY` | a file | Python/.NET: the core library to load |
| `LMB_REDUCED_DECODING` | `0` | decode videos always at full size (for comparisons) |
