# Demo applications

Three applications, each for several hosts:

| App | C++ (`demo/cpp/<app>/`) | Python (`demo/python/<app>/`) | .NET (`demo/dotnet/<app>/`) |
|-----|------|--------|------|
| `mediaplayer`: playlist, control panel (built-in or own), time ranges, speed, volume, fullscreen, enhanced still, effects | `qt6/`, `win32/` | `qt/` (PySide6), `tk/` | `wpf/`, `winforms/`, `avalonia/` |
| `imageeditor`: layers panel, groups, styles, masks, transforms, effects, document, .lmb, export, docks | `qt6/`, `win32/` | `qt/`, `tk/` | `wpf/`, `winforms/`, `avalonia/` |
| `mask_paint`: pixel-exact brush, brush cursor, class colors, mask over the image, undo, save the mask | `qt6/`, `win32/` | `qt/`, `tk/` | `wpf/`, `winforms/`, `avalonia/` |

Each app folder holds the sources per host and a `bin/` folder with a release build, the
LoupeMediaBox core library and the adapter. `bin/` is build output (not in git):

```bash
./build_demos.sh          # Linux: the Qt6 demos, the Win32 demos (if MinGW-w64 is installed), Python, .NET
./demo/cpp/mediaplayer/bin/linux-qt6/lmb_demo_mediaplayer_qt6 video.mp4
./demo/cpp/imageeditor/bin/linux-qt6/lmb_demo_imageeditor_qt6 picture.jpg
./demo/cpp/mask_paint/bin/linux-qt6/lmb_demo_maskpaint_qt6 picture.jpg
```

On Windows: `build_demos.bat` (Visual Studio 2022 or newer, CMake, Python 3, the .NET 8 SDK; for the
Qt6 demos `set QT_DIR=C:\Qt\6.x\msvc2022_64` first). It builds into `build\windows-msvc`
and fills `bin\windows-win32`, `bin\windows-qt6` (with windeployqt), `bin\windows-wpf`, ...

The folders per app: `bin/linux-qt6`, `bin/windows-win32`, `bin/windows-qt6` (C++),
`bin/` with the `loupemediabox` package (Python), `bin/linux-avalonia`, `bin/windows-avalonia`,
`bin/windows-wpf`, `bin/windows-winforms` (.NET).

In Visual Studio open `demo/dotnet/LoupeMediaBox.Demos.sln` (all .NET demos plus the library
projects they use), not a single `.csproj`: then the library is built along with the demo. The
WinForms windows open in the Forms designer (`<Form>.cs` + `<Form>.Designer.cs`), the WPF ones
in the XAML designer (`<Window>.xaml`); the LoupeMediaBox control shows a placeholder there and
its settings are in the property grid under "LoupeMediaBox: ...". The native library
(`lmb_core.dll`) is looked up next to the program, in `LMB_CORE_LIBRARY`, then in a build of
this repository (`build/*/bin`).

Every demo has a headless self test (`--selftest`), run by CTest.
