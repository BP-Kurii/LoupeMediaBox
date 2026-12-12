# LoupeMediaBox

A cross-platform **picture box for images, video and audio** — zoom, pan, layers, a media
player and editing hooks in one widget. One C++20 core without GUI dependencies, with thin
adapters for **Qt 6 (C++)**, **Python (PySide6 and Tkinter)**, **Win32/MSVC**, and **.NET
(WPF, WinForms, Avalonia)**. Windows and Linux.

> **Status: 0.1.0, a preview.** The feature set is complete for a first release; the API may
> still change. Built and tested on Linux and with a MinGW cross build under Wine; testing on
> real Windows (MSVC, WPF, WinForms) is under way.

![The image editor demo: a photo, a text layer with a layer style, the layer panel](assets/screenshots/editor.png)

## Features

- **Viewing:** zoom and pan with the mouse or the API, fit/fill/100 %, pan limits, pixel-exact
  zoom (nearest) or smooth enhanced upscaling, mipmaps and Lanczos below 100 %, a minimap,
  a checkerboard behind transparency, HiDPI.
- **Layers:** a layer tree with groups, opacity, Photoshop blend modes, pixel and vector masks,
  transforms (move, scale, rotate, flip), tags, a document size, and **layer styles** like
  Photoshop (drop shadow, glows, bevel and emboss, satin, color/gradient/pattern overlay,
  stroke). Text layers with their own layout engine.
- **Formats, all decoded by the library itself:** JPEG (baseline, progressive, arithmetic,
  lossless, 12-bit, hierarchical), PNG/APNG, GIF, WebP (lossy, lossless, animated), TIFF
  (multi-page, 16-bit/float), BMP, PSD/PSB (with layers and layer effects), SVG (with filters
  and text), QOI, PNM, ICO/CUR, TGA; EPS/PDF through Ghostscript and HEIC/AVIF through FFmpeg
  when installed. ICC color management and EXIF. Saving to PNG, JPEG, WebP, GIF, TIFF, BMP,
  TGA, ICO, PNM, QOI, and animations to GIF, APNG and WebP.
- **Media player:** video and audio through FFmpeg (optional), several media layers with a
  start delay on one timeline, time ranges, speed 0.1–5× with pitch kept, frame stepping,
  repeat, a timeline preview, and a built-in control panel (or your own).
- **Picture improvement:** brightness, contrast, gamma, saturation, hue, shadows/highlights,
  sharpening, denoising (spatial and over time), deblocking, deringing, debanding,
  anti-flicker, and an enhanced still frame when paused (several frames combined).
- **Interaction:** markers, several boxes in sync (zoom, pan, markers), bindable hotkeys,
  fullscreen, dock areas at the edges, every action also as an event that can be canceled.
- **Editing hooks:** the library ships no tools but the pieces to build them: mouse events in
  image coordinates, pixel access with undo snapshots, a pixel grid, a brush cursor, overlays
  (selections, marching ants, previews), keyboard input for text tools.
- **Own file format `.lmb`:** the document with layers, styles, masks, view and timeline.
- **Few dependencies:** the core uses only the C++20 standard library. FFmpeg and Ghostscript
  are used when they are installed and are not needed otherwise.

| Zoomed in, pixel exact, with minimap and markers | Two boxes in sync: as shot and with adjustments |
|---|---|
| ![Zoom](assets/screenshots/zoom.png) | ![Compare](assets/screenshots/compare.png) |

![The media player demo with the built-in control panel](assets/screenshots/mediaplayer.png)

The built-in control panel: play/pause, frame steps, the timeline with time ranges, speed,
repeat, volume and fullscreen. It fades in on mouse movement; everything it does is also in
the API (`box.controlPanel`).

![The control panel](assets/screenshots/controlpanel.png)

## Quick start

### C++ with Qt 6

```cpp
#include "lmb/qt/loupe_media_box_widget.h"

auto* view = new lmb::qt::LoupeMediaBoxWidget(parent);
view->layers.add().load("photo.jpg");   // or a video, an SVG, a PSD, ...
view->zoom.zoomFit();
view->box().markers.enabled = true;     // the whole core API: view->box()
connect(view, &lmb::qt::LoupeMediaBoxWidget::onZoomChange, [](double f) { /* ... */ });
```

### C++ with Win32 / MSVC

```cpp
#include "lmb/win32/loupe_media_box_control.h"

lmb::win32::LoupeMediaBoxControl view(parentHwnd, 0, 0, 800, 600);
view.box().layers.add().load("photo.jpg");
view.box().zoom.zoomFit();
```

### Python (PySide6)

