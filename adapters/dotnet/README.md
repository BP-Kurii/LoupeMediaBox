# LoupeMediaBox for .NET

A picture box for **images, video and audio**: zoom and pan, a layer tree with blend modes,
masks and Photoshop-like layer styles, text layers, a media player with a built-in control
panel, markers, synchronized views, and hooks for editing tools. Windows x64 and Linux x64.

| Package | What |
|---|---|
| `LoupeMediaBox.Core` | the box (`Lmb.LoupeMediaBox`) and the native library; no UI toolkit |
| `LoupeMediaBox.Wpf` | `Lmb.Wpf.LoupeMediaBoxControl` |
| `LoupeMediaBox.WinForms` | `Lmb.WinForms.LoupeMediaBoxControl` |
| `LoupeMediaBox.Avalonia` | `Lmb.Avalonia.LoupeMediaBoxControl` (Windows and Linux) |

```csharp
var view = new Lmb.Wpf.LoupeMediaBoxControl();
view.Layers.Add().Load("photo.jpg");   // or a video, SVG, PSD, ...
view.Zoom.ZoomFit();
view.Box.ZoomChange += (_, e) => Console.WriteLine(e.Value);
```

**Video and audio need FFmpeg** (versions 5 to 8, optional): on Windows a *shared* build
with its `bin` folder on `PATH` (or the DLLs next to the program), on Linux the system
package (`sudo apt install ffmpeg`). Without it images work and media files show
"ffmpeg not found". EPS/PDF use Ghostscript when it is installed.

License: Apache 2.0.
