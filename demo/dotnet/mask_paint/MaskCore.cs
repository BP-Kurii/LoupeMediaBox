// The toolkit-independent part of the mask painting demo (Avalonia, WPF and WinForms link
// this file): a label map (one class index per pixel) over
// the image, shown as a layer of class colors with an opacity. Tools: a pixel-exact brush
// (hard edges, snapped to the pixel grid, the library's brush cursor), an eraser (class 0)
// and a fill by the image's color with a tolerance. Undo/redo; the mask is saved as a gray
// PNG (value = class index) and loaded back.

using System.IO;
using System.IO.Compression;
using Lmb;

namespace Lmb.Demo.MaskPaint;

public enum MaskTool { Hand, Brush, Eraser, Fill, SelectRect, SelectEllipse, SelectLasso, SelectWand }

public sealed class MaskCore
{
    // class 0 is "unlabeled" (transparent)
    public static readonly (string Name, byte R, byte G, byte B, byte A)[] Classes =
    {
        ("(none)", 0, 0, 0, 0), ("person", 230, 60, 60, 255), ("hair", 150, 90, 40, 255), ("skin", 250, 190, 150, 255),
        ("clothes", 60, 110, 230, 255), ("background", 60, 180, 90, 255), ("object", 240, 200, 40, 255), ("sky", 120, 200, 240, 255),
    };
    public static readonly (MaskTool Tool, string Label)[] Tools =
    {
        (MaskTool.Hand, "Hand (pan)"), (MaskTool.Brush, "Brush (pixel-exact)"), (MaskTool.Eraser, "Eraser"), (MaskTool.Fill, "Fill (by color)"),
        (MaskTool.SelectRect, "Select: rectangle"), (MaskTool.SelectEllipse, "Select: ellipse"), (MaskTool.SelectLasso, "Select: lasso"),
        (MaskTool.SelectWand, "Select: magic wand (by color)"),
    };

    private readonly LoupeMediaBox box;
    private readonly Action changed;
    private readonly Action<string> message;
    private Layer? image, overlay;
    private byte[] labels = Array.Empty<byte>(), strokeBefore = Array.Empty<byte>();
    private readonly List<((int X0, int Y0, int X1, int Y1) Rect, byte[] Labels)> undo = new(), redo = new();
    private bool painting;
    private int lastX, lastY;
    private (int X0, int Y0, int X1, int Y1)? stroke;
    private (RectI Rect, short[] Labels)? clip; // the copied labels (-1: not selected)

    public MaskCore(LoupeMediaBox box, Action onChange, Action<string> onMessage)
    {
        this.box = box;
        changed = onChange;
        message = onMessage;
        box.Zoom.Interpolation = Interpolation.Nearest; // pixel-exact
        box.Editing.PixelGrid = true;
        box.Editing.BrushRadius = 4;
        box.Editing.BrushExactMinZoom = 4;
        Selection = new Selection(box);
        box.EditPress += (_, e) => Press(e.X, e.Y, e.Image, e.Modifiers);
        box.EditMove += (_, e) => Move(e.X, e.Y, e.Image);
        box.EditRelease += (_, _) => Release();
        SetTool(MaskTool.Brush);
    }

    public LoupeMediaBox Box => box;
    public Selection Selection { get; }
    public MaskTool Tool { get; private set; }
    public int ActiveClass = 1;
    public int Tolerance = 24;
    public int Width { get; private set; }
    public int Height { get; private set; }
    public int Radius => (int)Math.Round(box.Editing.BrushRadius);
    public void SetRadius(int r) => box.Editing.BrushRadius = Math.Clamp(r, 0, 200);
    public int LabelAt(int x, int y) => x >= 0 && y >= 0 && x < Width && y < Height ? labels[y * Width + x] : -1;

    public void SetTool(MaskTool t)
    {
        Tool = t;
        box.Editing.Enabled = t != MaskTool.Hand;
        box.Editing.BrushCursor = t is MaskTool.Brush or MaskTool.Eraser;
        changed();
    }

