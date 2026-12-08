// The toolkit-independent part of the image editor demo (Avalonia, WPF and WinForms link
// this file): documents, the layer tree, brush / eraser / mask painting on the library's
// editing hooks, and undo. The library ships no tools; they are built here on LockPixels
// and the edit events.

using System.IO;
using Lmb;

namespace Lmb.Demo.ImageEditor;

public enum Tool { Hand, Move, Brush, Eraser, MaskHide, MaskReveal, SelectRect, SelectEllipse, SelectLasso, SelectWand, Text }

public sealed class EditorCore
{
    public static readonly (Tool Tool, string Label)[] Tools =
    {
        (Tool.Hand, "Hand (pan)"), (Tool.Move, "Move layer"), (Tool.Brush, "Brush"), (Tool.Eraser, "Eraser"),
        (Tool.MaskHide, "Mask: hide"), (Tool.MaskReveal, "Mask: reveal"), (Tool.SelectRect, "Select: rectangle"),
        (Tool.SelectEllipse, "Select: ellipse"), (Tool.SelectLasso, "Select: lasso"), (Tool.SelectWand, "Select: magic wand"),
        (Tool.Text, "Text"),
    };
    private static readonly string[] FontChoices =
    {
        "DejaVu Sans", "Noto Sans", "Noto Serif", "Liberation Serif", "Ubuntu", "Arial", "Times New Roman", "Georgia", "Verdana", "Segoe UI", "Courier New",
    };
    // (label, property of Adjustments, minimum, maximum): the effects window
    public static readonly (string Label, string Name, double Min, double Max)[] Effects =
    {
        ("Brightness", nameof(Adjustments.Brightness), -1, 1), ("Contrast", nameof(Adjustments.Contrast), 0, 3),
        ("Gamma", nameof(Adjustments.Gamma), 0.2, 3), ("Saturation", nameof(Adjustments.Saturation), 0, 3),
        ("Hue", nameof(Adjustments.Hue), -180, 180), ("Shadows", nameof(Adjustments.Shadows), 0, 1),
        ("Highlights", nameof(Adjustments.Highlights), 0, 1), ("Sharpen", nameof(Adjustments.Sharpen), 0, 3),
        ("Denoise", nameof(Adjustments.DenoiseLumaSpatial), 0, 10),
    };

    private readonly LoupeMediaBox box;
    private readonly Action changed;
    private readonly Action<string> message;
    // a layer's pixels (or mask) before a stroke, or a text edit (Text: the settings before; null: the layer was made by it)
    private sealed record UndoStep(Layer Layer, bool Mask, Image? Before, bool TextEdit = false, TextSettings? Text = null, LayerStyle? Style = null);
    private readonly List<UndoStep> undo = new();
    private bool painting, moving;
    private PointF last;
    private int counter;
    private (Image Image, int X, int Y)? clip; // the clipboard inside the program

    public EditorCore(LoupeMediaBox box, Action onChange, Action<string> onMessage)
    {
        this.box = box;
        changed = onChange;
        message = onMessage;
        Selection = new Selection(box);
        TextTool = new TextTool(box, () => changed(), (l, before) => PushUndo(new UndoStep(l, false, null, true, before)), Undo);
        box.EditHover += (_, e) =>
        {
            if (Tool == Tool.Text)
                TextTool.Hover(e.Image);
        };
        box.EditLeave += (_, _) => TextTool.Hover(null);
        box.FullscreenChange += (_, e) => FullscreenPanels(e.Value);
        box.LayerRemove += (_, e) => // (a removed layer, by whoever: not the current one any more)
        {
            if (e.Layer == Current)
                Current = null;
            undo.RemoveAll(s => s.Layer == e.Layer);
        };
        box.DocumentSizeChange += (_, e) =>
        {
            if (e.Value.Width != Selection.Width || e.Value.Height != Selection.Height)
                Selection.Resize(e.Value.Width, e.Value.Height);
        };
        box.TransparencyBackground = TransparencyBackground.Checkerboard;
        box.Editing.PixelGrid = true;
        box.Editing.BrushRadius = 8;
        box.EditPress += (_, e) => StrokeStart(e.Image, e.Modifiers);
        box.EditMove += (_, e) => StrokeMove(e.Image);
        box.EditRelease += (_, _) => StrokeEnd();
        box.LayerAdd += (_, _) => changed();
        box.LayerRemove += (_, _) => changed();
        box.LayerReorder += (_, _) => changed();
        box.LayerVisibilityChange += (_, _) => changed();
        SetTool(Tool.Hand);
    }

    public LoupeMediaBox Box => box;
    public Selection Selection { get; }
    public TextTool TextTool { get; }