```python
from loupemediabox.qt import LoupeMediaBoxWidget

view = LoupeMediaBoxWidget()
view.box.layers.add().load("video.mp4")
view.box.controlPanel.play()
view.box.onZoomChange.connect(lambda factor: print(factor))
```

`loupemediabox.tk.LoupeMediaBoxWidget` is the same for Tkinter (no Qt needed).

### .NET (WPF, WinForms, Avalonia)

```csharp
var view = new Lmb.Wpf.LoupeMediaBoxControl();   // Lmb.WinForms / Lmb.Avalonia alike
view.Layers.Add().Load("photo.jpg");
view.Zoom.ZoomFit();
view.Box.ZoomChange += (_, e) => Console.WriteLine(e.Value);
```

### C

```c
#include "lmb/c_api.h"

lmb_box* box = lmb_box_create();
lmb_layer_load(lmb_layers_add(box), "photo.jpg");
/* ... lmb_box_set_viewport_size, lmb_box_render into your buffer ... */
lmb_box_destroy(box);
```

Without a GUI the core renders into any BGRA buffer (`box.render(...)`, `box.renderToImage()`);
`lmb_render` (in `demos/cli`) shows this as a command line program.

## FFmpeg (optional)

Images, SVG, PSD and the rest work without it. **Video, audio, HEIC and AVIF need FFmpeg**
(versions 5 to 8). The library loads FFmpeg's shared libraries at run time when they are
there, or runs the `ffmpeg`/`ffprobe` programs; nothing is linked at build time and nothing is
shipped. Without FFmpeg a media file shows "ffmpeg not found" in the view.