    public bool OpenImage(string path)
    {
        box.Layers.Clear();
        box.Document.Reset();
        image = box.Layers.Add();
        if (!image.Load(path))
        {
            message(image.ErrorMessage);
            box.Layers.Clear();
            image = null;
            return false;
        }
        image.Name = "Image";
        Start();
        return true;
    }

    public void SetImage(Image img)
    {
        box.Layers.Clear();
        box.Document.Reset();
        image = box.Layers.Add();
        image.Name = "Image";
        image.SetImage(img);
        Start();
    }

    private void Start()
    {
        Width = image!.Size.Width;
        Height = image.Size.Height;
        labels = new byte[Width * Height];
        Selection.Resize(Width, Height);
        undo.Clear();
        redo.Clear();
        overlay = box.Layers.Add();
        overlay.Name = "Mask";
        overlay.Opacity = 0.6;
        overlay.SetImage(new Image(Width, Height));
        box.Zoom.ZoomFit();
        changed();
    }

    public void SetOverlayOpacity(double o) { if (overlay != null) overlay.Opacity = Math.Clamp(o, 0, 1); }
    public void SetOverlayVisible(bool on) { if (overlay != null) overlay.Visible = on; }
    public double OverlayOpacity => overlay?.Opacity ?? 0;

    private void Show(int x0, int y0, int x1, int y1)
    {
        x0 = Math.Max(0, x0); y0 = Math.Max(0, y0); x1 = Math.Min(Width - 1, x1); y1 = Math.Min(Height - 1, y1);
        if (overlay == null || x1 < x0 || y1 < y0)
            return;
        using var lk = overlay.LockPixels();
        if (lk == null)
            return;
        var px = lk.Pixels;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                var c = Classes[labels[y * Width + x]];
                int i = y * lk.Stride + x * 4; // premultiplied BGRA (colors opaque or nothing)
                (px[i], px[i + 1], px[i + 2], px[i + 3]) = c.A != 0 ? (c.B, c.G, c.R, c.A) : ((byte)0, (byte)0, (byte)0, (byte)0);
            }
        lk.MarkChanged(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    }

    // ---- tools ----
    public void Press(int x, int y, PointF? at = null, Modifiers mods = Modifiers.None)
    {
        if (image == null || Tool == MaskTool.Hand)
            return;
        var p = at ?? new PointF(x + 0.5, y + 0.5);
        if (Tool == MaskTool.SelectWand)
        {
            if (LabelAt(x, y) < 0)
                return;
            var d = image.Image!.Data;
            int s = (y * Width + x) * 4;
            Selection.Wand(x, y, mods, (px, py) =>
            {
                int i = (py * Width + px) * 4;
                return Math.Max(Math.Abs(d[i] - d[s]), Math.Max(Math.Abs(d[i + 1] - d[s + 1]), Math.Abs(d[i + 2] - d[s + 2]))) <= Tolerance;
            });
            changed();
            return;
        }
        if (Tool is MaskTool.SelectRect or MaskTool.SelectEllipse or MaskTool.SelectLasso)
        {
            Selection.Begin(Tool == MaskTool.SelectRect ? SelectShape.Rectangle : Tool == MaskTool.SelectEllipse ? SelectShape.Ellipse : SelectShape.Lasso, p, mods);
            return;
        }
        if (Tool == MaskTool.Fill)
        {
            Fill(x, y);
            return;
        }
        painting = true;
        stroke = null;
        strokeBefore = (byte[])labels.Clone();
        (lastX, lastY) = (x, y);
        Stamp(x, y);
    }

    public void Move(int x, int y, PointF? at = null)
    {
        if (Selection.Dragging)
        {
            Selection.Update(at ?? new PointF(x + 0.5, y + 0.5));
            return;
        }
        if (!painting)
            return;
        int x0 = lastX, y0 = lastY, dx = Math.Abs(x - x0), dy = -Math.Abs(y - y0), sx = x0 < x ? 1 : -1, sy = y0 < y ? 1 : -1, err = dx + dy;
        while (x0 != x || y0 != y) // Bresenham: every pixel on the way
        {
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
            Stamp(x0, y0);
        }
        (lastX, lastY) = (x, y);
    }

