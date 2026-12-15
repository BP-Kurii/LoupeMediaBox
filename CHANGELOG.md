# Changelog

All notable changes to LoupeMediaBox are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/): from 1.0.0 on, the C++ ABI, the C API and the
Python/.NET APIs stay compatible within a major version.

## [Unreleased]

### Fixed
- The installed CMake target `LoupeMediaBox::core` requires C++20 itself; before, a project
  using `find_package(LoupeMediaBox)` without setting `CMAKE_CXX_STANDARD` failed to compile
  the headers.

### Changed
- Packages: the Python wheels and the NuGet packages carry the NOTICE file; copyright and
  author are "Kurii". The Python package was re-released as 1.0.0.post1 for this (the
  library is the same as in 1.0.0).
- NuGet package IDs: `Kurii.LoupeMediaBox` (the core), `Kurii.LoupeMediaBox.Wpf`, `.WinForms`
  and `.Avalonia` (nuget.org reserves the prefix "Loupe" for another vendor); assembly names
  and namespaces are unchanged.
- The Linux Python wheel is a `manylinux_2_38_x86_64` wheel whose library needs only the C
  library (CMake option `LMB_STATIC_CXX_RUNTIME`).

## [1.0.0] - 2026-12-14

### Added
- FFmpeg 9 support (libavcodec 63, libavutil 61, libswscale 10); FFmpeg 5 to 9 are found at
  run time, the newest first.
- English user manual in `manual/` with screenshots, including pages on limitations and
  security.
- Visual Studio designer support for the WinForms and WPF controls: toolbox icon and the
  common settings as designer properties with categories, descriptions and defaults; the
  .NET demos use the usual designer layout (`Form.Designer.cs`, XAML).
- Qt Designer support for the PySide6 widget.
- Layers, document and sync in every designer: layer definitions (files, groups, texts with
  opacity, blend mode, transform, adjustments and a full layer style), a document file, a
  base directory for relative sources and a box to sync with. WinForms uses the collection
  editor, WPF and Avalonia take them in XAML (one XML namespace for WPF), Qt Designer and
  pyside6-designer get an "Edit Layers..." dialog (add files, import a `.lmb`, check).
- About 80 designer properties, generated from one table for WinForms, WPF, Avalonia, the
  Qt widget (Q_PROPERTYs with Qt enums) and the PySide6 widget: control panel (allowed
  actions, auto hide, timeline preview), markers, minimap, editing, document, sync,
  fullscreen, checkerboard colors and more.
- Descriptions: `document.loadDescription(json, baseDirectory)` builds a box from the `.lmb`
  manifest's JSON without pictures (layers refer to their files; only the sections present
  change), `document.description()` writes one; in C++, C, Python and .NET.
- Layer style JSON accepts contour and gradient presets by name (`"contour": "Gaussian"`).
- Two-way data binding of the .NET controls: the designer properties (volume, mute, speed,
  repeat, minimap, ...) follow changes made in the view or through `Box`; WPF and Avalonia
  bind with `Mode=TwoWay`, WinForms through `INotifyPropertyChanged` and `DataBindings`.
- Linux on 64-bit ARM (Raspberry Pi OS 64-bit): the `linux-arm64-cross` preset builds with
  the GNU cross compiler and runs the tests under qemu.
- Compatibility page in the manual and a version table in the README (tested: Python 3.9 to
  3.14, PySide6 6.4 to 6.12, Tk 8.6 and 9.0, Qt 6.4 to 6.10, .NET 8 to 11).
- Install rules, a CMake package (`find_package(LoupeMediaBox COMPONENTS qt6)`) and
  pkg-config files; versioned shared libraries.
- Decode limits (`setDecodeLimits`: pixels per picture and per file) against decompression
  bombs, in C++, C, Python and .NET.
- Fuzzing of the decoders (libFuzzer with ASan/UBSan); the findings run as regression tests.
- Hardened builds (`LMB_HARDENING`, on by default): fortify, stack protector, CET,
  RELRO, PIE; DEP/ASLR on Windows, Control Flow Guard with MSVC.
- ABI check against a stored baseline (`tools/abi/abi_check.py`) to keep binary
  compatibility within a major version.

### Changed
- The `demos/` folder is now `examples/`.
- Paths stored inside files (`.lmb` sources, SVG `<image>`) never reach network or device
  paths; an SVG only references files in its own folder and below. FFmpeg opens local files
  only.
- Temporary files are created exclusively and readable by their owner only.

### Fixed
- Tkinter: the mouse wheel did nothing with Tk 9.0 on Linux (Tk 9 sends `<MouseWheel>` on
  X11 instead of buttons 4 and 5).
- PySide6 widget with PySide6 6.4 to 6.6: the layer definitions of `.ui` files were not
  built, and the application-wide event filter could call into a widget being destroyed.
- Text layers, FFmpeg program arguments, Ghostscript arguments and CFF fonts were wrong
  when the host process used a locale with a decimal comma (Qt applications do this).
- Build with MSVC (Visual Studio 2026); a compiler crash is worked around.
- Several decoder crashes and overflows found by fuzzing.

## [0.1.0] - 2026-12-08

First public version.

- Toolkit-neutral C++20 core with no third-party dependencies; adapters for Qt6 (C++),
  Win32 (MSVC/MinGW), Python (ctypes, PySide6 widget, Tkinter) and .NET (WPF, WinForms,
  Avalonia), plus a plain C API.
- Pixel-exact zoom and pan, fit/fill, minimap, synced boxes, markers, hotkeys, dock areas,
  fullscreen, built-in control panel.
- Layer tree with groups, blend modes, opacity, pixel and vector masks, transforms,
  non-destructive adjustments, layer styles (shadows, glows, bevel, overlays, stroke) and
  text layers.
- Own decoders for PNG/APNG, JPEG (incl. progressive, arithmetic, lossless, 12-bit), GIF,
  WebP, TIFF, BMP, PSD/PSB with layers and effects, SVG, QOI, PNM, ICO/CUR, TGA; EPS/PDF
  through Ghostscript; HEIC/AVIF, video and audio through FFmpeg.
- Encoders for PNG, JPEG, GIF, WebP, TIFF, BMP, TGA, ICO, PNM, QOI; animations as GIF,
  APNG and WebP; the `.lmb` document format.
- Video and audio playback with a timeline, time ranges, frame stepping, speed with pitch
  kept, enhanced still frames and video filters.
- Color management with ICC profiles, EXIF metadata.
- Editing hooks for host tools: pixel access, overlays, brush cursor, pixel grid.

[Unreleased]: https://github.com/BP-Kurii/LoupeMediaBox/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/BP-Kurii/LoupeMediaBox/compare/v0.1.0...v1.0.0
[0.1.0]: https://github.com/BP-Kurii/LoupeMediaBox/releases/tag/v0.1.0
