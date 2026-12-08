// A pixel selection for the demo editors (image editor and mask paint), shared by their
// Avalonia, WPF and WinForms versions: one byte per pixel (0/1) in document coordinates,
// made with a rectangle, an ellipse, a lasso or a magic wand, combined with the existing one
// (replace, add, subtract, intersect). Shown with the library's overlays: moving dashes along
// its outline ("marching ants") and a dashed preview while dragging. Also the menu command
// type the cores hand to the UIs.

using Lmb;

namespace Lmb.Demo;

public enum SelectShape { Rectangle, Ellipse, Lasso }
public enum SelectMode { Replace, Add, Subtract, Intersect }

/// <summary>A menu command of a demo core (every toolkit builds its menus from these).</summary>
public sealed record DemoAction(string Menu, string Label, string Shortcut, Action Run, Func<bool>? Checked = null, bool SeparatorBefore = false);

public sealed class Selection
{
    public static readonly (SelectMode Mode, string Label)[] Modes =
    {
        (SelectMode.Replace, "New selection"), (SelectMode.Add, "Add to the selection (Shift)"),
        (SelectMode.Subtract, "Subtract from the selection (Ctrl)"), (SelectMode.Intersect, "Intersect with the selection"),
    };

    private readonly LoupeMediaBox box;
    private byte[] mask = Array.Empty<byte>();
    private SelectShape shape;
    private SelectMode current;
    private PointF start, last;
    private readonly List<PointF> points = new();
    private Overlay? outline, preview;

    public Selection(LoupeMediaBox box) => this.box = box;

    public SelectMode Mode = SelectMode.Replace;
    public int Width { get; private set; }
    public int Height { get; private set; }
    public bool Dragging { get; private set; }

    public void Resize(int w, int h)
    {
        Width = Math.Max(0, w);
        Height = Math.Max(0, h);
        mask = new byte[Width * Height];
        Show();
    }

    private RectI? bounds; // of the selected pixels (null: nothing), kept up to date on every change: painting asks per pixel
    public bool IsEmpty => bounds == null;
    public bool Contains(int x, int y) => x >= 0 && y >= 0 && x < Width && y < Height && mask[y * Width + x] != 0;
    /// <summary>Painting tools stay inside a selection (everywhere when there is none).</summary>
    public bool Allows(int x, int y) => IsEmpty || Contains(x, y);

    public RectI? Bounds() => bounds;

