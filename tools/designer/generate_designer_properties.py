#!/usr/bin/env python3
"""Generates the designer properties of every adapter from one table.

The same settings show up in Visual Studio's property grid (WinForms, WPF: category,
description, default), in Avalonia (StyledProperties), in Qt Designer (Q_PROPERTYs of the
C++ widget) and in PySide6's Qt Designer (Properties of the Python widget). Each one
forwards to the box. The .NET controls have no box in Visual Studio's designer process:
there they keep the values themselves.

    python3 tools/designer/generate_designer_properties.py           # write all files
    python3 tools/designer/generate_designer_properties.py --check   # fail if one is stale (CTest)

Outputs: adapters/dotnet/LoupeMediaBox.{WinForms,Wpf,Avalonia}/DesignerProperties.g.cs, and
the blocks between "BEGIN/END GENERATED DESIGNER PROPERTIES" in the Qt widget's header and in
loupemediabox/qt.py. The defaults must be the core's (tests/python/test_designer_defaults.py).
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WINFORMS = ROOT / "adapters/dotnet/LoupeMediaBox.WinForms/DesignerProperties.g.cs"
WPF = ROOT / "adapters/dotnet/LoupeMediaBox.Wpf/DesignerProperties.g.cs"
AVALONIA = ROOT / "adapters/dotnet/LoupeMediaBox.Avalonia/DesignerProperties.g.cs"
QT_HEADER = ROOT / "adapters/qt6/include/lmb/qt/loupe_media_box_widget.h"
PYSIDE = ROOT / "adapters/python/loupemediabox/qt.py"
DOTNET_CORE = ROOT / "adapters/dotnet/LoupeMediaBox.Core"

VIEW = "LoupeMediaBox: View"
ZOOM = "LoupeMediaBox: Zoom and pan"
PLAY = "LoupeMediaBox: Playback"
PANEL = "LoupeMediaBox: Control panel"
MARK = "LoupeMediaBox: Markers"
MINI = "LoupeMediaBox: Minimap"
EDIT = "LoupeMediaBox: Editing"
DOC = "LoupeMediaBox: Document"
SYNC = "LoupeMediaBox: Sync"
KEYS = "LoupeMediaBox: Behavior"

# (name, type, category, default, box member, description)
# type: bool / int / double / string / color / an enum of Lmb. The default must be the core's.
# The member is the .NET path (Zoom.FitOnLoad); C++ and Python use it in camelCase.
PROPERTIES = [
    ("BackgroundColor", "color", VIEW, (43, 43, 43), "BackgroundColor", "The color around the picture."),
    ("TransparencyBackground", "TransparencyBackground", VIEW, "Checkerboard", "TransparencyBackground",
     "What shows behind transparent pixels: a checkerboard or a solid color."),
    ("TransparencyColor", "color", VIEW, (255, 255, 255), "TransparencyColor",
     "The color behind transparent pixels (with TransparencyBackground SolidColor)."),
    ("CheckerColor1", "color", VIEW, (255, 255, 255), "CheckerColor1", "The first color of the checkerboard."),
    ("CheckerColor2", "color", VIEW, (204, 204, 204), "CheckerColor2", "The second color of the checkerboard."),
    ("CheckerSize", "int", VIEW, 8, "CheckerSize", "The size of a checkerboard square in pixels."),
    ("ShowMessages", "bool", VIEW, True, "ShowMessages", "Shows messages (e.g. a file that could not be loaded) in the view."),
    ("FitOnLoad", "bool", ZOOM, True, "Zoom.FitOnLoad", "Fits the picture into the view when the first one is loaded."),
    ("AutoFit", "bool", ZOOM, False, "Zoom.AutoFit", "Keeps a fitted picture fitted when the control is resized."),
    ("ZoomLocked", "bool", ZOOM, False, "Zoom.ZoomLocked", "The user cannot zoom with the mouse (the API still can)."),
    ("PanLocked", "bool", ZOOM, False, "Zoom.PanLocked", "The user cannot pan with the mouse (the API still can)."),
    ("PanAxis", "PanAxis", ZOOM, "Both", "Zoom.PanAxis", "The directions the user can pan in."),
    ("PanLimit", "PanLimit", ZOOM, "None", "Zoom.PanLimit", "How far the picture can be moved out of the view."),
    ("PanLimitMargin", "double", ZOOM, 32.0, "Zoom.PanLimitMargin",
     "With PanLimit Visible: how many pixels of the picture stay in view."),
    ("Interpolation", "Interpolation", ZOOM, "Auto", "Zoom.Interpolation",
     "How pixels are drawn when zoomed in: Auto (smooth), Nearest (pixel-exact) or Bilinear."),
    ("DownscaleFilter", "DownscaleFilter", ZOOM, "Mipmap", "Zoom.DownscaleFilter", "The filter used below 100 %."),
    ("EnhancedUpscaling", "bool", ZOOM, True, "Zoom.EnhancedUpscaling", "Smoother edges when zoomed in (with Interpolation Auto)."),
    ("MinZoom", "double", ZOOM, 0.01, "Zoom.MinFactor", "The smallest zoom factor (1 = 100 %)."),
    ("MaxZoom", "double", ZOOM, 256.0, "Zoom.MaxFactor", "The largest zoom factor (1 = 100 %)."),
    ("ZoomStep", "double", ZOOM, 1.25, "Zoom.Step", "The factor of one mouse wheel step."),
    ("AutoPlay", "bool", PLAY, False, "ControlPanel.AutoPlay", "Starts playing when a video or audio file is loaded."),
    ("Repeat", "bool", PLAY, False, "ControlPanel.Repeat", "Starts again at the end."),
    ("Muted", "bool", PLAY, False, "ControlPanel.Muted", "No sound."),
    ("Volume", "double", PLAY, 100.0, "ControlPanel.Volume", "The volume (0 to 100)."),
    ("Speed", "double", PLAY, 1.0, "ControlPanel.Speed", "The playback speed (0.1 to 5); the pitch stays."),
    ("TimeRangesEnabled", "bool", PLAY, True, "ControlPanel.TimeRangesEnabled",
     "Plays only the time ranges when there are some (false: the whole timeline)."),
    ("StillEnhancement", "bool", PLAY, True, "ControlPanel.StillEnhancement", "A sharper, less noisy picture of a paused video frame."),
    ("StillEnhancementRadius", "int", PLAY, 0, "ControlPanel.StillEnhancementRadius",
     "Neighbor frames on each side for the paused picture (1 to 8; 0: automatic)."),
    ("HardwareDecoding", "HardwareDecoding", PLAY, "Off", "HardwareDecoding", "Decodes video on the GPU (off: the CPU)."),
    ("ControlPanelEnabled", "bool", PANEL, True, "ControlPanel.Enabled", "Shows the built-in control panel for video and audio."),
    ("ControlPanelAutoHide", "bool", PANEL, True, "ControlPanel.AutoHide", "The control panel fades out while the mouse rests."),
    ("ControlPanelAutoHideDelay", "double", PANEL, 2.0, "ControlPanel.AutoHideDelay",
     "Seconds without mouse movement before the control panel fades out."),
    ("ControlPanelOpacity", "double", PANEL, 1.0, "ControlPanel.Opacity", "The opacity of the control panel (0 to 1)."),
    ("AllowSeek", "bool", PANEL, True, "ControlPanel.AllowSeek", "The user can seek on the timeline."),
    ("AllowFrameStep", "bool", PANEL, True, "ControlPanel.AllowFrameStep", "The frame back / forward buttons."),
    ("AllowSpeedChange", "bool", PANEL, True, "ControlPanel.AllowSpeedChange", "The speed button."),
    ("AllowVolumeChange", "bool", PANEL, True, "ControlPanel.AllowVolumeChange", "The mute button and the volume slider."),
    ("AllowRepeatChange", "bool", PANEL, True, "ControlPanel.AllowRepeatChange", "The repeat button."),
    ("AllowTimeRangeEdit", "bool", PANEL, True, "ControlPanel.AllowTimeRangeEdit",
     "The time range buttons and dragging the edges of a range."),
    ("HoverPreview", "bool", PANEL, True, "ControlPanel.HoverPreview", "A picture of the frame under the mouse above the timeline."),
    ("HoverPreviewWidth", "double", PANEL, 160.0, "ControlPanel.HoverPreviewWidth", "The width of that picture (48 to 480)."),
    ("HoverPreviewExact", "bool", PANEL, False, "ControlPanel.HoverPreviewExact",
     "The exact frame under the mouse (slower) instead of the nearest keyframe."),
    ("MarkersEnabled", "bool", MARK, False, "Markers.Enabled", "The user can set markers by clicking."),
    ("MarkerStyle", "MarkerStyle", MARK, "Crosshair", "Markers.Style", "How markers look."),
    ("MarkersNumbered", "bool", MARK, True, "Markers.Numbered", "Markers show their number."),
    ("MarkerColorMode", "MarkerColorMode", MARK, "Single", "Markers.ColorMode",
     "One color for all markers, or a color sequence."),
    ("MarkerColor", "color", MARK, (255, 210, 63), "Markers.Color", "The color of the markers."),
    ("MarkerSize", "double", MARK, 7.0, "Markers.Size", "The radius of a marker in pixels."),
    ("MarkerLineWidth", "double", MARK, 1.5, "Markers.LineWidth", "The line width of a marker in pixels."),
    ("MinimapVisible", "bool", MINI, False, "Minimap.Visible", "Shows an overview of the picture with the visible part."),
    ("MinimapCorner", "MinimapCorner", MINI, "TopRight", "Minimap.Corner", "The corner of the minimap."),
    ("MinimapSize", "double", MINI, 200.0, "Minimap.Size", "The longest side of the minimap in pixels."),
    ("MinimapOpacity", "double", MINI, 0.9, "Minimap.Opacity", "The opacity of the minimap (0 to 1)."),
    ("MinimapClickToJump", "bool", MINI, True, "Minimap.ClickToJump", "A click in the minimap moves the view there."),
    ("MinimapZoomSlider", "bool", MINI, False, "Minimap.ZoomSlider", "A zoom slider below the minimap."),
    ("MinimapAutoHide", "bool", MINI, True, "Minimap.AutoHide", "Hides the minimap while the whole picture is in view."),
    ("EditingEnabled", "bool", EDIT, False, "Editing.Enabled", "Mouse input goes to the Edit events (for painting tools) instead of panning."),
    ("EditingButton", "MouseButton", EDIT, "Left", "Editing.Button", "The mouse button that edits."),
    ("PixelGrid", "bool", EDIT, False, "Editing.PixelGrid", "Shows the pixel grid when zoomed in far."),
    ("PixelGridMinZoom", "double", EDIT, 8.0, "Editing.PixelGridMinZoom", "The zoom factor from which the pixel grid shows."),
    ("BrushCursor", "bool", EDIT, False, "Editing.BrushCursor", "Shows a brush outline at the mouse."),
    ("BrushRadius", "double", EDIT, 12.0, "Editing.BrushRadius", "The radius of the brush outline in picture pixels."),
    ("BrushExactMinZoom", "double", EDIT, 8.0, "Editing.BrushExactMinZoom",
     "The zoom factor from which the brush outline follows the pixel grid."),
    ("HidePointer", "bool", EDIT, False, "Editing.HidePointer", "Hides the mouse pointer while the brush outline shows."),
    ("DocumentWidth", "int", DOC, 0, "Document.Width",
     "The document's width in pixels (0 with the height: the first picture sets the size)."),
    ("DocumentHeight", "int", DOC, 0, "Document.Height",
     "The document's height in pixels (0 with the width: the first picture sets the size)."),
    ("DocumentName", "string", DOC, "", "Document.Name", "The document's name (saved in .lmb files)."),
    ("DocumentChannels", "int", DOC, 4, "Document.Channels", "What the document holds: 1 gray, 3 RGB, 4 RGBA."),
    ("GlobalLightAngle", "double", DOC, 120.0, "Document.GlobalLightAngle",
     "The angle of the global light of the layer styles (degrees)."),
    ("GlobalLightAltitude", "double", DOC, 30.0, "Document.GlobalLightAltitude",
     "The altitude of the global light of the layer styles (0 to 90 degrees)."),
    ("SyncZoom", "bool", SYNC, True, "Sync.Zoom", "Synced boxes share the zoom."),
    ("SyncPan", "bool", SYNC, True, "Sync.Pan", "Synced boxes share the visible part."),
    ("SyncMarkers", "bool", SYNC, True, "Sync.Markers", "Synced boxes share the markers."),
    ("SyncMode", "SyncMode", SYNC, "Relative", "Sync.Mode",
     "Relative: the same spot at the same relative size, whatever the picture sizes. Absolute: pixels and zoom as they are."),
    ("AllowFullscreen", "bool", KEYS, True, "AllowFullscreen", "The user can switch to fullscreen (button, double click, key)."),
    ("FullscreenHideCursor", "bool", KEYS, True, "FullscreenHideCursor", "Hides the mouse pointer in fullscreen while it rests."),
    ("FullscreenMenuOnAlt", "bool", KEYS, True, "FullscreenMenuOnAlt", "The Alt key shows the window's menu in fullscreen."),
    ("DoubleClickAction", "DoubleClickAction", KEYS, "None", "DoubleClickAction", "What a double click does."),
    ("HotkeysEnabled", "bool", KEYS, True, "Hotkeys.Enabled", "The keyboard shortcuts of the box (zoom, play, ...)."),
]

HEADER = """// <auto-generated>
// Generated by tools/designer/generate_designer_properties.py: edit the table there, then run it.
// </auto-generated>
"""
BEGIN = "BEGIN GENERATED DESIGNER PROPERTIES"
END = "END GENERATED DESIGNER PROPERTIES"
SIMPLE = ("bool", "int", "double", "string", "color")


def camel(name):
    return name[0].lower() + name[1:]


def member_path(member):
    return ".".join(camel(p) for p in member.split("."))


def enums():
    """name -> [(value name, number)] from the .NET binding (it mirrors the C API's enums)."""
    out = {}
    for f in sorted(DOTNET_CORE.glob("*.cs")):
        for m in re.finditer(r"public enum (\w+)(?:\s*:\s*\w+)?\s*\{([^}]*)\}", f.read_text(encoding="utf-8")):
            values, n = [], 0
            for item in m.group(2).split(","):
                item = re.sub(r"//.*", "", item).strip()
                if not item:
                    continue
                name, _, num = item.partition("=")
                if num.strip():
                    try:
                        n = int(num.strip(), 0)
                    except ValueError:  # (character codes, expressions: enums the designers don't use)
                        break
                values.append((name.strip(), n))
                n += 1
            out[m.group(1)] = values
    return out


def cs_type(t, color):
    return {"bool": "bool", "int": "int", "double": "double", "string": "string", "color": color}.get(t, "Lmb." + t)


def cs_literal(t, value):
    if t == "bool":
        return "true" if value else "false"
    if t == "int":
        return str(value)
    if t == "double":
        return repr(float(value))
    if t == "string":
        return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'
    return f"Lmb.{t}.{value}"


# ---- .NET ----------------------------------------------------------------------------------

def winforms():
    out = [HEADER, "using System.ComponentModel;", "", "namespace Lmb.WinForms;", "",
           "public partial class LoupeMediaBoxControl", "{"]
    for name, t, cat, default, member, desc in PROPERTIES:
        typ = cs_type(t, "System.Drawing.Color")
        if t == "color":
            r, g, b = default
            attr = f'DefaultValue(typeof(System.Drawing.Color), "{r}, {g}, {b}")'
            fallback = f"System.Drawing.Color.FromArgb({r}, {g}, {b})"
            get = f"FromLmb(box.{member})"
            setv = "ToLmb(value)"
        else:
            attr = f"DefaultValue({cs_literal(t, default)})"
            fallback = cs_literal(t, default)
            get = f"box.{member}"
            setv = "value ?? \"\"" if t == "string" else "value"
        out += [
            f'    [Category("{cat}"), Description("{desc}"), {attr}]',
            f"    public {typ} {name}",
            "    {",
            f"        get => box != null ? {get} : DesignValue({fallback});",
            "        set",
            "        {",
            "            if (box != null)",
            "            {",
            "                if (AcceptsValue())",
            f"                    box.{member} = {setv};",
            "            }",
            "            else",
            "                SetDesignValue(value);",
            "        }",
            "    }",
            "",
        ]
    out += ["    // the values the box holds now; PropertyChanged for each one that changed (LoupeMediaBoxControl.cs)",
            "    private void RefreshDesignerProperties()", "    {", "        if (box == null)", "            return;"]
    for i, (name, t, *_rest) in enumerate(PROPERTIES):
        out.append(f"        Notify({i}, nameof({name}), {name});")
    out += ["        RaisePropertyChanges();", "    }", f"    private const int DesignerPropertyCount = {len(PROPERTIES)};", "}"]
    return "\n".join(out) + "\n"


def wpf():
    out = [HEADER, "using System.ComponentModel;", "using System.Windows;", "", "namespace Lmb.Wpf;", "",
           "public partial class LoupeMediaBoxControl", "{"]
    for name, t, cat, default, member, desc in PROPERTIES:
        typ = cs_type(t, "System.Windows.Media.Color")
        if t == "color":
            r, g, b = default
            fallback = f"System.Windows.Media.Color.FromRgb({r}, {g}, {b})"
            apply = f"b.{member} = ToLmb(({typ})v)"
            read = f"FromLmb(box.{member})"
        else:
            fallback = cs_literal(t, default)
            apply = f"b.{member} = ({typ})v"
            read = f"box.{member}"
        out += [
            f"    public static readonly DependencyProperty {name}Property = DependencyProperty.Register(",
            f"        nameof({name}), typeof({typ}), typeof(LoupeMediaBoxControl),",
            f"        new PropertyMetadata({fallback}, (d, e) => ((LoupeMediaBoxControl)d).Apply(e.NewValue, (b, v) => {apply})));",
            f'    [Category("{cat}"), Description("{desc}")]',
            f"    public {typ} {name}",
            "    {",
            f"        get => box != null ? {read} : ({typ})GetValue({name}Property);",
            f"        set => SetValue({name}Property, value);",
            "    }",
            "",
        ]
    out += ["    // the values the box holds now into the dependency properties (two-way bindings follow)",
            "    private void RefreshDesignerProperties()", "    {", "        if (box == null)", "            return;",
            "        syncingFromBox = true;", "        try", "        {"]
    for name, t, *_rest in PROPERTIES:
        member = _rest[2]
        read = f"FromLmb(box.{member})" if t == "color" else f"box.{member}"
        out.append(f"            SyncFromBox({name}Property, {read});")
    out += ["        }", "        finally", "        {", "            syncingFromBox = false;", "        }", "    }", "}"]
    return "\n".join(out) + "\n"


def avalonia():
    out = [HEADER, "using System.ComponentModel;", "using Avalonia;", "", "namespace Lmb.Avalonia;", "",
           "public partial class LoupeMediaBoxControl", "{"]
    handlers = []
    for name, t, cat, default, member, desc in PROPERTIES:
        typ = cs_type(t, "global::Avalonia.Media.Color")
        if t == "color":
            r, g, b = default
            fallback = f"global::Avalonia.Media.Color.FromRgb({r}, {g}, {b})"
            read = f"FromLmb(Box.{member})"
            apply = f"c.Box.{member} = ToLmb(e.GetNewValue<{typ}>())"
        else:
            fallback = cs_literal(t, default)
            read = f"Box.{member}"
            apply = f"c.Box.{member} = e.GetNewValue<{typ}>()" + (' ?? ""' if t == "string" else "")
        out += [
            f"    public static readonly StyledProperty<{typ}> {name}Property =",
            f"        AvaloniaProperty.Register<LoupeMediaBoxControl, {typ}>(nameof({name}), {fallback});",
            f'    [Category("{cat}"), Description("{desc}")]',
            f"    public {typ} {name}",
            "    {",
            f"        get => {read};",
            f"        set => SetValue({name}Property, value);",
            "    }",
            "",
        ]
        handlers.append(f"        {name}Property.Changed.AddClassHandler<LoupeMediaBoxControl>((c, e) => {{ if (!c.syncingFromBox) {apply}; }});")
    out += ["    // the values the box holds now into the styled properties (two-way bindings follow)",
            "    private void RefreshDesignerProperties()", "    {", "        syncingFromBox = true;", "        try", "        {"]
    for name, t, _cat, _default, member, _desc in PROPERTIES:
        read = f"FromLmb(Box.{member})" if t == "color" else f"Box.{member}"
        out.append(f"            SyncFromBox({name}Property, {read});")
    out += ["        }", "        finally", "        {", "            syncingFromBox = false;", "        }", "    }", ""]
    out += ["    // forwards every change (code, XAML, styles, bindings) to the box", "    static partial void RegisterDesignerProperties()",
            "    {"] + handlers + ["    }", "}"]
    return "\n".join(out) + "\n"


# ---- Qt (C++) ------------------------------------------------------------------------------

QT_TAKEN = {"backgroundColor", "transparencyBackground"}  # (public reference members of the widget)


def qt_getter(name):
    n = camel(name)
    return n + "Setting" if n in QT_TAKEN else n


def qt_blocks(all_enums):
    used = []
    for _, t, *_ in PROPERTIES:
        if t not in SIMPLE and t not in used:
            used.append(t)
    props, defs = [], []
    for t in used:
        values = ", ".join(f"{v} = {n}" for v, n in all_enums[t])
        defs += [f"    enum class {t} {{ {values} }};", f"    Q_ENUM({t})"]
    for name, t, _cat, _default, member, desc in PROPERTIES:
        n, g, path = camel(name), qt_getter(name), "core_->" + member_path(member)
        qtype = {"bool": "bool", "int": "int", "double": "double", "string": "QString", "color": "QColor"}.get(t, t)
        props.append(f"    Q_PROPERTY({qtype} {n} READ {g} WRITE set{name})")
        defs.append(f"    // {desc}")
        if t == "color":
            defs += [f"    QColor {g}() const {{ const lmb::Color c = {path}.get(); return QColor(c.r, c.g, c.b, c.a); }}",
                     f"    void set{name}(const QColor& c) {{ {path} = lmb::Color::fromRgba(static_cast<std::uint8_t>(c.red()), "
                     "static_cast<std::uint8_t>(c.green()), static_cast<std::uint8_t>(c.blue()), static_cast<std::uint8_t>(c.alpha())); }"]
        elif t == "string":
            defs += [f"    QString {g}() const {{ return QString::fromStdString({path}.get()); }}",
                     f"    void set{name}(const QString& v) {{ {path} = v.toStdString(); }}"]
        elif t in ("bool", "int", "double"):
            defs += [f"    {qtype} {g}() const {{ return {path}.get(); }}",
                     f"    void set{name}({qtype} v) {{ {path} = v; }}"]
        else:
            defs += [f"    {t} {g}() const {{ return static_cast<{t}>({path}.get()); }}",
                     f"    void set{name}({t} v) {{ {path} = static_cast<lmb::{t}>(v); }}"]
    return props, defs


def replace_block(text, marker, lines, indent):
    pattern = re.compile(rf"(^[ \t]*(?://|#) {BEGIN}{re.escape(marker)}\n).*?(^[ \t]*(?://|#) {END}{re.escape(marker)}\n)", re.S | re.M)
    if not pattern.search(text):
        raise SystemExit(f"markers '{BEGIN}{marker}' missing")
    body = "".join(line + "\n" for line in lines)
    return pattern.sub(lambda m: m.group(1) + body + m.group(2), text, count=1)


def qt_header(all_enums):
    props, defs = qt_blocks(all_enums)
    text = QT_HEADER.read_text(encoding="utf-8")
    text = replace_block(text, " (Q_PROPERTY)", props, "    ")
    return replace_block(text, " (accessors)", defs, "    ")


# ---- PySide6 -------------------------------------------------------------------------------

def pyside():
    lines = []
    for name, t, _cat, _default, member, desc in PROPERTIES:
        kind = {"bool": "bool", "int": "int", "double": "float", "string": "str", "color": "QColor"}.get(t, "int")
        note = "" if t in SIMPLE else f"  # {t}"
        lines.append(f'    {camel(name)} = _QtProperty("{member_path(member)}", {kind}, "{desc}"){note}')
    text = PYSIDE.read_text(encoding="utf-8")
    return replace_block(text, "", lines, "    ")


def main():
    check = "--check" in sys.argv
    all_enums = enums()
    stale = []
    for path, text in ((WINFORMS, winforms()), (WPF, wpf()), (AVALONIA, avalonia()), (QT_HEADER, qt_header(all_enums)),
                       (PYSIDE, pyside())):
        if check:
            if not path.exists() or path.read_text(encoding="utf-8") != text:
                stale.append(path)
        elif not path.exists() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8")
    if stale:
        for p in stale:
            print(f"stale: {p.relative_to(ROOT)} (run tools/designer/generate_designer_properties.py)")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
