# Compatibility

Which operating systems, compilers, toolkits and language versions LoupeMediaBox works with.
"Tested" means the test suites ran on that version; "supported" is the range the library is
built for.

- [Operating systems](#operating-systems)
- [C++ compilers and CMake](#c-compilers-and-cmake)
- [Qt (C++ widget and Qt Designer)](#qt-c-widget-and-qt-designer)
- [Python, PySide6 and Tkinter](#python-pyside6-and-tkinter)
- [.NET](#net)
- [FFmpeg and Ghostscript](#ffmpeg-and-ghostscript)
- [Between versions of LoupeMediaBox](#between-versions-of-loupemediabox)

## Operating systems

| | Supported | Tested |
|---|---|---|
| Linux x86-64 | distributions with glibc (Ubuntu, Debian, Pop!_OS, Fedora, ...) | Ubuntu 24.04 / Pop!_OS 24.04 |
| Linux ARM64 | 64-bit systems with glibc: Raspberry Pi OS 64-bit (Pi 4, Pi 5), ARM servers | the core's test suites, cross-built and run under qemu |
| Windows | Windows 10 and 11, x86-64 | Windows 11 |
| macOS | not yet: the core has no macOS build | — |

**ARM64 Linux** (Raspberry Pi): the `linux-arm64-cross` preset builds the library with the
GNU cross compiler and runs the core's test suites under qemu; all pass, with the same
pixels as on x86-64. Not yet tried on a real Raspberry Pi; the Qt, Python and .NET adapters
and FFmpeg on ARM were not tested. On ARM the pixel routines use their portable version (the
x86-64 build uses SSE2), so rendering is slower than it could be. A Raspberry Pi 5
should handle pictures, layers and 1080p video (not measured); video is decoded by the CPU
(the Pi's video decoder is not used). The 32-bit Raspberry Pi OS is not supported.

Other architectures are not built, but the core uses only standard C++20.

## C++ compilers and CMake

| | Supported | Tested |
|---|---|---|
| CMake | 3.21 and newer | 3.28 |
| GCC | 13 and newer (C++20) | 13.3 |
| Clang | 18 and newer | 18 |
| MSVC | Visual Studio 2022 and newer | Visual Studio 2026 |
| MinGW-w64 | GCC 13 and newer | GCC 13 (cross build from Linux) |

A C++ program uses the library built with the same compiler family: MSVC with MSVC, GCC or
MinGW with GCC. The C API, Python and .NET work with either build.

## Qt (C++ widget and Qt Designer)

| | Supported | Tested |
|---|---|---|
| Qt 6 | 6.2 and newer | 6.4 (Linux), 6.8 and 6.10 (Windows, MSVC) |
| Qt 5 | no | — |

The Qt Designer plugin must be built with the same compiler as Designer (or Qt Creator) and
a Qt not newer than Designer's own. Qt Creator on Windows ships an MSVC build, so the plugin
must be an MSVC build there too.

## Python, PySide6 and Tkinter

The Python package talks to the core through `ctypes`, so it does not depend on the Python
version beyond the language features it uses.

| | Supported | Tested |
|---|---|---|
| Python | 3.9 and newer | 3.9, 3.10, 3.11, 3.12, 3.13, 3.14 |
| PySide6 | 6.4 and newer; 6.8 or newer recommended | 6.4, 6.8, 6.10, 6.12 (all tests); 6.2 and 6.6 (see below) |
| PyQt6, PySide2, PyQt5 | no (the Qt widget is written for PySide6) | — |
| Tkinter | Tk 8.6 and Tk 9.0 | Tk 8.6.14 and 9.0.3 |

- **PySide6 6.2 and 6.6:** the widget works, but these Qt versions have a bug that can
  crash a program that opens a new window after a fullscreen window was moved to another
  monitor. The crash happens inside Qt, and 6.4, 6.8 and newer do not have it. Use 6.8 or
  newer if your program offers fullscreen on a second monitor.
- **Tkinter** comes with Python. Recent python.org and `uv` builds bring Tk 9.0, while
  Linux distributions and older installers bring Tk 8.6. The widget handles the differences
  (mouse wheel events, button numbers) itself.
- PySide6 ships its own Qt, so the Qt version installed on the system does not matter for
  Python.

## .NET

| | Supported | Tested |
|---|---|---|
| .NET | 8 and newer (the packages are built for .NET 8) | .NET 8, 10 and 11 |
| .NET 6 and 7 | no: a program must target .NET 8 or newer | — |
| .NET Framework 4.x | no | — |
| WinForms, WPF | Windows, with .NET 8 or newer | Windows 11, Visual Studio 2026 |
| Avalonia | 11.2 and newer | 11.2.3 (Linux, headless tests; Windows) |

A program built for .NET 9, 10 or 11 can use the packages as they are. The Visual Studio
designer support (toolbox, properties, layer definitions) works in Visual Studio 2022 and
newer.

## FFmpeg and Ghostscript

Both are optional and found at run time; see [Getting started](getting-started.md#optional-programs-ffmpeg-and-ghostscript).

| | Supported | Tested |
|---|---|---|
| FFmpeg libraries | 5, 6, 7, 8 and 9 (libavcodec 59 to 63) | 5.1, 6.1, 7.1, 8.0, 8.1, 9.1 |
| FFmpeg programs (fallback) | any version with `ffmpeg` and `ffprobe` | 6.1 |
| Ghostscript | 9.50 and newer | 10.02 |

## Between versions of LoupeMediaBox

Within a major version (1.x) a newer library replaces an older one without rebuilding the
program, for C++, C, Python and .NET. `.lmb` files written by an older version open in a
newer one; settings that are missing get their defaults. See
[Compatibility, threads and errors](../README.md#compatibility-threads-and-errors) in the
README.