    // ---- the layer style dialog (the library draws Photoshop's layer effects) ----
    // values by path ("dropShadow.distance") as JSON nodes, set live on the layer; cancel puts the
    // old style back, commit makes it an undo step
    private Layer? styleLayer;
    private LayerStyle? styleBefore;
    public bool StyleBegin()
    {
        if (Current == null)
            return false;
        styleLayer = Current;
        styleBefore = Current.Style;
        return true;
    }
    // the object holding the last part of a path ("moreStrokes.0.size": an index into a list); null: none
    private static System.Text.Json.Nodes.JsonObject? Parent(System.Text.Json.Nodes.JsonObject root, string path, out string last)
    {
        var parts = path.Split('.');
        System.Text.Json.Nodes.JsonNode? node = root;
        for (int i = 0; i < parts.Length - 1 && node != null; ++i)
            node = node is System.Text.Json.Nodes.JsonArray a
                ? (int.TryParse(parts[i], out int k) && k >= 0 && k < a.Count ? a[k] : null)
                : node[parts[i]];
        last = parts[^1];
        return node as System.Text.Json.Nodes.JsonObject;
    }
    public System.Text.Json.Nodes.JsonNode? StyleValue(string path)
    {
        var data = styleLayer!.Style.Data;
        var v = Parent(data, path, out var last)?[last];
        // (an own pattern: the Image itself; DeepClone would serialize it)
        return v is System.Text.Json.Nodes.JsonValue j && j.TryGetValue(out Image? img) ? System.Text.Json.Nodes.JsonValue.Create(img) : v?.DeepClone();
    }
    public bool SetStyleValue(string path, System.Text.Json.Nodes.JsonNode? value)
    {
        if (styleLayer == null || !styleLayer.IsValid)
            return false;
        var style = styleLayer.Style;
        var node = Parent(style.Data, path, out var last);
        if (node == null || !node.ContainsKey(last))
            return false;
        node[last] = value is System.Text.Json.Nodes.JsonValue j && j.TryGetValue(out Image? img) ? System.Text.Json.Nodes.JsonValue.Create(img) : value?.DeepClone();
        styleLayer.Style = style;
        return true;
    }
    /// <summary>The dialog's entries: every schema section, plus one per effect of a kind added with "Add another"
    /// ("Drop Shadow 2": prefix "moreDropShadows.0", index 0; prefix + "." + field key = the path).</summary>
    public List<(string Label, string Prefix, System.Text.Json.Nodes.JsonObject Section, int Index)> StyleEntries()
    {
        var list = new List<(string, string, System.Text.Json.Nodes.JsonObject, int)>();
        foreach (var node in LayerStyle.Schema["sections"]!.AsArray())
        {
            var sec = node!.AsObject();
            string label = (string)sec["label"]!, key = (string)sec["key"]!, more = (string?)sec["more"] ?? "";
            list.Add((label, key, sec, -1));
            if (more.Length > 0 && styleLayer != null)
                for (int i = 0; i < styleLayer.Style.Data[more]!.AsArray().Count; ++i)
                    list.Add(($"{label} {i + 2}", $"{more}.{i}", sec, i));
        }
        return list;
    }
    public IEnumerable<Lmb.Demo.StyleEntry> StyleEntriesForDialog() =>
        StyleEntries().Select(e => new Lmb.Demo.StyleEntry(e.Label, e.Prefix, e.Section, e.Index));
    /// <summary>Another effect of a section's kind (switched on), or one of the added ones removed.</summary>
    public bool StyleAddMore(string section)
    {
        if (styleLayer is not { IsValid: true })
            return false;
        var style = styleLayer.Style;
        try
        {
            style.AddMore(section);
        }
        catch (ArgumentException)
        {
            return false;
        }
        styleLayer.Style = style;
        return true;
    }
    public bool StyleRemoveMore(string section, int index)
    {
        if (styleLayer is not { IsValid: true })
            return false;
        var style = styleLayer.Style;
        var sec = LayerStyle.Schema["sections"]!.AsArray().Select(n => n!.AsObject()).FirstOrDefault(o => (string)o["key"]! == section);
        var more = (string?)sec?["more"] ?? "";
        if (more.Length == 0 || style.Data[more] is not System.Text.Json.Nodes.JsonArray items || index < 0 || index >= items.Count)
            return false;
        items.RemoveAt(index);
        styleLayer.Style = style;
        return true;
    }
    /// <summary>A pattern field from an image file (the dialog's "Load image..."); its value is then an Image.</summary>
    public bool StyleLoadPattern(string path, string file)
    {
        var img = Image.Load(file);
        return img != null && SetStyleValue(path, System.Text.Json.Nodes.JsonValue.Create(img));
    }
    public void StyleCancel()
    {
        if (styleLayer is { IsValid: true } && styleBefore != null)
            styleLayer.Style = styleBefore;
        styleLayer = null;
    }
    public void StyleCommit()
    {
        if (styleLayer is { IsValid: true } && styleBefore != null &&
            styleLayer.Style.Data.ToJsonString() != styleBefore.Data.ToJsonString())
            PushUndo(new UndoStep(styleLayer, false, null, false, null, styleBefore));
        styleLayer = null;
        changed();
    }

    /// <summary>Fullscreen: the tool bar and the layers show when the pointer reaches their edge.</summary>
    public void FullscreenPanels(bool fullscreen)
    {
        box.Docks.Left.Mode = fullscreen ? DockMode.AutoReveal : DockMode.Pinned;
        box.Docks.Right.Mode = fullscreen ? DockMode.AutoReveal : DockMode.Pinned;
    }

    private void PushUndo(UndoStep s)
    {
        undo.Add(s);
        if (undo.Count > 30)
            undo.RemoveAt(0);
        changed();
    }
    public int WandTolerance = 32;
    public Layer? Current { get; private set; }
    public Tool Tool { get; private set; }
    public (byte R, byte G, byte B, byte A) Color = (220, 40, 40, 255);
    public double Strength = 1.0;

