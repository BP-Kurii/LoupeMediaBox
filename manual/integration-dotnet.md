# .NET: WinForms, WPF and Avalonia

[← Manual](README.md)

- [The packages](#the-packages)
- [WinForms](#winforms)
- [WPF](#wpf)
- [Avalonia](#avalonia)
- [Visual Studio designer](#visual-studio-designer)
- [Events](#events)
- [Data binding](#data-binding)
- [The box without a control](#the-box-without-a-control)
- [Deployment](#deployment)

## The packages

| NuGet package | Assembly | Namespace | Contents | Platforms |
|---|---|---|---|---|
| `Kurii.LoupeMediaBox` | `LoupeMediaBox.Core` | `Lmb` | the whole API (box, layers, events, images) and the native library | Windows, Linux |
| `Kurii.LoupeMediaBox.WinForms` | `LoupeMediaBox.WinForms` | `Lmb.WinForms` | `LoupeMediaBoxControl` (a `Control`) | Windows |
| `Kurii.LoupeMediaBox.Wpf` | `LoupeMediaBox.Wpf` | `Lmb.Wpf` | `LoupeMediaBoxControl` (a `FrameworkElement`) | Windows |
| `Kurii.LoupeMediaBox.Avalonia` | `LoupeMediaBox.Avalonia` | `Lmb.Avalonia` | `LoupeMediaBoxControl` (a `Panel`) | Windows, Linux, macOS |

```bash
dotnet add package Kurii.LoupeMediaBox.Wpf      # or .WinForms / .Avalonia; Kurii.LoupeMediaBox comes along
```

All target .NET 8 and run on any newer .NET (tested with .NET 8, 10 and 11). The names are the C++ names in PascalCase; events drop the "on"
(`onZoomChange` → `ZoomChange`).

All three controls offer `Box` (the complete API) and the shortcuts `Zoom`, `Layers`,
`ControlPanel`, `Markers`, `Document`, `Editing`, `Overlays`, `Hotkeys`, `Docks` and
`Minimap`, plus `SetDockWidget(side, control)` and `SetCustomControlPanel(control)`.

## WinForms

```csharp
using Lmb;
using Lmb.WinForms;

public partial class MainForm : Form
{
    public MainForm()
    {
        InitializeComponent();                 // the control placed in the designer: view
        view.Layers.Add().Load("photo.jpg");
        view.Zoom.PanLimit = PanLimit.Center;
        view.Box.ZoomChange += (_, e) => statusLabel.Text = $"{e.Value * 100:0} %";
        view.SetDockWidget(DockSide.Right, layersPanel);   // a panel as a dock area
    }
}
```

Without the designer:

```csharp
var view = new LoupeMediaBoxControl { Dock = DockStyle.Fill };
Controls.Add(view);
```

Fullscreen moves the control into a borderless form on the chosen monitor; pressing Alt
there shows the form's `MenuStrip`. Text input from input methods (IME) works.

## WPF

```xml
<Window x:Class="Viewer.MainWindow"
        xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        xmlns:lmb="clr-namespace:Lmb.Wpf;assembly=LoupeMediaBox.Wpf">
    <DockPanel>
        <Menu DockPanel.Dock="Top"> ... </Menu>
        <lmb:LoupeMediaBoxControl x:Name="View" PanLimit="Center" MinimapVisible="True" />
    </DockPanel>
</Window>
```

```csharp
public MainWindow()
{
    InitializeComponent();
    View.Layers.Add().Load("video.mp4");
    View.ControlPanel.Play();
    View.Box.MarkerAdd += (_, e) => Debug.WriteLine($"marker {e.Index} at {e.X}, {e.Y}");
}
```

The control renders into a `WriteableBitmap`. Dock contents are visual children of the
control; fullscreen moves the control into a borderless window and brings the window's main
`Menu` along on Alt.

## Avalonia

```xml
<Window xmlns:lmb="clr-namespace:Lmb.Avalonia;assembly=LoupeMediaBox.Avalonia" ...>
    <lmb:LoupeMediaBoxControl Name="View" />
</Window>
```

```csharp
View.Layers.Add().Load("photo.jpg");
```

Avalonia runs on Windows, Linux and macOS, so this is the way to a cross-platform .NET
application. In code inside an `Lmb.*` namespace, Avalonia's types like `Key`,
`PointerEventArgs` and `Color` collide with LoupeMediaBox's; use aliases
(`using AKey = Avalonia.Input.Key;`).

## Visual Studio designer

The WinForms and WPF controls appear in the Visual Studio toolbox (with an icon of a
picture with a play button) and can be placed on forms and windows like any control. The
**Properties window** shows the common settings in categories ("LoupeMediaBox: View",
"Zoom and pan", "Playback", "Control panel", "Markers", "Minimap", "Editing", "Document",
"Sync", "Behavior"): colors, zoom and pan, which control panel buttons the user gets, auto
hide and the timeline preview, markers, the minimap, editing, the document's size and name,
sync and fullscreen. The same settings are Avalonia styled properties.

### Layers, document and sync in the designer

The category "LoupeMediaBox: Content" says what the box starts with:

| Property | |
|---|---|
| `LayerDefinitions` | the layers, bottom first: files, groups (with `Children`) and texts, each with name, opacity, blend mode, visibility, tags, transform, a few adjustments and a full layer style (`Style`: drop shadow, glows, bevel, overlays, stroke, ...) |
| `LayerBaseDirectory` | the folder of relative sources: relative to the application's folder, or absolute |
| `DocumentFile` | a `.lmb` file (or a description `.json`) loaded before the layers |
| `SyncWith` | another LoupeMediaBox control: zoom, pan and markers are shared |

In WinForms, `LayerDefinitions` opens the collection editor; the style's sections expand in
the property grid, contours, gradients and patterns are drop-down lists of the presets. The
designer writes them into `InitializeComponent`, and the control builds them when it ends
(`EndInit`). In WPF and Avalonia they are written in XAML:

```xml
<Window xmlns:lmb="https://github.com/BP-Kurii/LoupeMediaBox" ...>
  <lmb:LoupeMediaBoxControl x:Name="left" LayerBaseDirectory="images" SyncWith="{x:Reference right}">
    <lmb:LoupeMediaBoxControl.LayerDefinitions>
      <lmb:LayerDefinition Source="background.jpg"/>
      <lmb:LayerDefinition Kind="Text" Text="Hello" FontSize="72" TextColor="White" X="80" Y="60">
        <lmb:LayerDefinition.Style>
          <lmb:LayerStyleDefinition>
            <lmb:LayerStyleDefinition.DropShadow>
              <lmb:DropShadowDefinition Enabled="True" Distance="6"/>
            </lmb:LayerStyleDefinition.DropShadow>
          </lmb:LayerStyleDefinition>
        </lmb:LayerDefinition.Style>
      </lmb:LayerDefinition>
    </lmb:LoupeMediaBoxControl.LayerDefinitions>
  </lmb:LoupeMediaBoxControl>
  <lmb:LoupeMediaBoxControl x:Name="right"/>
```

(Avalonia: `xmlns:lmb="clr-namespace:Lmb.Avalonia;assembly=LoupeMediaBox.Avalonia"` and
`xmlns:lmbcore="clr-namespace:Lmb;assembly=LoupeMediaBox.Core"` for the definitions;
`SyncWith="{Binding #right}"`.) Changing the list later builds the layers again;
`ApplyContent()` does it at once, `ContentWarnings` lists missing files. In code,
`LayerDefinition.ToDescription(list)` gives the [description](layers.md#descriptions-layers-from-json)
for `Box.Document.LoadDescription`.

In the designer the control does not load the native library; it draws a placeholder and
keeps the values you set. At run time they go to the box. In WPF they are dependency
properties, so they can also be set from styles and XAML.

The demo programs follow the usual Visual Studio layout (`Program.cs`, `Form.cs`,
`Form.Designer.cs` for WinForms; `App.xaml`, `Window.xaml` + code-behind for WPF). Open
`demo/dotnet/LoupeMediaBox.Demos.sln` to get the demos together with the library projects,
so the designer can find the controls.

## Events

```csharp
Box.ZoomChange += (_, e) => Debug.WriteLine(e.Value);         // ValueEventArgs<double>
Box.LayerAdd += (_, e) => Debug.WriteLine(e.Layer.Name);      // LayerEventArgs (Layer, Index)

Box.BeforeLayerRemove += (_, e) =>                            // BeforeLayerEventArgs
{
    if (MessageBox.Show($"Delete {e.Layer.Name}?", "", MessageBoxButtons.YesNo) != DialogResult.Yes)
        e.Cancel = true;
};

Box.EditPress += (_, e) => Paint(e.X, e.Y);                   // EditEventArgs
```

All events come on the UI thread. The complete list with their arguments is in
[docs/events.md](../docs/events.md) (C++ names; the .NET names drop the "on").

## Data binding

The designer properties bind in both directions. A value the user changes in the view (the
control panel's volume slider and mute button, speed, repeat, the minimap hotkey, ...) or
the program changes through `Box` (`view.Box.ControlPanel.Volume = 40`) comes back to the
property and from there to your view model, once per pass of the UI loop. Values the box
limits come back limited (a volume of 150 becomes 100).

- **WPF** (dependency properties) and **Avalonia** (styled properties): bind with
  `Mode=TwoWay`. A value from the box is set with `SetCurrentValue`, so your binding stays.
  ```xml
  <lmb:LoupeMediaBoxControl MinimapVisible="{Binding ShowMinimap, Mode=TwoWay}"
                            Volume="{Binding Volume, Mode=TwoWay}" />
  ```
- **WinForms:** the control implements `INotifyPropertyChanged`; bind with
  `DataSourceUpdateMode.OnPropertyChanged`:
  ```csharp
  view.DataBindings.Add(nameof(view.Volume), settings, nameof(settings.Volume),
                        false, DataSourceUpdateMode.OnPropertyChanged);
  ```
- The zoom factor and the visible part are not designer properties; follow them with the
  box's events (`ZoomChange`, `Pan`).
- **Everything else** (layers, adjustments, playback state) is reached through `Box` and
  its events; a view model wraps the parts it needs.

## The box without a control

`LoupeMediaBox.Core` alone works on Windows and Linux, for example in a console program or a
server:

```csharp
using Lmb;

using var box = new LoupeMediaBox();
box.SetViewportSize(800, 600);
box.Layers.Add().Load("photo.jpg");
box.Layers[0].Adjustments.Shadows = 0.5;
box.Save("brighter.jpg");                   // throws IOException on failure
var img = box.RenderToImage();              // Lmb.Image: Width, Height, Data (BGRA premultiplied)
```

`layer.Load(stream)` loads from a `Stream` (a `MemoryStream` without a copy).

## Deployment

- `lmb_core.dll` (Windows) / `liblmb_core.so` (Linux) must be found at run time: next to
  the program, in `runtimes/<rid>/native` (the NuGet package puts it there), or through the
  environment variable `LMB_CORE_LIBRARY`.
- Video and audio need FFmpeg on the target machine (on Windows its DLLs on `PATH` or next
  to the program), see [Getting started](getting-started.md#optional-programs-ffmpeg-and-ghostscript).
- If the program reports "Unable to load DLL 'lmb_core'", see
  [Tips: troubleshooting](tips.md#troubleshooting).