- **Ubuntu / Debian / Pop!_OS:** `sudo apt install ffmpeg` (brings the libraries too).
- **Fedora:** `sudo dnf install ffmpeg-free` (or `ffmpeg` from RPM Fusion for all codecs).
- **Windows:** download a **shared** build (for example the "full_build-shared" archive from
  [gyan.dev](https://www.gyan.dev/ffmpeg/builds/) or a `*-shared` build from
  [BtbN](https://github.com/BtbN/FFmpeg-Builds/releases)), unpack it and add its `bin` folder
  to `PATH`. Alternatively place the DLLs (`avcodec-*.dll`, `avformat-*.dll`, `avutil-*.dll`,
  `swscale-*.dll`, `swresample-*.dll`) next to your program.

Environment variables: `LMB_FFMPEG=<folder>` loads FFmpeg from a folder, `LMB_FFMPEG=process`
uses the programs instead of the libraries, `LMB_FFMPEG=none` turns it off. Hardware decoding
is off by default (`box.hardwareDecoding`). Mind FFmpeg's license (LGPL, GPL in some builds)
if you ship it with your application.

**Ghostscript** (optional) renders EPS, PostScript and PDF the same way: `sudo apt install
ghostscript`, on Windows the installer from [ghostscript.com](https://ghostscript.com/releases/).
Without it EPS files show their embedded preview. `LMB_GHOSTSCRIPT=<path>` picks the program.

## Building

Requirements: CMake 3.21+, a C++20 compiler (tested: GCC 13, Clang 18, MinGW-w64 GCC 13; MSVC 2022
is the target on Windows), Ninja on Linux.
Optional: Qt 6.2+ (Qt adapter and demos), Python 3.9+ with PySide6, the .NET 8 SDK.

```bash
# Linux
cmake --preset linux-release && cmake --build build/linux-release
ctest --preset linux-release

# Windows (Visual Studio 2022, from a developer prompt)
cmake --preset windows-msvc && cmake --build build/windows-msvc --config Release
ctest --preset windows-msvc

# Windows from Linux (MinGW-w64; the tests run with Wine)
cmake --preset windows-cross && cmake --build build/windows-cross && ctest --preset windows-cross
```

The Qt adapter is built when Qt 6 is found. The libraries end up in `build/<preset>/bin`
(`liblmb_core.so` / `lmb_core.dll`, `lmb_qt6`, `lmb_win32`).

- **Python:** `python3 tools/python/build_wheel.py` makes a wheel with the core library in
  `dist/`; `pip install dist/loupemediabox-*.whl`.
- **.NET:** the projects in `adapters/dotnet/` (`LoupeMediaBox.Core` plus `.Wpf`, `.WinForms`,
  `.Avalonia`); the core library is found next to the program or through `LMB_CORE_LIBRARY`.

### Installing and using the installed library

```bash
cmake --preset linux-release -DCMAKE_INSTALL_PREFIX=/usr/local && cmake --build build/linux-release
sudo cmake --install build/linux-release        # or: --prefix <folder>, DESTDIR=... for packages
```

This installs the libraries (`liblmb_core.so.0.1`, `liblmb_qt6.so.0.1`; the ABI version is
`MAJOR.MINOR` while the version starts with 0), the headers, a CMake package, pkg-config files
and the Qt Designer plugin. Tests and demos are not installed. Install components for packagers:
`Runtime`, `Qt6`, `Designer`, `Win32`, `Development`.

```cmake
find_package(LoupeMediaBox 0.1 REQUIRED COMPONENTS qt6)   # without COMPONENTS: only the core, no Qt
target_link_libraries(app PRIVATE LoupeMediaBox::qt6)      # LoupeMediaBox::core, LoupeMediaBox::win32
```

```bash
cc app.c $(pkg-config --cflags --libs loupemediabox)              # the core and the C API
c++ app.cpp $(pkg-config --cflags --libs loupemediabox-qt6) -fPIC # the Qt 6 widget
```

### Qt Designer

- **C++:** `cmake --install` puts `liblmb_qt6_designer` into Qt's plugin folder below the prefix
  (`<prefix>/lib/x86_64-linux-gnu/qt6/plugins/designer` for the Debian/Ubuntu Qt; with the prefix
  `/usr` that is the system Designer's folder; `LMB_DESIGNER_PLUGIN_DIR` sets another). Without
  installing: `QT_PLUGIN_PATH=build/linux-release/bin designer`. The widget is in the group
  "LoupeMediaBox" with its properties (background color, fit on load, pan limit, control panel,
  minimap, markers, editing, ...). Designer only loads plugins built with the same compiler and
  a Qt not newer than its own: for Qt Creator on Windows that means an MSVC build, with
  `lmb_core.dll` and `lmb_qt6.dll` next to the plugin or on `PATH`.
- **PySide6:** `python -m loupemediabox.designer [form.ui]` starts `pyside6-designer` with the
  widget (or set `PYSIDE_DESIGNER_PLUGINS` to `loupemediabox.designer.plugin_dir()`).
  `pyside6-uic` writes `from loupemediabox.qt import LoupeMediaBoxWidget`; with `QUiLoader` call
  `loader.registerCustomWidget(LoupeMediaBoxWidget)` first.

## Demos

Three demo programs, each in C++, Python and .NET and for several toolkits (in `demo/`):

| | C++ | Python | .NET |
|---|---|---|---|
| Media player (playlist, layers with delay, time ranges, effects) | Qt 6, Win32 | PySide6, Tkinter | WPF, WinForms, Avalonia |
| Image editor (layers, groups, masks, layer styles, text, selection, `.lmb`) | Qt 6, Win32 | PySide6, Tkinter | WPF, WinForms, Avalonia |
| Mask Paint (pixel-exact mask painting) | Qt 6, Win32 | PySide6, Tkinter | WPF, WinForms, Avalonia |

`./build_demos.sh` (Linux) or `build_demos.bat` (Windows) builds them all. Every demo has a
`--selftest` that CTest runs.

## Documentation

- The public headers in `core/include/lmb/` describe every class and property
  (`loupe_media_box.h` is the entry point); `c_api.h` is the C API.
- `docs/events.md` lists all events (generated by `tools/events/generate_events.py`).
- The Python package has type stubs (`.pyi`); the .NET assemblies XML documentation.

## Files from untrusted sources

The decoders only read pixels and metadata; nothing in a file is ever executed (SVG
`<script>` and `<foreignObject>` are ignored, EXIF/XMP/ICC and text fields are plain data —
escape them yourself before putting them into HTML, a shell or an interpreter). A file cannot
make the library reach other places: paths stored inside a document (`.lmb` layer sources, SVG
`<image>`) never open network paths (`\\server\share`, URLs; on Windows that alone would send
the Windows account's credentials to the server), SVG pictures only come from the SVG's own folder, and
FFmpeg is limited to local files (`protocol_whitelist=file`), also for playlists. EPS/PDF go
through Ghostscript with `-dSAFER`; set `LMB_GHOSTSCRIPT=none` to keep Ghostscript out
entirely.

A small file can announce a huge picture or thousands of animation frames. `lmb::setDecodeLimits`
(C `lmb_set_decode_limits`, Python `setDecodeLimits`, .NET `Image.DecodeLimits`) bounds the
pixels of one picture (default 2^28) and of one file's layers or frames together (default 2^32);
decoding a picture at the default limit can take several GB, so lower them where large files are
not expected. The decoders are fuzzed with libFuzzer under
ASan/UBSan (`tests/fuzz`, `tools/fuzz/run_fuzz.py`); every input that once failed is replayed by
the test suite. Release builds are hardened (`LMB_HARDENING`: fortified libc calls, stack
protector, CET, full RELRO, PIE; DEP/ASLR and Control Flow Guard on Windows).

## License

Apache License 2.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE). Third-party software used at
run time (FFmpeg, Ghostscript, Qt) and test data are listed in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).