    // ---- documents ----
    public void NewDocument(int w, int h)
    {
        TextTool.Finish();
        box.Layers.Clear();
        undo.Clear();
        box.Document.SetSize(w, h);
        var bg = box.Layers.Add();
        bg.Name = "Background";
        var white = new Image(w, h);
        Array.Fill(white.Data, (byte)255);
        bg.SetImage(white);
        Select(bg);
        box.Zoom.ZoomFit();
    }

    public bool OpenImage(string path) // a new document from one picture (PSD/TIFF: its layers)
    {
        TextTool.Finish();
        box.Layers.Clear();
        box.Document.Reset();
        undo.Clear();
        try
        {
            Select(box.Layers.AddLayered(path));
            return true;
        }
        catch (IOException e)
        {
            message(e.Message);
            return false;
        }
    }

    public Layer? ImportLayer(string path)
    {
        var l = TargetStack().Add();
        if (!l.Load(path))
        {
            message(l.ErrorMessage);
            return null;
        }
        l.Name = System.IO.Path.GetFileNameWithoutExtension(path);
        Select(l);
        return l;
    }

    public bool SaveLmb(string path) => Try(() => box.Document.Save(path));
    public bool ExportPicture(string path) => Try(() => box.Save(path));

    public bool OpenLmb(string path)
    {
        TextTool.Finish();
        undo.Clear();
        if (!Try(() => box.Document.Load(path)))
            return false;
        Select(box.Layers.Count > 0 ? box.Layers[box.Layers.Count - 1] : null);
        return true;
    }

    private bool Try(Action a)
    {
        try
        {
            a();
            return true;
        }
        catch (IOException e)
        {
            message(e.Message);
            return false;
        }
    }

    // ---- layers ----
    public void Select(Layer? l)
    {
        if (l != TextTool.Layer)
            TextTool.Finish();
        Current = l;
        changed();
    }

    public Layers StackOf(Layer l) => l.Parent?.Children ?? box.Layers;

    public Layers TargetStack() // new layers go above the current one, into its group
    {
        if (Current is { IsGroup: true })
            return Current.Children;
        return Current?.Parent?.Children ?? box.Layers;
    }

    public Layer AddEmptyLayer()
    {
        var s = box.Document.Size;
        if (s.IsEmpty)
            s = new SizeI(800, 600);
        var l = TargetStack().Add();
        l.Name = $"Layer {++counter}";
        l.SetImage(new Image(s.Width, s.Height)); // transparent
        Select(l);
        return l;
    }

    public Layer AddGroup()
    {
        var g = TargetStack().AddGroup($"Group {++counter}");
        Select(g);
        return g;
    }

    public void AddMask(Layer? l)
    {
        if (l == null || l.IsGroup)
            return;
        var size = l.Size;
        var m = new Image(size.Width, size.Height);
        Array.Fill(m.Data, (byte)255); // all visible
        l.SetMask(m);
        changed();
    }

    public void RemoveCurrent()
    {
        var l = Current;
        if (l == null)
            return;
        var stack = StackOf(l);
        int i = stack.IndexOf(l);
        Current = null;
        undo.RemoveAll(s => s.Layer == l);
        if (i >= 0)
            stack.Remove(i);
        changed();
    }

    public void MoveCurrent(int dir)
    {
        var l = Current;
        if (l == null)
            return;
        var stack = StackOf(l);
        int i = stack.IndexOf(l);
        if (dir > 0 ? i + 1 < stack.Count : i > 0)
            _ = dir > 0 ? stack.MoveUp(i) : stack.MoveDown(i);
        changed();
    }

    public void IntoGroupBelow()
    {
        var l = Current;
        if (l == null)
            return;
        var stack = StackOf(l);
        int i = stack.IndexOf(l);
        if (i > 0 && stack[i - 1] is { IsGroup: true } below)
            l.MoveTo(below, below.Children.Count);
        changed();
    }

    public void OutOfGroup()
    {
        var l = Current;
        var g = l?.Parent;
        if (l == null || g == null)
            return;
        var outer = StackOf(g);
        l.MoveTo(g.Parent, outer.IndexOf(g) + 1);
        changed();
    }

    /// <summary>Every layer, top first, a group before its children (depth 0 = top level).</summary>
    public IEnumerable<(Layer Layer, int Depth)> Walk() => Walk(box.Layers, 0);

    private static IEnumerable<(Layer, int)> Walk(Layers s, int depth)
    {
        for (int i = s.Count - 1; i >= 0; --i)
        {
            var l = s[i];
            yield return (l, depth);
            if (l.IsGroup)
                foreach (var c in Walk(l.Children, depth + 1))
                    yield return c;
        }
    }

    public void SetEffect(string name, double value)
    {
        if (Current != null)
            typeof(Adjustments).GetProperty(name)!.SetValue(Current.Adjustments, value);
    }

    // ---- painting ----
    public void SetTool(Tool t)
    {
        if (t != Tool.Text)
            TextTool.Finish();
        Tool = t;
        box.Editing.Enabled = t != Tool.Hand;
        box.Editing.BrushCursor = t is Tool.Brush or Tool.Eraser or Tool.MaskHide or Tool.MaskReveal;
        changed();
    }