    public void Release()
    {
        if (Selection.Dragging)
        {
            Selection.Finish();
            changed();
            return;
        }
        if (!painting)
            return;
        painting = false;
        if (stroke is not { } s)
            return;
        undo.Add((s, Region(strokeBefore, s)));
        Trim();
        redo.Clear();
        changed();
    }

    private void Stamp(int cx, int cy)
    {
        int r = Radius;
        byte value = (byte)(Tool == MaskTool.Eraser ? 0 : ActiveClass);
        int x0 = Math.Max(0, cx - r), y0 = Math.Max(0, cy - r), x1 = Math.Min(Width - 1, cx + r), y1 = Math.Min(Height - 1, cy + r);
        if (x1 < x0 || y1 < y0)
            return;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r + r && Selection.Allows(x, y)) // the usual pixel disk
                    labels[y * Width + x] = value;
        stroke = stroke is { } s ? (Math.Min(s.X0, x0), Math.Min(s.Y0, y0), Math.Max(s.X1, x1), Math.Max(s.Y1, y1)) : (x0, y0, x1, y1);
        Show(x0, y0, x1, y1);
    }

    public void Fill(int sx, int sy)
    {
        if (LabelAt(sx, sy) < 0)
            return;
        var img = image!.Image!;
        var d = img.Data;
        int w = Width, h = Height, i0 = (sy * w + sx) * 4;
        bool Similar(int i) => Math.Max(Math.Abs(d[i] - d[i0]), Math.Max(Math.Abs(d[i + 1] - d[i0 + 1]), Math.Abs(d[i + 2] - d[i0 + 2]))) <= Tolerance;
        var seen = new bool[w * h];
        seen[sy * w + sx] = true;
        var todo = new Stack<(int, int)>();
        todo.Push((sx, sy));
        var region = new List<int>();
        int x0 = sx, y0 = sy, x1 = sx, y1 = sy;
        while (todo.Count > 0)
        {
            var (x, y) = todo.Pop();
            region.Add(y * w + x);
            x0 = Math.Min(x0, x); y0 = Math.Min(y0, y); x1 = Math.Max(x1, x); y1 = Math.Max(y1, y);
            foreach (var (nx, ny) in new[] { (x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1) })
                if (nx >= 0 && ny >= 0 && nx < w && ny < h && !seen[ny * w + nx] && Similar((ny * w + nx) * 4))
                {
                    seen[ny * w + nx] = true;
                    todo.Push((nx, ny));
                }
        }
        PushUndo((x0, y0, x1, y1));
        bool all = Selection.IsEmpty;
        foreach (int i in region)
            if (all || Selection.Contains(i % w, i / w))
                labels[i] = (byte)ActiveClass;
        Show(x0, y0, x1, y1);
        changed();
    }

    // ---- the selection's commands (on the labels) ----
    public bool Copy()
    {
        if (Selection.Bounds() is not RectI b)
        {
            message("Nothing selected");
            return false;
        }
        var l = new short[b.Width * b.Height];
        for (int y = 0; y < b.Height; ++y)
            for (int x = 0; x < b.Width; ++x)
                l[y * b.Width + x] = Selection.Contains(b.X + x, b.Y + y) ? labels[(b.Y + y) * Width + b.X + x] : (short)-1;
        clip = (b, l);
        return true;
    }

    public void Cut()
    {
        if (Copy())
            SetSelected(0);
    }

    public bool HasClipboard => clip != null;

    /// <summary>The copied labels back where they were (over the current ones).</summary>
    public void Paste()
    {
        if (clip is not var (b, l))
        {
            message("The clipboard is empty");
            return;
        }
        PushUndo((b.X, b.Y, b.X + b.Width - 1, b.Y + b.Height - 1));
        for (int y = 0; y < b.Height; ++y)
            for (int x = 0; x < b.Width; ++x)
                if (l[y * b.Width + x] >= 0)
                    labels[(b.Y + y) * Width + b.X + x] = (byte)l[y * b.Width + x];
        Show(b.X, b.Y, b.X + b.Width - 1, b.Y + b.Height - 1);
        Selection.SetRect(b);
        changed();
    }

    /// <summary>Every selected pixel gets the class (0: cleared).</summary>
    public void SetSelected(int cls)
    {
        if (Selection.Bounds() is not RectI b)
        {
            message("Nothing selected");
            return;
        }
        PushUndo((b.X, b.Y, b.X + b.Width - 1, b.Y + b.Height - 1));
        for (int y = b.Y; y < b.Y + b.Height; ++y)
            for (int x = b.X; x < b.X + b.Width; ++x)
                if (Selection.Contains(x, y))
                    labels[y * Width + x] = (byte)cls;
        Show(b.X, b.Y, b.X + b.Width - 1, b.Y + b.Height - 1);
        changed();
    }

    /// <summary>Every pixel of the active class (combined by the selection mode).</summary>
    public void SelectActiveClass()
    {
        byte c = (byte)ActiveClass;
        Selection.SelectWhere((x, y) => labels[y * Width + x] == c);
        changed();
    }

    /// <summary>The menu commands for the UIs (Edit and Select).</summary>
    public List<DemoAction> Actions()
    {
        var a = new List<DemoAction>
        {
            new("Edit", "Copy", "Ctrl+C", () => Copy(), null, true),
            new("Edit", "Cut", "Ctrl+X", Cut),
            new("Edit", "Paste", "Ctrl+V", Paste),
            new("Edit", "Clear the selection (class 0)", "Del", () => SetSelected(0)),
            new("Edit", "Fill the selection with the class", "Shift+F5", () => SetSelected(ActiveClass)),
            new("Select", "All", "Ctrl+A", Selection.SelectAll),
            new("Select", "None", "Ctrl+Shift+A", Selection.Clear),
            new("Select", "Invert", "Ctrl+Shift+I", Selection.Invert),
            new("Select", "Every pixel of the active class", "", SelectActiveClass),
        };
        for (int i = 0; i < Selection.Modes.Length; ++i)
        {
            var m = Selection.Modes[i].Mode;
            a.Add(new("Select", Selection.Modes[i].Label, "", () => Selection.Mode = m, () => Selection.Mode == m, i == 0));
        }
        return a;
    }

    // ---- undo / redo ----
    private byte[] Region(byte[] from, (int X0, int Y0, int X1, int Y1) r)
    {
        int n = r.X1 - r.X0 + 1;
        var out_ = new byte[n * (r.Y1 - r.Y0 + 1)];
        for (int y = r.Y0; y <= r.Y1; ++y)
            Array.Copy(from, y * Width + r.X0, out_, (y - r.Y0) * n, n);
        return out_;
    }

    private void PushUndo((int, int, int, int) r)
    {
        undo.Add((r, Region(labels, r)));
        Trim();
        redo.Clear();
    }

    private void Trim()
    {
        while (undo.Count > 50)
            undo.RemoveAt(0);
    }

    private void Swap(List<((int X0, int Y0, int X1, int Y1) Rect, byte[] Labels)> from, List<((int X0, int Y0, int X1, int Y1) Rect, byte[] Labels)> to)
    {
        if (from.Count == 0)
            return;
        var (r, old) = from[^1];
        from.RemoveAt(from.Count - 1);
        to.Add((r, Region(labels, r)));
        int n = r.X1 - r.X0 + 1;
        for (int y = r.Y0; y <= r.Y1; ++y)
            Array.Copy(old, (y - r.Y0) * n, labels, y * Width + r.X0, n);
        Show(r.X0, r.Y0, r.X1, r.Y1);
        changed();
    }

    public void Undo() => Swap(undo, redo);
    public void Redo() => Swap(redo, undo);

    // ---- files ----
    public void SaveMask(string path) // an 8-bit gray PNG: value = class index
    {
        var raw = new MemoryStream();
        for (int y = 0; y < Height; ++y)
        {
            raw.WriteByte(0);
            raw.Write(labels, y * Width, Width);
        }
        var z = new MemoryStream();
        using (var zs = new ZLibStream(z, CompressionLevel.Optimal, true))
            raw.WriteTo(zs);
        using var f = File.Create(path);
        f.Write(new byte[] { 0x89, (byte)'P', (byte)'N', (byte)'G', 13, 10, 26, 10 });
        void Chunk(string kind, byte[] data)
        {
            var k = System.Text.Encoding.ASCII.GetBytes(kind);
            f.Write(BigEndian((uint)data.Length));
            f.Write(k);
            f.Write(data);
            f.Write(BigEndian(Crc32(k, data)));
        }
        var ihdr = new byte[13];
        BigEndian((uint)Width).CopyTo(ihdr, 0);
        BigEndian((uint)Height).CopyTo(ihdr, 4);
        ihdr[8] = 8; // bit depth; color type 0 (gray), no interlace
        Chunk("IHDR", ihdr);
        Chunk("IDAT", z.ToArray());
        Chunk("IEND", Array.Empty<byte>());
        message("Mask saved: " + path);
    }

    private static byte[] BigEndian(uint v) => new[] { (byte)(v >> 24), (byte)(v >> 16), (byte)(v >> 8), (byte)v };

    // the PNG chunk CRC (of the chunk type and its data)
    private static readonly uint[] CrcTable = Enumerable.Range(0, 256).Select(n =>
    {
        uint c = (uint)n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        return c;
    }).ToArray();

    private static uint Crc32(byte[] a, byte[] b)
    {
        uint c = 0xFFFFFFFFu;
        foreach (var arr in new[] { a, b })
            foreach (byte x in arr)
                c = CrcTable[(c ^ x) & 0xFF] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    }

    public bool LoadMask(string path)
    {
        var probe = box.Layers.Add(); // (the library decodes the PNG; a temporary layer)
        Image? m;
        try
        {
            if (!probe.Load(path))
            {
                message(probe.ErrorMessage);
                return false;
            }
            m = probe.Image;
        }
        finally
        {
            box.Layers.Remove(box.Layers.IndexOf(probe));
        }
        if (m == null || m.Width != Width || m.Height != Height)
        {
            message("The mask must have the image's size");
            return false;
        }
        PushUndo((0, 0, Width - 1, Height - 1));
        for (int i = 0; i < labels.Length; ++i)
            labels[i] = (byte)Math.Min((int)m.Data[i * 4 + 2], Classes.Length - 1);
        Show(0, 0, Width - 1, Height - 1);
        changed();
        return true;
    }

    public void SaveOverlay(string path) => overlay?.Save(path);

    /// <summary>The shared check: painting (pixel-exact), the eraser, the fill, undo/redo, save/load.</summary>
    public int SelfTest(string outDir, Action pump)
    {
        int failures = 0;
        void Check(bool ok, string what)
        {
            if (ok) return;
            Console.WriteLine($"FAILED: {what}");
            ++failures;
        }
        Directory.CreateDirectory(outDir);
        var img = new Image(64, 48);
        for (int y = 0; y < 48; ++y)
            for (int x = 0; x < 64; ++x)
            {
                byte v = (byte)(x < 32 ? 40 : 220);
                (img.Data[(y * 64 + x) * 4], img.Data[(y * 64 + x) * 4 + 1], img.Data[(y * 64 + x) * 4 + 2], img.Data[(y * 64 + x) * 4 + 3]) = (v, v, v, 255);
            }
        SetImage(img);
        Check(box.Layers.Count == 2, "the image and the overlay");
        SetTool(MaskTool.Brush);
        ActiveClass = 1;
        SetRadius(0);
        Press(5, 5);
        Move(15, 5);
        Release();
        Check(LabelAt(5, 5) == 1 && LabelAt(10, 5) == 1 && LabelAt(15, 5) == 1 && LabelAt(10, 6) == 0, "a one-pixel line, no gaps, no neighbors");
        var o = overlay!.Image!;
        Check(o.Data[(5 * 64 + 10) * 4 + 3] == 255 && o.Data[(5 * 64 + 10) * 4 + 2] == Classes[1].R, "the overlay shows the class color");
        SetRadius(2);
        Press(40, 30);
        Release();
        Check(LabelAt(40, 30) == 1 && LabelAt(42, 30) == 1 && LabelAt(43, 30) == 0 && LabelAt(42, 32) == 0, "a round pixel brush of radius 2, hard edges");
        SetTool(MaskTool.Eraser);
        Press(40, 30);
        Release();
        Check(LabelAt(40, 30) == 0, "the eraser");
        Undo();
        Check(LabelAt(40, 30) == 1, "undo");
        Redo();
        Check(LabelAt(40, 30) == 0, "redo");
        SetTool(MaskTool.Fill);
        ActiveClass = 5;
        Press(50, 10);
        Check(LabelAt(33, 40) == 5 && LabelAt(63, 0) == 5 && LabelAt(31, 40) == 0, "the fill stops at the color edge");
        Undo();
        Check(LabelAt(50, 10) == 0, "the fill undone");
        string path = Path.Combine(outDir, "mask.png");
        SaveMask(path);
        SetTool(MaskTool.Brush);
        ActiveClass = 3;
        Press(1, 1);
        Release();
        Check(LoadMask(path) && LabelAt(1, 1) == 0 && LabelAt(10, 5) == 1, "the mask loaded back");
        SetOverlayOpacity(0.3);
        Check(Math.Abs(OverlayOpacity - 0.3) < 1e-9, "the overlay opacity");
        Check(box.Zoom.Interpolation == Interpolation.Nearest, "pixel-exact zoom");
        // ---- the selection ----
        SetTool(MaskTool.SelectRect);
        Press(0, 0, new PointF(2, 2));
        Move(0, 0, new PointF(12, 8));
        Release();
        Check(Selection.Contains(5, 5) && !Selection.Contains(12, 5), "a rectangle");
        SetTool(MaskTool.Brush);
        ActiveClass = 2;
        SetRadius(6);
        Press(8, 5);
        Release();
        Check(LabelAt(8, 5) == 2 && LabelAt(14, 5) == 1 && LabelAt(15, 5) == 1, "the brush stays inside the selection");
        Copy();
        Selection.Clear();
        SetTool(MaskTool.Eraser);
        Press(8, 5);
        Release();
        Check(LabelAt(8, 5) == 0, "erased");
        Paste();
        Check(LabelAt(8, 5) == 2 && Selection.Contains(8, 5), "pasted back where it was");
        Selection.SetRect(new RectI(30, 0, 34, 48));
        SetSelected(6);
        Check(LabelAt(40, 20) == 6 && LabelAt(29, 20) == 0, "the selection filled with a class");
        Undo();
        Check(LabelAt(40, 20) == 0, "and undone");
        Selection.Clear();
        SetTool(MaskTool.SelectWand);
        Press(50, 10);
        Check(Selection.Contains(33, 40) && !Selection.Contains(31, 40), "the magic wand by color");
        SetTool(MaskTool.SelectRect);
        Press(0, 0, new PointF(32, 0), Modifiers.Ctrl);
        Move(0, 0, new PointF(64, 48));
        Release();
        Check(Selection.IsEmpty, "Ctrl subtracts");
        ActiveClass = 2;
        SelectActiveClass();
        Check(Selection.Contains(8, 5) && !Selection.Contains(20, 20), "every pixel of a class");
        Check(Actions().Count >= 12, "the menu commands");
        pump();
        Console.WriteLine(failures == 0 ? "mask paint self test: OK" : $"mask paint self test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }
}