    private void Measure()
    {
        int x0 = Width, y0 = -1, x1 = -1, y1 = -1;
        for (int y = 0; y < Height; ++y)
        {
            var row = new ReadOnlySpan<byte>(mask, y * Width, Width);
            int a = row.IndexOf((byte)1);
            if (a < 0)
                continue;
            x0 = Math.Min(x0, a);
            x1 = Math.Max(x1, row.LastIndexOf((byte)1));
            if (y0 < 0)
                y0 = y;
            y1 = y;
        }
        bounds = y0 < 0 ? null : new RectI(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    }

    public void SelectAll() { Array.Fill(mask, (byte)1); Show(); }
    public void Clear() { Array.Fill(mask, (byte)0); Show(); }
    public void Invert()
    {
        for (int i = 0; i < mask.Length; ++i)
            mask[i] = (byte)(mask[i] != 0 ? 0 : 1);
        Show();
    }

    public void SetRect(RectI r)
    {
        Array.Fill(mask, (byte)0);
        for (int y = Math.Max(0, r.Y); y < Math.Min(Height, r.Y + r.Height); ++y)
            for (int x = Math.Max(0, r.X); x < Math.Min(Width, r.X + r.Width); ++x)
                mask[y * Width + x] = 1;
        Show();
    }

    private SelectMode ModeFor(Modifiers mods)
    {
        bool shift = mods.HasFlag(Modifiers.Shift), ctrl = mods.HasFlag(Modifiers.Ctrl);
        return shift && ctrl ? SelectMode.Intersect : shift ? SelectMode.Add : ctrl ? SelectMode.Subtract : Mode;
    }

    // ---- making one (the edit events in document coordinates) ----
    public void Begin(SelectShape s, PointF p, Modifiers mods)
    {
        shape = s;
        current = ModeFor(mods);
        start = last = p;
        points.Clear();
        points.Add(p);
        Dragging = true;
        ShowPreview();
    }

    public void Update(PointF p)
    {
        if (!Dragging)
            return;
        last = p;
        var q = points[^1];
        if (shape == SelectShape.Lasso && Math.Sqrt((p.X - q.X) * (p.X - q.X) + (p.Y - q.Y) * (p.Y - q.Y)) >= 1.0)
            points.Add(p);
        ShowPreview();
    }

    public void Finish()
    {
        if (!Dragging)
            return;
        Dragging = false;
        if (preview != null)
            preview.Visible = false;
        double x0 = Math.Min(start.X, last.X), x1 = Math.Max(start.X, last.X), y0 = Math.Min(start.Y, last.Y), y1 = Math.Max(start.Y, last.Y);
        if (Math.Abs(last.X - start.X) < 1 && Math.Abs(last.Y - start.Y) < 1 && shape != SelectShape.Lasso && current == SelectMode.Replace)
        {
            Clear(); // a click without dragging deselects
            return;
        }
        var s = new byte[mask.Length];
        for (int y = 0; y < Height; ++y)
            for (int x = 0; x < Width; ++x)
            {
                double cx = x + 0.5, cy = y + 0.5; // the pixel's center decides
                bool inside = shape switch
                {
                    SelectShape.Rectangle => cx >= x0 && cx < x1 && cy >= y0 && cy < y1,
                    SelectShape.Ellipse => x1 > x0 && y1 > y0 && Math.Pow((cx - (x0 + x1) / 2) / ((x1 - x0) / 2), 2) + Math.Pow((cy - (y0 + y1) / 2) / ((y1 - y0) / 2), 2) <= 1,
                    _ => InsidePolygon(cx, cy),
                };
                s[y * Width + x] = (byte)(inside ? 1 : 0);
            }
        Combine(s);
    }

    private bool InsidePolygon(double x, double y) // even-odd
    {
        bool inside = false;
        for (int i = 0, j = points.Count - 1; i < points.Count; j = i++)
        {
            var a = points[i];
            var b = points[j];
            if ((a.Y > y) != (b.Y > y) && x < (b.X - a.X) * (y - a.Y) / (b.Y - a.Y) + a.X)
                inside = !inside;
        }
        return points.Count >= 3 && inside;
    }

    /// <summary>The magic wand: the 4-connected region where `similar(x, y)` holds, from (sx, sy).</summary>
    public void Wand(int sx, int sy, Modifiers mods, Func<int, int, bool> similar)
    {
        if (sx < 0 || sy < 0 || sx >= Width || sy >= Height)
            return;
        current = ModeFor(mods);
        var region = new byte[mask.Length];
        var todo = new Stack<(int, int)>();
        todo.Push((sx, sy));
        region[sy * Width + sx] = 1;
        while (todo.Count > 0)
        {
            var (x, y) = todo.Pop();
            foreach (var (nx, ny) in new[] { (x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1) })
                if (nx >= 0 && ny >= 0 && nx < Width && ny < Height && region[ny * Width + nx] == 0 && similar(nx, ny))
                {
                    region[ny * Width + nx] = 1;
                    todo.Push((nx, ny));
                }
        }
        Combine(region);
    }

    /// <summary>Every pixel where `pick(x, y)` holds, combined like a shape.</summary>
    public void SelectWhere(Func<int, int, bool> pick, Modifiers mods = Modifiers.None)
    {
        current = ModeFor(mods);
        var s = new byte[mask.Length];
        for (int y = 0; y < Height; ++y)
            for (int x = 0; x < Width; ++x)
                s[y * Width + x] = (byte)(pick(x, y) ? 1 : 0);
        Combine(s);
    }

    private void Combine(byte[] s)
    {
        for (int i = 0; i < mask.Length; ++i)
            mask[i] = current switch
            {
                SelectMode.Replace => s[i],
                SelectMode.Add => (byte)(mask[i] | s[i]),
                SelectMode.Subtract => (byte)(mask[i] != 0 && s[i] == 0 ? 1 : 0),
                _ => (byte)(mask[i] != 0 && s[i] != 0 ? 1 : 0),
            };
        Show();
    }

    // ---- the overlays ----
    private Overlay Make(ref Overlay? slot)
    {
        if (slot == null)
        {
            slot = box.Overlays.Add();
            slot.Z = 100;
            slot.Antialiased = false;
            slot.StrokeColor = Color.FromRgb(255, 255, 255);
            slot.GapColor = Color.FromRgb(0, 0, 0);
            slot.StrokeWidth = 1;
            slot.DashLength = 4;
        }
        return slot;
    }

    // the outline: every edge between a selected and an unselected pixel, joined into runs
    private void Show()
    {
        Measure(); // (once per change)
        var o = Make(ref outline);
        var path = new VectorPath();
        bool At(int x, int y) => x >= 0 && y >= 0 && x < Width && y < Height && mask[y * Width + x] != 0;
        for (int y = 0; y <= Height; ++y)
            for (int x = 0; x < Width;)
            {
                if (At(x, y - 1) == At(x, y)) { ++x; continue; }
                int x0 = x;
                while (x < Width && At(x, y - 1) != At(x, y))
                    ++x;
                path.MoveTo(x0, y).LineTo(x, y);
            }
        for (int x = 0; x <= Width; ++x)
            for (int y = 0; y < Height;)
            {
                if (At(x - 1, y) == At(x, y)) { ++y; continue; }
                int y0 = y;
                while (y < Height && At(x - 1, y) != At(x, y))
                    ++y;
                path.MoveTo(x, y0).LineTo(x, y);
            }
        o.SetPath(path);
        o.Visible = !path.IsEmpty;
        o.DashSpeed = 8; // the ants march
    }

    private void ShowPreview()
    {
        var o = Make(ref preview);
        var path = new VectorPath();
        double x0 = Math.Min(start.X, last.X), y0 = Math.Min(start.Y, last.Y), w = Math.Abs(last.X - start.X), h = Math.Abs(last.Y - start.Y);
        if (shape == SelectShape.Rectangle)
            path.AddRect(x0, y0, w, h);
        else if (shape == SelectShape.Ellipse)
            path.AddEllipse(x0 + w / 2, y0 + h / 2, w / 2, h / 2);
        else if (points.Count >= 2)
            path.AddPolygon(points);
        o.SetPath(path);
        o.Visible = true;
    }

    /// <summary>Checks of the selection itself, shared by both editors' self tests.</summary>
    public void RunChecks(Action<bool, string> check)
    {
        Begin(SelectShape.Rectangle, new PointF(10, 10), Modifiers.None);
        Update(new PointF(50, 40));
        Finish();
        check(Contains(20, 20) && !Contains(60, 20) && Bounds() == new RectI(10, 10, 40, 30), "a rectangle");
        Begin(SelectShape.Rectangle, new PointF(60, 10), Modifiers.Shift);
        Update(new PointF(80, 40));
        Finish();
        check(Contains(20, 20) && Contains(70, 20), "Shift adds");
        Begin(SelectShape.Rectangle, new PointF(15, 15), Modifiers.Ctrl);
        Update(new PointF(25, 25));
        Finish();
        check(!Contains(20, 20) && Contains(30, 30), "Ctrl subtracts");
        Begin(SelectShape.Ellipse, new PointF(0, 0), Modifiers.None);
        Update(new PointF(20, 20));
        Finish();
        check(Contains(10, 10) && !Contains(1, 1), "an ellipse");
        Begin(SelectShape.Lasso, new PointF(30, 0), Modifiers.None);
        foreach (var p in new[] { new PointF(40, 0), new PointF(40, 10), new PointF(30, 10) })
            Update(p);
        Finish();
        check(Contains(35, 5) && !Contains(45, 5), "a lasso");
        Invert();
        check(!Contains(35, 5) && Contains(45, 5), "inverted");
        Clear();
        check(IsEmpty, "cleared");
    }
}