    private bool MaskTool => Tool is Tool.MaskHide or Tool.MaskReveal;

    public void StrokeStart(PointF p, Modifiers mods = Modifiers.None)
    {
        var l = Current;
        if (Tool == Tool.Text)
        {
            TextTool.Press(p, mods, TargetStack(), new Lmb.Color(Color.R, Color.G, Color.B, Color.A), counter + 1);
            if (TextTool.Layer != null && TextTool.Layer != Current)
            {
                ++counter;
                Current = TextTool.Layer;
                changed();
            }
            return;
        }
        if (Tool == Tool.SelectWand)
        {
            Wand(p, mods);
            return;
        }
        if (Tool is Tool.SelectRect or Tool.SelectEllipse or Tool.SelectLasso)
        {
            Selection.Begin(Tool == Tool.SelectRect ? SelectShape.Rectangle : Tool == Tool.SelectEllipse ? SelectShape.Ellipse : SelectShape.Lasso, p, mods);
            return;
        }
        if (Tool == Tool.Move)
        {
            if (l is { IsGroup: false })
            {
                moving = true;
                last = p;
            }
            return;
        }
        if (l == null || Tool == Tool.Hand)
            return;
        if (l.IsText && !MaskTool)
        {
            message("A text layer: change it with the text tool");
            return;
        }
        if (MaskTool && !l.HasMask)
            AddMask(l);
        if (l.Rotation != Rotation.None)
        {
            message("This demo paints on layers without a quarter-turn rotation");
            return;
        }
        var all = new RectI(0, 0, l.Size.Width, l.Size.Height);
        var before = l.CopyRegion(all, MaskTool);
        if (before == null)
        {
            message("Not an image layer (group, media, vector or empty)");
            return;
        }
        undo.Add(new UndoStep(l, MaskTool, before));
        if (undo.Count > 30)
            undo.RemoveAt(0);
        painting = true;
        last = p;
        Dab(p);
    }

    public void StrokeMove(PointF p)
    {
        if (Tool == Tool.Text)
        {
            TextTool.Move(p);
            return;
        }
        if (Selection.Dragging)
        {
            Selection.Update(p);
            return;
        }
        if (moving && Current != null)
        {
            Current.Transform.X += p.X - last.X;
            Current.Transform.Y += p.Y - last.Y;
            last = p;
            changed();
            return;
        }
        if (!painting)
            return;
        double r = Math.Max(0.5, box.Editing.BrushRadius);
        int n = Math.Max(1, (int)(Math.Sqrt((p.X - last.X) * (p.X - last.X) + (p.Y - last.Y) * (p.Y - last.Y)) / (r * 0.25)));
        for (int i = 1; i <= n; ++i)
            Dab(new PointF(last.X + (p.X - last.X) * i / n, last.Y + (p.Y - last.Y) * i / n));
        last = p;
    }

    public void StrokeEnd()
    {
        TextTool.Release();
        if (Selection.Dragging)
        {
            Selection.Finish();
            changed();
        }
        painting = false;
        moving = false;
    }

    public void Undo()
    {
        if (undo.Count == 0)
            return;
        var s = undo[^1];
        undo.RemoveAt(undo.Count - 1);
        if (!s.Layer.IsValid)
            return;
        if (s.Style != null) // a layer style edit: the style before
        {
            s.Layer.Style = s.Style;
            changed();
            return;
        }
        if (s.TextEdit) // a text edit: the settings before, or a new text layer goes away
        {
            if (s.Text != null)
                s.Layer.SetText(s.Text);
            else
            {
                var stack = StackOf(s.Layer);
                stack.Remove(stack.IndexOf(s.Layer));
            }
            changed();
            return;
        }
        s.Layer.PasteRegion(s.Before!, 0, 0, s.Mask);
    }

