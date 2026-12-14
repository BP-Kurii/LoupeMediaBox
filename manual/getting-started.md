# Getting started

[← Manual](README.md)

- [Requirements](#requirements)
- [Optional programs: FFmpeg and Ghostscript](#optional-programs-ffmpeg-and-ghostscript)
- [Building from source](#building-from-source)
- [Packages for Python and .NET](#packages-for-python-and-net)
- [How the native library is found](#how-the-native-library-is-found)
- [A first program](#a-first-program)
- [The basic ideas](#the-basic-ideas)

![The box showing a photo, fitted into the view](images/view-fit.png)

## Requirements

| | Linux (Ubuntu, Debian, Pop!_OS, Fedora, ...) | Windows 10/11 |
|---|---|---|
| C++ | GCC 13+ or Clang 18+ | MSVC 2022+ or MinGW-w64 (GCC 13+) |
| Qt widget | Qt 6.2+ | Qt 6.2+ |
| Python | Python 3.9+, PySide6 6.4+ (for the Qt widget) or Tkinter (Tk 8.6 or 9.0) | the same |
| .NET | .NET 8 or newer (Avalonia) | .NET 8 or newer (WPF, WinForms, Avalonia) |

The versions that were tested are listed in [Compatibility](compatibility.md).

The core itself needs nothing but the C++ standard library. It runs on x86-64 (and builds
for other architectures supported by the compilers).

## Optional programs: FFmpeg and Ghostscript

Images, SVG, PSD and all other picture formats are decoded by the library itself. Two kinds
of files need programs that are **not shipped** with the library and are used only when
they are installed:

| Needs | For | Without it |
|---|---|---|
| **FFmpeg** 5 to 9 | video, audio, HEIC, AVIF | the layer shows "ffmpeg not found" |
| **Ghostscript** | EPS, PostScript, PDF, AI | EPS files show their embedded preview; PDF cannot be opened |

**Installing FFmpeg:**

- Ubuntu / Debian / Pop!_OS: `sudo apt install ffmpeg`
- Fedora: `sudo dnf install ffmpeg-free` (or `ffmpeg` from RPM Fusion for all codecs)
- Windows: download a **shared** build (for example "full_build-shared" from
  [gyan.dev](https://www.gyan.dev/ffmpeg/builds/) or a `*-shared` build from
  [BtbN](https://github.com/BtbN/FFmpeg-Builds/releases)), unpack it and add its `bin`
  folder to `PATH`, or put the DLLs (`avcodec-*.dll`, `avformat-*.dll`, `avutil-*.dll`,
  `swscale-*.dll`, `swresample-*.dll`) next to your program.

The library loads FFmpeg's shared libraries at run time. When only the `ffmpeg` and
`ffprobe` programs are there, it runs them instead (slower seeking, otherwise the same).
Nothing is linked at build time.

**Installing Ghostscript:** `sudo apt install ghostscript`, on Windows the installer from
[ghostscript.com](https://ghostscript.com/releases/).

The environment variables `LMB_FFMPEG` and `LMB_GHOSTSCRIPT` choose other locations or turn
the programs off, see [Settings: environment variables](settings.md#environment-variables).

> If you ship FFmpeg with your application, mind its license (LGPL, GPL in some builds).

## Building from source

Requirements: CMake 3.21+, a C++20 compiler, Ninja on Linux.

```bash
# Linux
cmake --preset linux-release && cmake --build build/linux-release
ctest --preset linux-release

# Windows (Visual Studio 2022 or newer, from a developer prompt)
cmake --preset windows-msvc && cmake --build build/windows-msvc --config Release
ctest --preset windows-msvc

# Windows from Linux (MinGW-w64; the tests run with Wine)
cmake --preset windows-cross && cmake --build build/windows-cross

# 64-bit ARM Linux (e.g. Raspberry Pi OS 64-bit) from x86-64 Linux; the tests run with qemu-user
cmake --preset linux-arm64-cross && cmake --build build/linux-arm64-cross
```

The libraries end up in `build/<preset>/bin`:

| Library | Contents |
|---|---|
| `liblmb_core.so` / `lmb_core.dll` | the core and the C API: everything except the widgets |
| `liblmb_qt6.so` / `lmb_qt6.dll` | the Qt 6 widget (built when Qt 6 is found) |
| `lmb_win32.dll` | the Win32 control (Windows only) |
| `liblmb_qt6_designer` | the Qt Designer plugin |

### Installing

```bash
cmake --preset linux-release -DCMAKE_INSTALL_PREFIX=/usr/local && cmake --build build/linux-release
sudo cmake --install build/linux-release
```

This installs the libraries, the headers, a CMake package, pkg-config files and the Qt
Designer plugin. Use it from CMake:

```cmake
find_package(LoupeMediaBox 1.0 REQUIRED COMPONENTS qt6)  # without COMPONENTS: only the core
target_link_libraries(app PRIVATE LoupeMediaBox::qt6)     # or LoupeMediaBox::core, LoupeMediaBox::win32
```

or with pkg-config:

```bash
cc  app.c   $(pkg-config --cflags --libs loupemediabox)            # the core and the C API
c++ app.cpp $(pkg-config --cflags --libs loupemediabox-qt6) -fPIC  # the Qt 6 widget
```

Packagers can install single components: `Runtime`, `Qt6`, `Designer`, `Win32`, `Development`.

## Packages for Python and .NET

- **Python:** `python3 tools/python/build_wheel.py` builds a wheel with the core library in
  `dist/`. Install it with `pip install dist/loupemediabox-*.whl` (the released package:
  `pip install loupemediabox`). The package has no
  dependency of its own; PySide6 is needed only for `loupemediabox.qt`.
- **.NET:** `python3 tools/dotnet/pack_nuget.py --win lmb_core.dll --linux liblmb_core.so`
  builds NuGet packages into `dist/nuget`: `Kurii.LoupeMediaBox` (with the native library for
  each platform under `runtimes/<rid>/native`), `Kurii.LoupeMediaBox.Wpf`,
  `Kurii.LoupeMediaBox.WinForms` and `Kurii.LoupeMediaBox.Avalonia`. You can also reference
  the projects in `adapters/dotnet/` directly.

## How the native library is found

Python and .NET load `lmb_core` at run time. They look in this order:

1. the path in the environment variable `LMB_CORE_LIBRARY` (a file),
2. next to the package or the program (.NET also `runtimes/<rid>/native`),
3. `build/*/bin` of a source tree (newest build first; for running from the repository),
4. Python only: the system library path (`ctypes.util.find_library`), for an installed core.

C++ programs link the library normally; on Windows `lmb_core.dll` must be next to the
program or on `PATH`.

## A first program

A window with a box that shows the files given on the command line, in Python:

```python
import sys
from PySide6.QtWidgets import QApplication
from loupemediabox.qt import LoupeMediaBoxWidget

app = QApplication(sys.argv)
view = LoupeMediaBoxWidget()
view.resize(1000, 700)
for path in sys.argv[1:]:
    layer = view.box.layers.add()
    if not layer.load(path):
        print(path, ":", layer.errorMessage())
view.box.controlPanel.autoPlay = True   # videos start playing
view.show()
app.exec()
```

The same in C++ with Qt:

```cpp
#include <QApplication>
#include "lmb/qt/loupe_media_box_widget.h"

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    lmb::qt::LoupeMediaBoxWidget view;
    view.resize(1000, 700);
    for (int i = 1; i < argc; ++i)
        view.layers.add().load(argv[i]);
    view.controlPanel.autoPlay = true;
    view.show();
    return app.exec();
}
```

The user can now zoom with the mouse wheel, pan by dragging, press `0` to fit, `1` for 100 %,
`F` for fullscreen and `Space` to play. Everything can be changed, see [Viewing](viewing.md)
and [Settings](settings.md).

More starting points for each language are on the integration pages:
[C++](integration-cpp.md), [Python](integration-python.md), [.NET](integration-dotnet.md).

## The basic ideas

- **The box** (`LoupeMediaBox`) holds everything: the layers, the view, the timeline. A
  widget owns one box and shows it. You reach it as `widget.box()` (C++), `widget.box`
  (Python) or `control.Box` (.NET); the widgets also offer the sub-objects directly
  (`widget.zoom`, `control.Layers`).
- **Properties are assigned like fields:** `box.zoom.factor = 2.0` (C++ and Python),
  `Box.Zoom.Factor = 2.0` (.NET). Every assignment is checked (values are clamped to their
  range) and redraws the view.
- **Events** tell you about every change. `onBefore*` events come before an action and can
  cancel it, also when the action comes from your own code. See [Events](../docs/events.md)
  and the event examples on each integration page.
- **Layers** are stacked bottom to top: `layers[0]` is at the bottom. A file loads into a
  layer (`layers.add().load(path)`); a group holds more layers.
- **The document** is the canvas. Its size comes from the first layer unless you set it;
  saving and fitting use it.
- **Errors** are ordinary results: loading returns `false` and the layer tells why
  (`errorMessage()`). The view also shows a message for layers that failed.
- **One thread:** use a box from the thread that created it (the UI thread). Decoding,
  audio and previews run on the library's own threads and hand their results over to the
  box; all events arrive on the UI thread.
