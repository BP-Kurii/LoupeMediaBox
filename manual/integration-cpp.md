# C++: core, Qt 6, Win32 and the C API

[← Manual](README.md)

- [Qt 6 widget](#qt-6-widget)
- [Qt Designer](#qt-designer)
- [Win32 / MSVC](#win32--msvc)
- [The core without a widget](#the-core-without-a-widget)
- [Your own adapter](#your-own-adapter)
- [The C API](#the-c-api)
- [Linking](#linking)

## Qt 6 widget

`lmb::qt::LoupeMediaBoxWidget` is a `QWidget`. It owns a box and offers its sub-objects
directly:

```cpp
#include "lmb/qt/loupe_media_box_widget.h"

auto* view = new lmb::qt::LoupeMediaBoxWidget(this);
setCentralWidget(view);

view->layers.add().load("photo.jpg");
view->zoom.panLimit = lmb::PanLimit::Center;
view->minimap.visible = true;
view->box().fullscreenScreen = 1;        // the whole core API: view->box()
```

**Events** come as Qt signals with the same names as the core's events. Layer events carry
the layer's index; coordinates are logical (Qt) pixels:

```cpp
connect(view, &lmb::qt::LoupeMediaBoxWidget::onZoomChange, this, [](double f) {
    qDebug() << "zoom" << f;
});
connect(view, &lmb::qt::LoupeMediaBoxWidget::onMouseMove, this,
        [this](QPointF widget, QPointF image, bool inside) { showPixel(image, inside); });
```

Cancelable events and events with objects (markers, edit events) are core signals; connect
to them on the box:

```cpp
view->box().onBeforeLayerRemove.connect([](lmb::Layer& l, lmb::Cancelable& c) {
    if (l.hasTag("keep"))
        c.cancel();
});
```

| Widget function | |
|---|---|
| `box()` | the complete core API |
| `zoom`, `layers`, `controlPanel`, `markers`, `sync`, `minimap`, `hotkeys`, `docks`, `document`, `editing`, `overlays` | shortcuts to the box's sub-objects |
| `setDockWidget(side, widget)` | a Qt widget as a [dock area](viewing.md#dock-areas) |
| `setCustomControlPanel(widget)` | your own control panel instead of the built-in one |
| `syncWith(other)` / `unsync()` | [synced boxes](viewing.md#synced-boxes) |
| `addLayerFromFile(path)` | a layer on top with a file (QString path) |
| `toQImage(image)` / `fromQImage(qimage)` | conversions (copies) |

The widget handles HiDPI: the core works in device pixels, so 100 % shows one image pixel
per physical screen pixel. Keyboard focus: the widget takes focus on click; with
`hotkeys.windowWide` the hotkeys work anywhere in its window. In fullscreen, pressing Alt
shows the window's menu bar (`fullscreenMenuOnAlt`).

## Qt Designer

The widget is available in Qt Designer in the group "LoupeMediaBox". The property editor
shows the common settings: view and checkerboard colors, zoom and pan, playback, the control
panel (which buttons the user gets, auto hide, the timeline preview), markers, the minimap,
editing, the document (size, name, global light), sync and fullscreen. They are the same
settings as in the other designers (see [Settings](settings.md)).

**What the box starts with.** Right click the widget (or double click it) and choose
**Edit Layers...**. The dialog holds the layer definitions as a
[description](layers.md#descriptions-layers-from-json): add picture files, import the layers
of a `.lmb` file, and check that every source is found. It sets these properties:

| Property | |
|---|---|
| `layerDefinitions` | the layers as JSON (an array of layers, or a whole description) |
| `layerBaseDirectory` | the folder of relative sources: relative to the program's folder, or absolute |
| `documentFile` | a `.lmb` file (or a description `.json`) loaded before the layers |
| `syncWithName` | the `objectName` of another LoupeMediaBoxWidget in the window: zoom, pan and markers are shared |

They are built when the event loop runs after `setupUi` (or when the widget is shown), and
again when one of them changes; `applyContent()` builds them at once. Problems (a missing
file) are in `contentWarnings()`. In Designer's preview the sources are found next to the
`.ui` file; the program looks next to itself (`setDefaultBaseDirectory` changes that).

- After `cmake --install`, the plugin is in Qt's plugin folder below the prefix.
- Without installing: `QT_PLUGIN_PATH=build/linux-release/bin designer`.
- Designer only loads plugins built with the same compiler and a Qt not newer than its own.
  For Qt Creator on Windows that means an MSVC build, with `lmb_core.dll` and `lmb_qt6.dll`
  next to the plugin or on `PATH`.

In code made by `uic`, the widget is a normal member (`ui->view->layers.add()`).

## Win32 / MSVC

`lmb::win32::LoupeMediaBoxControl` creates a child window (window class
`LoupeMediaBoxControl`) that handles painting, mouse, keyboard and timers itself:

```cpp
#include "lmb/win32/loupe_media_box_control.h"   // before <shellapi.h> / <commdlg.h>

lmb::win32::LoupeMediaBoxControl* view = nullptr;

case WM_CREATE:
    view = new lmb::win32::LoupeMediaBoxControl(hwnd, 0, 0, 800, 600);
    view->box().layers.add().load("photo.jpg");     // UTF-8 path
    view->addLayerFromFile(L"C:\\Bilder\\Größe.png"); // or UTF-16
    break;
case WM_SIZE:
    MoveWindow(view->hwnd(), 0, 0, LOWORD(lParam), HIWORD(lParam), TRUE);
    break;
case WM_DESTROY:
    delete view;
    break;
```

- Events: connect to the core signals (`view->box().onZoomChange.connect(...)`); they come
  on the UI thread.
- Docks: `setDockWindow(lmb::DockSide::Right, panelHwnd)`; own control panel:
  `setCustomControlPanel(hwnd)`.
- `paintTo(HDC)` draws the control into any device context (printing, screenshots;
  `PrintWindow` works too).
- Fullscreen moves the control into a borderless popup window; Alt shows the root window's
  menu as a popup menu.
- Make the process DPI-aware (manifest or `SetProcessDpiAwarenessContext`): coordinates are
  physical pixels.
- In dialogs the control takes part in Tab navigation (`WM_GETDLGCODE`).

## The core without a widget

The core renders into any 32-bit BGRA buffer, without a window:

```cpp
#include "lmb/loupe_media_box.h"

lmb::LoupeMediaBox box;
box.setViewportSize(1280, 720);
box.layers.add().load("photo.jpg");
box.zoom.zoomAt({640, 360}, 4.0);
lmb::Image frame = box.renderToImage();     // what a widget would show
box.save("composite.png");                  // the document at 100 %
```

`examples/cli/lmb_render` is a command line program built this way. Videos need `tick()`
calls to advance (see below).

## Your own adapter

To show the box in another toolkit (SDL, GTK, a game engine), write a small adapter. It has
five jobs:

1. **Size:** call `box.setViewportSize(w, h)` (device pixels) and
   `box.setDevicePixelRatio(r)` when the widget is resized or moves to another screen.
2. **Painting:** on `box.onUpdateRequest`, schedule a repaint; when painting, call
   `box.render(lmb::RenderTarget{data, width, height, stride})` into your buffer (BGRA
   premultiplied) and show it. Draw `box.messages()` on top in the same layout (dark rounded
   boxes in the middle).
3. **Input:** forward mouse and keyboard: `processMousePress/Move/Release`,
   `processMouseDoubleClick`, `processWheel` (delta in notches),
   `processMouseLeave`, `processKeyPress/Release` (`lmb::Key`), `processTextInput`,
   `processFocusIn/Out`. Return values tell whether the box used the input.
4. **Cursor:** map `onCursorChange` (`lmb::CursorShape`) to your toolkit's cursors.
5. **Timer:** on `onTickRequest`, start a timer of about 10 ms that calls `box.tick()` while
   `box.needsTick()`; stop it when that returns false. Playback, fading and background
   results run through it.

Fullscreen is core state (`onFullscreenChange`); the adapter moves its widget into a
borderless window. The Qt, Win32, Tk and .NET adapters in `adapters/` are complete examples
(the Tk one is the shortest).

## The C API

`lmb/c_api.h` is a plain C interface over the core, for C programs and for bindings to other
languages (the Python and .NET bindings use it). It uses opaque handles and property ids:

```c
#include "lmb/c_api.h"

static void on_event(void* user, lmb_event* e) {
    switch (e->type) {
    case LMB_EVENT_UPDATE_REQUEST: request_repaint(user); break;
    case LMB_EVENT_TICK_REQUEST:   start_timer(user); break;
    case LMB_EVENT_ZOOM_CHANGE:    printf("zoom %g\n", e->value); break;
    case LMB_EVENT_BEFORE_LAYER_REMOVE: e->cancel = 1; break;   /* cancel */
    }
}

lmb_box* box = lmb_box_create();
lmb_box_set_event_callback(box, on_event, my_window);
lmb_box_set_viewport_size(box, 800, 600);

lmb_layer* layer = lmb_layers_add(box);
if (!lmb_layer_load(layer, "photo.jpg")) {            /* 1 = loaded */
    char msg[256];
    lmb_layer_get_error(layer, msg, sizeof msg);
}
lmb_layer_set_opacity(layer, 0.8);

lmb_zoom_do(box, LMB_ZOOM_FIT);
lmb_zoom_set_double(box, LMB_ZOOM_FACTOR, 2.0);
lmb_box_set_color(box, LMB_BOX_BACKGROUND_COLOR, 0xFF202020);   /* 0xAARRGGBB */
lmb_playback_do(box, LMB_PLAYBACK_PLAY);

/* painting */
lmb_box_render(box, pixels, 800, 600, 800 * 4);
/* input */
lmb_box_mouse_press(box, x, y, LMB_BUTTON_LEFT, LMB_MOD_NONE);
lmb_box_wheel(box, x, y, 1.0, LMB_MOD_NONE);
/* timer */
lmb_box_tick(box);
if (!lmb_box_needs_tick(box)) stop_timer();

lmb_box_destroy(box);
```

- Groups: the `lmb_stack_*` functions take a group handle (NULL = the top level).
- Every function catches C++ exceptions at the boundary; errors are return values with
  messages (`lmb_layer_get_error`, `error` buffers). What a return value means is noted at
  each function in the header (loading: 1 = success; saving: 0 = success).
- Strings are UTF-8. A layer handle stays valid until the layer is removed
  (`LMB_EVENT_LAYER_REMOVE`).
- `LMB_C_API_VERSION` / `lmb_c_api_version()` tell the version of the interface.

## Linking

| | CMake | pkg-config |
|---|---|---|
| core and C API | `LoupeMediaBox::core` | `loupemediabox` |
| Qt 6 widget | `LoupeMediaBox::qt6` (`COMPONENTS qt6`) | `loupemediabox-qt6` |
| Win32 control | `LoupeMediaBox::win32` (`COMPONENTS win32`) | – |

Within a major version a newer library replaces an older one without rebuilding, for C++
with the same compiler family (MSVC programs use the MSVC build, GCC/MinGW programs the GCC
build; C, Python and .NET work with either).

To build the library as part of your own CMake project, add it as a subdirectory:

```cmake
add_subdirectory(third_party/LoupeMediaBox)
target_link_libraries(app PRIVATE lmb_qt6)   # or lmb_core, lmb_win32
```
