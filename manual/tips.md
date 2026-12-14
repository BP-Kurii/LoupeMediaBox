# Tips, tricks and troubleshooting

[← Manual](README.md)

- [Recipes](#recipes)
- [Performance](#performance)
- [Troubleshooting](#troubleshooting)
- [Files from untrusted sources](#files-from-untrusted-sources)
- [Threads](#threads)
- [Errors and logging](#errors-and-logging)

## Recipes

**A photo viewer that behaves like the ones users know**

```cpp
box.zoom.panLimit = lmb::PanLimit::Center;   // the picture never leaves the view
box.zoom.autoFit = true;                     // stays fitted when the window is resized
box.doubleClickAction = lmb::DoubleClickAction::Fullscreen;
box.transparencyBackground = lmb::TransparencyBackground::SolidColor;
box.transparencyColor = box.backgroundColor;
```

**Pixel-exact work (masks, pixel art, sprite editing)**

```cpp
box.zoom.interpolation = lmb::Interpolation::Nearest;   // hard pixels at every zoom
box.editing.pixelGrid = true;
box.editing.brushCursor = true;                          // exact outline from 800 %
box.zoom.panButton = lmb::MouseButton::Middle;           // left paints, middle pans
```

`Nearest` is never changed by any quality setting, so what you see is exactly the pixels.

**Before/after comparison**

Two boxes with the same file, synced, one with adjustments (see
[Synced boxes](viewing.md#synced-boxes)). For a comparison in one box, put the processed
version in a layer above the original and toggle its `visible`, or give it a vector mask
of the left half and move the mask with the mouse for a "slider" comparison.

**A picture that should not be moved**

```cpp
box.zoom.zoomLocked = true;
box.zoom.panLocked = true;
box.hotkeys.enabled = false;
```

Your code can still zoom and pan (`zoomFit()`, `centerOn()`): the locks only affect the
user.

**Music with a cover picture**

```cpp
box.layers.add().load("cover.jpg");
box.layers.add().load("song.mp3");        // audio layers are transparent
```

**Showing a picture from memory (camera, network, generated)**

```cpp
layer.setImage(image);                    // lmb::Image, BGRA premultiplied
layer.loadFromMemory(bytes, size);        // a whole file (PNG, JPEG, MP4, ...) in memory
```

Python: `layer.setImage(width, height, data)` and `layer.loadFromMemory(data)`; .NET:
`layer.SetImage(image)` and `layer.Load(stream)`.

**Live video from your own source** (a camera, a renderer): call `layer.setImage(frame)`
for every new frame, or lock the pixels and write into them; only the layer is redrawn.

**Thumbnails or batch processing without a window**

```python
box = lmb.LoupeMediaBox()
for path in files:
    box.layers.clear(); box.document.reset()
    box.layers.add().load(path)
    box.layers[0].adjustments.shadows = 0.4
    box.save(path.replace(".jpg", "_bright.jpg"))
```

**Checking what a click hit**

`box.onMouseMove` (a `PointerInfo`) and the edit events give the image position under the pointer, so a
status bar can show "x 1203, y 455" and the pixel's color (`layer.image().pixelColor(x, y)`).

**Asking before an action**

Every `onBefore*` event can cancel: closing a layer with unsaved paint, loading a huge file,
leaving fullscreen. The events also fire when your own code does the action, so the check
lives in one place.

## Performance

- **Large pictures:** zooming and panning do not get slower with picture size. Below 100 %
  the box draws from reduced copies (mipmaps), above 100 % only the visible part.
- **Downscale filter:** `Mipmap` (default) is the fastest. `Lanczos` is the sharpest but
  costs more CPU on every view change; use it for photo viewers, not for video.
- **Video:** at small view sizes the decoder already produces smaller frames, which saves
  much CPU for 4K video. Adjustments like temporal denoising cost CPU per frame; turn them
  off when not needed.
- **Hardware decoding** helps on weak CPUs with large videos, but takes GPU memory. It is
  off by default, so a video player doesn't take memory a game or a training job on the same
  machine needs.
- **Painting:** always pass the real changed rectangle to `unlockPixels`; the whole layer
  as rectangle makes every stroke redraw everything.
- **Many layers:** layers that did not change are cached; only the ones being changed are
  composed again each frame.
- **Debug builds** of the library are much slower than release builds; measure with a
  release build.

## Troubleshooting

| Symptom | Cause and remedy |
|---|---|
| Videos show "ffmpeg not found" | FFmpeg is not installed or not found. Linux: `sudo apt install ffmpeg`. Windows: a *shared* build's `bin` folder on `PATH` or the DLLs next to the program. `LMB_FFMPEG=<folder>` points to it. |
| HEIC/AVIF photos don't open | They need FFmpeg too (with HEVC / AV1 decoders). |
| EPS shows a coarse picture, PDF doesn't open | Ghostscript is missing (EPS then shows its embedded preview). Install it or set `LMB_GHOSTSCRIPT`. |
| .NET: "Unable to load DLL 'lmb_core'" | `lmb_core.dll` is not next to the program or in `runtimes/<rid>/native`. Copy it there or set `LMB_CORE_LIBRARY`. On Windows the DLL also needs the MinGW or MSVC runtime it was built with. |
| Python: "cannot find liblmb_core" | Install the wheel, or set `LMB_CORE_LIBRARY`, or build the library (`build/*/bin` is searched). |
| Qt Designer doesn't list the widget | The plugin must be built with the same compiler and a Qt not newer than Designer's; see [Qt Designer](integration-cpp.md#qt-designer). |
| Visual Studio: "The type 'WinForms' does not exist in namespace 'Lmb'" | The project was opened alone, without the library projects. Open `demo/dotnet/LoupeMediaBox.Demos.sln` or reference the NuGet packages. |
| Text layers or SVG text are empty | No fonts found. Install fonts or add a folder with `LMB_FONT_PATH`. |
| No sound | Linux: PulseAudio/PipeWire or ALSA must be available (`LMB_AUDIO=alsa` tries ALSA directly). Check `controlPanel.muted` and the layer's `volume`. |
| The keys don't work | The box needs the keyboard focus (click into it), or `hotkeys.windowWide` with the Qt widgets. A hotkey that does not apply (frame step without a video) is ignored on purpose. |
| The view is blurry at 100 % on a HiDPI screen | Your own adapter must call `setDevicePixelRatio`; the shipped widgets do. |
| A file with a huge resolution fails | It is above the decode limit (2^28 pixels = 1 GiB by default); see [Limits](limitations.md#size-limits). |

## Files from untrusted sources

The library is built to open files from anywhere: nothing in a file is executed, a file
cannot reach network paths or other folders, and sizes are checked before memory is
reserved. The details and recommendations are on the [Security](security.md) page; the size
limits on [Limits and limitations](limitations.md).

## Threads

- Use a box (and its layers, markers, overlays) from **one thread**, normally the UI
  thread. All events are delivered on that thread.
- Decoding, audio, previews and enhanced stills run on the library's own threads and hand
  their results over in `tick()`.
- `Image::load`, saving `Image`s, `ColorProfile` and `setDecodeLimits` work from any thread,
  so pictures can be decoded in the background and given to a layer with `setImage` on the
  UI thread.
- Your own image loaders (`IImageLoader`) may be called from worker threads.

## Errors and logging

- Loading and saving return `false` with a message (`layer.errorMessage()`, `error`
  parameters, the `onMediaError` event). A broken file is a normal result, not an exception.
- C++ throws only for programming errors (an invalid index: `std::out_of_range`). Python
  raises `OSError` when saving fails, .NET `IOException`.
- The library writes no log of its own; the application decides what to log.
- `lmb::ffmpegVersion()` (Python `ffmpegVersion()`, C `lmb_ffmpeg_version`) and the library
  version (C `lmb_version()`, Python `version()`, C++ `LMB_VERSION_STRING`) tell what is in
  use, which helps in bug reports.
