# LoupeMediaBox Manual

LoupeMediaBox is a **picture box for images, video and audio**: one widget that shows a
picture, lets the user zoom and pan, plays media with a built-in control panel, stacks
several files as layers and gives host applications the pieces to build editing tools.

Think of a PictureBox that also plays videos, knows layers like an image editor, keeps 4K
pictures sharp when zoomed in, and can be dropped into a Qt, WPF, WinForms, Avalonia,
Win32, PySide6 or Tkinter application with the same API everywhere.

## How it is built

```
            your application
                   │
   ┌───────────────┼─────────────────────────────────────────────┐
   │  Qt 6 widget  │  PySide6 / Tk  │  WPF / WinForms /  │ Win32 │   adapters (thin)
   │  (C++)        │  (Python)      │  Avalonia (.NET)   │ HWND  │
   └───────────────┴────────┬───────┴────────────────────┴───────┘
                            │  C++ API / C API
                 ┌──────────┴──────────┐
                 │   LoupeMediaBox     │   the core: layers, rendering, decoders,
                 │   core (C++20)      │   playback, events, input handling
                 └─────────────────────┘
```

- **The core** (`lmb_core`) does everything that is not toolkit-specific: decoding files,
  the layer tree, compositing into a pixel buffer, the view transform (zoom and pan), the
  timeline, audio, the built-in control panel, the minimap, markers and all events. It uses
  only the C++20 standard library and has no GUI dependency.
- **The adapters** are small: they give the core a window, forward mouse and keyboard
  input, paint the frames the core renders and handle window things like fullscreen.
- **The API is the same everywhere.** Names follow one scheme (`box.zoom.factor`,
  `box.layers.add()`, `onZoomChange`); Python uses the same names as C++, .NET the same in
  PascalCase (`Box.Zoom.Factor`, `Layers.Add()`, `ZoomChange`).

The core is organized as sub-objects of the box, each with its own properties, functions
and events:

| Sub-object | What it does |
|---|---|
| `zoom` | zoom factor, pan offset, limits, interpolation, mouse configuration |
| `layers` | the layer tree: images, media, vector drawings, text, groups |
| `controlPanel` | playback: play/pause, seeking, speed, volume, repeat, time ranges, the built-in panel |
| `markers` | numbered points on the image |
| `minimap` | an overview of the image in a corner |
| `sync` | several boxes following each other (zoom, pan, markers) |
| `hotkeys` | bindable keyboard shortcuts |
| `docks` | the host's tool windows at the edges of the box |
| `document` | the canvas: size, color profile, `.lmb` files |
| `editing` | hooks for painting and text tools |
| `overlays` | the host's shapes, texts and pictures over the image |

## Contents

1. [Getting started](getting-started.md): requirements, building, packages, a first program
2. [Supported file formats](file-formats.md): what can be loaded and saved
3. Features
   - [Viewing](viewing.md): zoom and pan, display settings, minimap, markers, synced boxes,
     fullscreen, dock areas, hotkeys
   - [Layers and the document](layers.md): layer tree, blend modes, masks, transforms,
     adjustments, layer styles, text layers, color management, saving, `.lmb` files
   - [Video and audio](media.md): the timeline, the control panel, time ranges, audio,
     hardware decoding, enhanced still frames, saving animations
   - [Editing hooks](editing.md): mouse events in image coordinates, pixel access, overlays,
     brush cursor, pixel grid, text input
4. Integration
   - [C++: core, Qt 6, Win32 and the C API](integration-cpp.md)
   - [Python: PySide6 and Tkinter](integration-python.md)
   - [.NET: WinForms, WPF and Avalonia](integration-dotnet.md)
5. [Settings reference](settings.md): every setting with its default, environment variables
6. [Events](../docs/events.md): the complete list (generated from the headers)
7. [Compatibility](compatibility.md): operating systems, compilers, Qt, PySide6, Tkinter, Python and .NET versions
8. [Limits and limitations](limitations.md): why a file does not open, size limits, what is not supported
9. [Security](security.md): untrusted files, the protections against attacks, hardening
10. [Tips, tricks and troubleshooting](tips.md)

## A first look

```cpp
// C++ with Qt 6
auto* view = new lmb::qt::LoupeMediaBoxWidget(parent);
view->layers.add().load("holiday.mp4");
view->controlPanel.play();
```

```python
# Python with PySide6
view = LoupeMediaBoxWidget()
view.box.layers.add().load("photo.psd")
view.box.zoom.zoomFit()
```

```csharp
// C# with WinForms or WPF
view.Layers.Add().Load("scan.tif");
view.Zoom.ZoomOriginal();
```

## Where to find more

- The public headers in `core/include/lmb/` describe every class, property and function;
  `loupe_media_box.h` is the entry point, `c_api.h` the C API.
- The Python package ships type stubs (`.pyi`), the .NET assemblies XML documentation, so
  editors show the same descriptions.
- The demo applications in `demo/` (media player, image editor, mask painting; each in C++,
  Python and .NET) show the features in real programs. The small programs in `examples/`
  show only how to embed the box.