    private void Dab(PointF p)
    {
        var l = Current;
        if (l == null)
            return;
        var q = l.Transform.MapFromDocument(p);
        bool mask = MaskTool;
        using var lk = mask ? l.LockMaskPixels() : l.LockPixels();
        if (lk == null)
            return;
        double r = Math.Max(0.5, box.Editing.BrushRadius);
        int x0 = Math.Max(0, (int)Math.Floor(q.X - r)), x1 = Math.Min(lk.Width - 1, (int)Math.Ceiling(q.X + r));
        int y0 = Math.Max(0, (int)Math.Floor(q.Y - r)), y1 = Math.Min(lk.Height - 1, (int)Math.Ceiling(q.Y + r));
        int[] target = mask ? (Tool == Tool.MaskReveal ? new[] { 255, 255, 255, 255 } : new[] { 0, 0, 0, 255 })
                     : Tool == Tool.Eraser ? new[] { 0, 0, 0, 0 }
                     : new[] { Color.B * Color.A / 255, Color.G * Color.A / 255, Color.R * Color.A / 255, (int)Color.A }; // BGRA premultiplied
        var px = lk.Pixels;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                double d = Math.Sqrt((x + 0.5 - q.X) * (x + 0.5 - q.X) + (y + 0.5 - q.Y) * (y + 0.5 - q.Y));
                double cover = Math.Clamp(r + 0.5 - d, 0, 1) * Strength; // a soft one-pixel edge
                if (cover <= 0 || !InsideSelection(l, x, y))
                    continue;
                int i = y * lk.Stride + x * 4;
                for (int c = 0; c < (mask ? 3 : 4); ++c)
                    px[i + c] = (byte)Math.Round(px[i + c] + (target[c] - px[i + c]) * cover);
            }
        lk.MarkChanged(x0, y0, Math.Max(0, x1 - x0 + 1), Math.Max(0, y1 - y0 + 1));
    }

    // ---- the selection ----
    // a layer pixel inside the selection (everything when there is none)
    private bool InsideSelection(Layer l, int x, int y)
    {
        if (Selection.IsEmpty)
            return true;
        if (l.Transform.IsIdentity)
            return Selection.Contains(x, y);
        var d = l.Transform.MapToDocument(new PointF(x + 0.5, y + 0.5));
        return Selection.Contains((int)Math.Floor(d.X), (int)Math.Floor(d.Y));
    }

    // the layer pixel shown at a document pixel (-1 outside the layer)
    private static int LayerIndexAt(Layer l, Image img, int dx, int dy)
    {
        int lx = dx, ly = dy;
        if (!l.Transform.IsIdentity)
        {
            var q = l.Transform.MapFromDocument(new PointF(dx + 0.5, dy + 0.5));
            lx = (int)Math.Floor(q.X);
            ly = (int)Math.Floor(q.Y);
        }
        return lx >= 0 && ly >= 0 && lx < img.Width && ly < img.Height ? (ly * img.Width + lx) * 4 : -1;
    }

    /// <summary>The magic wand on the current layer's colors (as shown in the document).</summary>
    public void Wand(PointF p, Modifiers mods = Modifiers.None)
    {
        var l = Current;
        var img = l is { IsGroup: false } ? l.Image : null;
        if (l == null || img == null)
            return;
        int sx = (int)Math.Floor(p.X), sy = (int)Math.Floor(p.Y), s = LayerIndexAt(l, img, sx, sy);
        if (s < 0)
            return;
        var d = img.Data;
        Selection.Wand(sx, sy, mods, (x, y) =>
        {
            int i = LayerIndexAt(l, img, x, y);
            if (i < 0)
                return false;
            int m = 0;
            for (int c = 0; c < 4; ++c)
                m = Math.Max(m, Math.Abs(d[i + c] - d[s + c]));
            return m <= WandTolerance;
        });
        changed();
    }

    private Image? Cut(Image src, Func<int, int, int> indexAt)
    {
        if (Selection.Bounds() is not RectI b)
            return null;
        var o = new Image(b.Width, b.Height);
        for (int y = b.Y; y < b.Y + b.Height; ++y)
            for (int x = b.X; x < b.X + b.Width; ++x)
            {
                int i = Selection.Contains(x, y) ? indexAt(x, y) : -1;
                if (i >= 0)
                    Array.Copy(src.Data, i, o.Data, ((y - b.Y) * b.Width + x - b.X) * 4, 4);
            }
        clip = (o, b.X, b.Y);
        return o;
    }

    /// <summary>The selected pixels of the current layer, cut to the selection's bounds.</summary>
    public bool Copy()
    {
        var l = Current;
        var img = l is { IsGroup: false } ? l.Image : null;
        if (l == null || img == null || Selection.IsEmpty)
        {
            message("Nothing to copy (no selection or not an image layer)");
            return false;
        }
        return Cut(img, (x, y) => LayerIndexAt(l, img, x, y)) != null;
    }

    /// <summary>The selected part of the whole picture.</summary>
    public void CopyMerged()
    {
        var img = box.Composite();
        if (img == null || Selection.IsEmpty)
        {
            message("Nothing selected");
            return;
        }
        Cut(img, (x, y) => x < img.Width && y < img.Height ? (y * img.Width + x) * 4 : -1);
    }

    public void CutSelection()
    {
        if (Copy())
            DeleteSelected();
    }

    public bool HasClipboard => clip != null;

    /// <summary>The clipboard as a new layer where it came from (selected).</summary>
    public Layer? Paste()
    {
        if (clip is not var (img, x, y))
        {
            message("The clipboard is empty");
            return null;
        }
        var l = TargetStack().Add();
        l.Name = $"Pasted {++counter}";
        l.SetImage(img);
        l.Transform.X = x;
        l.Transform.Y = y;
        Select(l);
        Selection.SetRect(new RectI(x, y, img.Width, img.Height));
        return l;
    }

    private void EditSelected(int[] value) // BGRA premultiplied, with an undo step
    {
        var l = Current;
        if (l == null || l.IsGroup || Selection.IsEmpty)
        {
            message("Nothing selected, or not an image layer");
            return;
        }
        var before = l.CopyRegion(new RectI(0, 0, l.Size.Width, l.Size.Height), false);
        if (before == null)
            return;
        undo.Add(new UndoStep(l, false, before));
        if (undo.Count > 30)
            undo.RemoveAt(0);
        using var lk = l.LockPixels();
        if (lk == null)
            return;
        var px = lk.Pixels;
        for (int y = 0; y < lk.Height; ++y)
            for (int x = 0; x < lk.Width; ++x)
                if (Selection.IsEmpty || InsideSelection(l, x, y))
                    for (int c = 0; c < 4; ++c)
                        px[y * lk.Stride + x * 4 + c] = (byte)value[c];
        lk.MarkChanged(0, 0, lk.Width, lk.Height);
    }

    public void DeleteSelected() => EditSelected(new[] { 0, 0, 0, 0 });
    public void FillSelected() => EditSelected(new[] { Color.B * Color.A / 255, Color.G * Color.A / 255, Color.R * Color.A / 255, (int)Color.A });

    /// <summary>The menu commands for the UIs (Edit and Select).</summary>
    public List<DemoAction> Actions()
    {
        var a = new List<DemoAction>
        {
            new("Edit", "Copy", "Ctrl+C", () => Copy(), null, true),
            new("Edit", "Copy merged (all layers)", "Ctrl+Shift+C", CopyMerged),
            new("Edit", "Cut", "Ctrl+X", CutSelection),
            new("Edit", "Paste as a new layer", "Ctrl+V", () => Paste()),
            new("Edit", "Delete the selected pixels", "Del", DeleteSelected),
            new("Edit", "Fill the selection with the color", "Shift+F5", FillSelected),
            new("Select", "All", "Ctrl+A", Selection.SelectAll),
            new("Select", "None", "Ctrl+Shift+A", Selection.Clear),
            new("Select", "Invert", "Ctrl+Shift+I", Selection.Invert),
        };
        for (int i = 0; i < Selection.Modes.Length; ++i)
        {
            var m = Selection.Modes[i].Mode;
            a.Add(new("Select", Selection.Modes[i].Label, "", () => Selection.Mode = m, () => Selection.Mode == m, i == 0));
        }
        a.Add(new("View", "Fullscreen (F11; Escape leaves): the panels show at the edges", "", box.ToggleFullscreen, () => box.Fullscreen, true));
        // the Text menu: the style of the edited (or selected) text layer and of new ones
        var t = TextTool;
        Action Style(Func<TextSettings, TextSettings> f) => () => t.SetStyle(f, Current);
        a.Add(new("Text", "Bold (Ctrl+B while typing)", "", Style(s => s with { Weight = s.Weight >= 700 ? 400 : 700 }), () => t.Style.Weight >= 700));
        a.Add(new("Text", "Italic (Ctrl+I)", "", Style(s => s with { Italic = !s.Italic }), () => t.Style.Italic));
        a.Add(new("Text", "Underline (Ctrl+U)", "", Style(s => s with { Underline = !s.Underline }), () => t.Style.Underline));
        a.Add(new("Text", "Outline", "", Style(s => s with { StrokeWidth = s.StrokeWidth > 0 ? 0 : Math.Max(1, s.Size / 24), StrokeColor = Lmb.Color.FromRgb(255, 255, 255) }),
                  () => t.Style.StrokeWidth > 0));
        a.Add(new("Text", "Wrap lines at 400 px", "", Style(s => s with { BoxWidth = s.BoxWidth > 0 ? 0 : 400 }), () => t.Style.BoxWidth > 0));
        a.Add(new("Text", "The brush color", "", Style(s => s with { Color = new Lmb.Color(Color.R, Color.G, Color.B, Color.A) })));
        var aligns = new[] { (TextAlign.Left, "Align left"), (TextAlign.Center, "Center"), (TextAlign.Right, "Align right") };
        for (int i = 0; i < aligns.Length; ++i)
        {
            var al = aligns[i].Item1;
            a.Add(new("Text", aligns[i].Item2, "", Style(s => s with { Align = al }), () => t.Style.Align == al, i == 0));
        }
        int[] sizes = { 16, 24, 32, 48, 72, 96, 144 };
        for (int i = 0; i < sizes.Length; ++i)
        {
            int size = sizes[i];
            a.Add(new("Text", $"Size {size}", "", Style(s => s with { Size = size }), () => t.Style.Size == size, i == 0));
        }
        var fonts = TextFonts();
        for (int i = 0; i < fonts.Count; ++i)
        {
            string f = fonts[i];
            a.Add(new("Text", $"Font: {f}", "", Style(s => s with { FontFamily = f }), () => t.Style.FontFamily == f, i == 0));
        }
        return a;
    }

    /// <summary>The generic families and a few common installed ones (a real editor would offer all of Fonts.Families).</summary>
    public static List<string> TextFonts()
    {
        var installed = new HashSet<string>(Fonts.Families);
        var list = new List<string> { "sans-serif", "serif", "monospace" };
        list.AddRange(FontChoices.Where(installed.Contains));
        return list.Take(9).ToList();
    }

    /// <summary>Headless check: a document with layers, a group, styles, a mask, a transform,
    /// painting with undo, effects, .lmb save/load and export. `pump` runs the UI's events.</summary>
    public int SelfTest(string outDir, Action pump)
    {
        int failures = 0;
        void Check(bool ok, string what)
        {
            if (ok) return;
            Console.WriteLine($"FAILED: {what}");
            ++failures;
        }
        byte Px(Layer l, int x, int y, int c) => l.Image!.Data[(y * l.Image!.Width + x) * 4 + c];
        Directory.CreateDirectory(outDir);
        NewDocument(200, 150);
        Check(box.Layers.Count == 1 && box.Document.Size == new SizeI(200, 150), "a new document with a background");
        var red = AddEmptyLayer();
        SetTool(Tool.Brush);
        StrokeStart(new PointF(50, 50));
        StrokeMove(new PointF(120, 60));
        StrokeEnd();
        Check(Px(red, 80, 55, 3) > 200 && Px(red, 80, 55, 2) > 150, "the brush painted");
        Undo();
        Check(Px(red, 80, 55, 3) == 0, "undo took it back");
        StrokeStart(new PointF(120, 60));
        StrokeEnd();
        red.BlendMode = BlendMode.Multiply;
        red.Opacity = 0.5;
        var g = AddGroup();
        Check(g.IsGroup, "a group");
        Select(red);
        MoveCurrent(+1);
        IntoGroupBelow();
        Check(red.Parent?.Name == g.Name, "into the group");
        OutOfGroup();
        Check(red.Parent == null, "out of the group");
        Select(red);
        AddMask(red);
        SetTool(Tool.MaskHide);
        StrokeStart(new PointF(120, 60));
        StrokeEnd();
        Check(red.HasMask, "a mask was added and painted");
        red.Transform.X = 10;
        red.Transform.Y = 5;
        red.Adjustments.Brightness = 0.2;
        pump();
        string lmbPath = System.IO.Path.Combine(outDir, "selftest.lmb");
        Check(SaveLmb(lmbPath), ".lmb saved");
        NewDocument(10, 10);
        Check(OpenLmb(lmbPath), ".lmb opened");
        pump();
        Check(box.Layers.Count == 3 && box.Document.Size == new SizeI(200, 150), "the layers came back");
        bool found = false;
        foreach (var (l, _) in Walk())
            if (!l.IsGroup && l.BlendMode == BlendMode.Multiply)
                found = l.HasMask && l.Transform.X == 10 && Math.Abs(l.Adjustments.Brightness - 0.2) < 1e-9;
        Check(found, "style, mask, transform and effects came back");
        string png = System.IO.Path.Combine(outDir, "selftest.png");
        Check(ExportPicture(png) && new FileInfo(png).Length > 100, "exported");
        box.Document.Turn(1);
        Check(box.Document.Size == new SizeI(150, 200), "the document turned");
        // ---- the selection ----
        NewDocument(200, 150);
        pump();
        Check(Selection.Width == 200 && Selection.Height == 150 && Selection.IsEmpty, "the selection covers the document");
        Selection.RunChecks(Check);
        var paint = AddEmptyLayer();
        SetTool(Tool.SelectRect);
        StrokeStart(new PointF(30, 30));
        StrokeMove(new PointF(50, 40));
        StrokeEnd();
        Check(Selection.Bounds() == new RectI(30, 30, 20, 10), "the rectangle tool");
        SetTool(Tool.Brush);
        box.Editing.BrushRadius = 30;
        StrokeStart(new PointF(40, 35));
        StrokeEnd();
        Check(Px(paint, 35, 32, 3) > 200 && Px(paint, 60, 35, 3) == 0, "the brush stays inside the selection");
        Check(Copy(), "copied");
        var pasted = Paste();
        Check(pasted != null && pasted.Transform.X == 30 && pasted.Image!.Width == 20 && Px(pasted, 5, 2, 3) > 200, "pasted as a new layer where it was");
        Select(paint);
        DeleteSelected();
        Check(Px(paint, 35, 32, 3) == 0, "the selected pixels deleted");
        Undo();
        Check(Px(paint, 35, 32, 3) > 200, "and back (undo)");
        Selection.Clear();
        Select(box.Layers[0]);
        SetTool(Tool.SelectWand);
        StrokeStart(new PointF(5, 5));
        Check(Selection.Contains(199, 149), "the magic wand");
        Check(Actions().Count >= 12, "the menu commands");
        // the layer style dialog's logic
        {
            var styled = AddEmptyLayer();
            Check(StyleBegin(), "a layer style for the layer");
            Check(StyleValue("stroke.enabled")!.GetValue<bool>() == false, "the defaults");
            SetStyleValue("stroke.enabled", true);
            SetStyleValue("stroke.size", 6.0);
            Check((bool)styled.Style.Stroke["enabled"]! && (double)styled.Style.Stroke["size"]! == 6.0, "values set live");
            StyleCancel();
            Check(!(bool)styled.Style.Stroke["enabled"]!, "cancel puts the old style back");
            StyleBegin();
            SetStyleValue("dropShadow.enabled", true);
            var cone = LayerStyle.Schema["contours"]!["Cone"]!;
            SetStyleValue("dropShadow.contour", cone);
            Check(StyleValue("dropShadow.contour")!.ToJsonString() == cone.ToJsonString(), "a contour preset");
            SetStyleValue("patternOverlay.fill.pattern", "Bricks");
            Check((string?)styled.Style.PatternOverlay.Node("fill")["pattern"] == "Bricks", "a built-in pattern by name");
            Check(StyleLoadPattern("bevel.texture.pattern", png) && ((Image)styled.Style.Bevel.Node("texture")["pattern"]!).Width == 200, "an own pattern from a file");
            Check(!StyleLoadPattern("bevel.texture.pattern", png + ".missing"), "a missing file");
            StyleCommit();
            Check((bool)styled.Style.DropShadow["enabled"]!, "committed");
            Undo();
            Check(!(bool)styled.Style.DropShadow["enabled"]!, "and undone");
            var group = AddGroup();
            Select(group);
            Check(StyleBegin() && SetStyleValue("stroke.enabled", true) && (bool)group.Style.Stroke["enabled"]!, "a group's style");
            Check(StyleAddMore("stroke") && StyleAddMore("stroke") && group.Style.MoreStrokes.Length == 2 &&
                  StyleEntries().Count == LayerStyle.Schema["sections"]!.AsArray().Count + 2, "two more strokes");
            Check(SetStyleValue("moreStrokes.1.size", 7.0) && (double)group.Style.MoreStrokes[1]["size"]! == 7.0, "an added stroke's setting");
            Check(StyleRemoveMore("stroke", 0) && group.Style.MoreStrokes.Length == 1 && (double)group.Style.MoreStrokes[0]["size"]! == 7.0, "one removed");
            Check(!StyleAddMore("satin"), "satin has no more");
            StyleCancel();
            RemoveCurrent();
            Select(styled);
        }
        FullscreenPanels(true); // (the panels' part of fullscreen; no fullscreen window on the screen)
        Check(box.Docks.Left.Mode == DockMode.AutoReveal && box.Docks.Right.Mode == DockMode.AutoReveal, "fullscreen: the panels show at the edges");
        FullscreenPanels(false);
        Check(box.Docks.Left.Mode == DockMode.Pinned, "back: the panels pinned again");
        // ---- the text tool ----
        Selection.Clear();
        int layersBefore = box.Layers.Count;
        SetTool(Tool.Text);
        StrokeStart(new PointF(40, 60));
        StrokeEnd();
        var t = TextTool.Layer;
        Check(t != null && t.IsText && box.Editing.TextInput && Current == t, "a click makes a text layer and types into it");
        Check(box.Editing.TextCursorInWidget != null, "the input method knows the caret");
        if (t != null)
        {
            box.ProcessTextInput("Hlo");
            box.ProcessKeyPress(Key.Left);
            box.ProcessKeyPress(Key.Left);
            box.ProcessTextInput("el");
            Check(t.TextSettings.Text == "Hello", "typed with the caret moved");
            box.ProcessKeyPress(Key.End);
            box.ProcessKeyPress(Key.Enter);
            box.ProcessTextInput("Wörld😀");
            box.ProcessKeyPress(Key.Left);
            Check(TextTool.Caret == 11, "Left steps over the whole emoji (a surrogate pair)");
            box.ProcessKeyPress(Key.Right);
            box.ProcessKeyPress(Key.Home, Modifiers.Shift);
            Check(TextTool.Selected == "Wörld😀", "Shift+Home selects the line");
            box.ProcessKeyPress(Key.C, Modifiers.Ctrl);
            box.ProcessKeyPress(Key.Backspace);
            box.ProcessKeyPress(Key.V, Modifiers.Ctrl);
            box.ProcessKeyPress(Key.V, Modifiers.Ctrl);
            Check(t.TextSettings.Text == "Hello\nWörld😀Wörld😀", "copy, delete, paste twice");
            box.ProcessKeyPress(Key.Up);
            Check(TextTool.Caret <= 5, "Up goes to the first line");
            box.ProcessKeyPress(Key.B, Modifiers.Ctrl);
            Check(t.TextSettings.Weight == 700, "Ctrl+B: bold");
            var big = t.Size;
            TextTool.SetStyle(s => s with { Size = 24 }, null);
            Check(t.Size.Height < big.Height, "a smaller size");
            box.ProcessKeyPress(Key.Escape);
            Check(!TextTool.Editing && !box.Editing.TextInput, "Escape ends the edit");
            bool fonts = Fonts.Families.Count > 0;
            var c2 = t.TextCaret(2);
            StrokeStart(t.Transform.MapToDocument(new PointF(c2.X, c2.Y + 5)));
            StrokeEnd();
            Check(TextTool.Layer == t && (!fonts || TextTool.Caret == 2), "clicked into the text: the caret there");
            SetTool(Tool.Hand);
            SetTool(Tool.Text);
            var inside = t.Transform.MapToDocument(new PointF(c2.X, c2.Y + 5));
            TextTool.Hover(inside);
            StrokeStart(inside); // (over a text layer: edits it, no new layer)
            StrokeEnd();
            Check(TextTool.Layer == t && box.Layers.Count == layersBefore + 1, "the text tool over a text layer edits it");
            StrokeStart(new PointF(190, 140));
            StrokeEnd();
            Check(TextTool.Layer != t && box.Layers.Count == layersBefore + 2, "a click elsewhere: a new text");
            SetTool(Tool.Hand);
            Check(box.Layers.Count == layersBefore + 1, "an empty new text goes away");
            Undo();
            Undo();
            Check(box.Layers.Count == layersBefore, "undo takes the new text layer away");
        }
        pump();
        Console.WriteLine(failures == 0 ? "image editor self test: OK" : $"image editor self test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }
}
