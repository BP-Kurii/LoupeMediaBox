// The image editor demo's text tool (C#; demo/cpp/text_tool.h and demo/python/text_tool.py do
// the same): a click makes a text layer (or edits the one under the pointer), typing goes in
// through the library's keyboard hooks (Editing.TextInput, EditKey, EditText), the caret and the
// selection are overlays placed with the layer's caret geometry (TextCaret, TextIndexAt,
// TextRangeRects). The library ships no text tool; this is what a host builds.
//
// Indexes are UTF-16 indexes into the string (the binding converts them); the caret never
// stops inside a surrogate pair.

using Lmb;

namespace Lmb.Demo;

public sealed class TextTool
{
    private readonly LoupeMediaBox box;
    private readonly Action changed, undo;
    private readonly Action<Layer, TextSettings?> commit;
    private bool created, dragging;
    private TextSettings? before;
    private string clip = "";
    private Overlay? caretOverlay, selectionOverlay, frameOverlay, hoverOverlay;
    /// <summary>The caret blinks like the system's (seconds on, as long off).</summary>
    public const double CaretBlink = 0.53;

    /// <summary>onCommit(layer, settings before or null for a new layer): an edit ended.</summary>
    public TextTool(LoupeMediaBox box, Action onChange, Action<Layer, TextSettings?> onCommit, Action onUndo)
    {
        this.box = box;
        changed = onChange;
        commit = onCommit;
        undo = onUndo;
        box.EditKey += (_, e) => Key(e.Key, e.Modifiers);
        box.EditText += (_, e) => Insert(e.Value);
        box.LayerRemove += (_, e) =>
        {
            if (Layer != null && e.Layer == Layer) // (removed from outside: nothing to finish)
            {
                Layer = null;
                box.Editing.TextInput = false;
                Show();
            }
        };
    }

    public TextSettings Style = new() { Size = 48 }; // for new text, and what the Text menu changes
    public Layer? Layer { get; private set; }
    public bool Editing => Layer != null;
    public string Text { get; private set; } = "";
    public int Caret { get; private set; }
    public int Anchor { get; private set; }

    /// <summary>The topmost visible text layer under a document point.</summary>
    public Layer? TextLayerAt(PointF p) => Find(box.Layers, p);

    private static Layer? Find(Layers stack, PointF p)
    {
        for (int i = stack.Count - 1; i >= 0; --i)
        {
            var l = stack[i];
            if (!l.Visible)
                continue;
            if (l.IsGroup)
            {
                if (Find(l.Children, p) is { } hit)
                    return hit;
            }
            else if (l.IsText && Inside(l, p))
                return l;
        }
        return null;
    }

    private static bool Inside(Layer l, PointF p)
    {
        var q = l.Transform.MapFromDocument(p);
        return q.X >= 0 && q.Y >= 0 && q.X < l.Size.Width && q.Y < l.Size.Height;
    }

    private int IndexAt(PointF p) => Layer!.TextIndexAt(Layer.Transform.MapFromDocument(p));

    /// <summary>In the edited text: the caret (Shift: extends the selection); on another text
    /// layer: edits it; elsewhere: a new text layer.</summary>
    public void Press(PointF p, Modifiers mods, Layers target, Color color, int number)
    {
        if (Layer != null && Inside(Layer, p))
        {
            Caret = IndexAt(p);
            if (!mods.HasFlag(Modifiers.Shift))
                Anchor = Caret;
            dragging = true;
            Show();
            return;
        }
        Finish();
        if (TextLayerAt(p) is { } hit)
        {
            Begin(hit, false);
            Caret = Anchor = IndexAt(p);
            dragging = true;
            Show();
            return;
        }
        var l = target.Add();
        l.Name = $"Text {number}";
        l.SetText(Style with { Text = "", Color = color });
        var c = l.TextCaret(0); // the caret's middle where the click was
        l.Transform.X = p.X - c.X;
        l.Transform.Y = p.Y - c.Y - c.Height / 2;
        Begin(l, true);
    }

    /// <summary>The pointer without a button (null: gone): a text layer under it gets a frame (a click edits it).</summary>
    public void Hover(PointF? p)
    {
        var l = p is { } q ? TextLayerAt(q) : null;
        if (l != null && l == Layer)
            l = null; // (the edited one has its frame already)
        var o = Make(ref hoverOverlay);
        o.Visible = l != null;
        if (l == null)
            return;
        var outline = new VectorPath();
        AddRect(outline, l, new RectF(0, 0, l.Size.Width, l.Size.Height));
        o.StrokeColor = Color.FromRgb(60, 120, 255);
        o.StrokeWidth = 1;
        o.DashLength = 0;
        o.SetPath(outline);
    }

    public void Move(PointF p)
    {
        if (!dragging || Layer == null)
            return;
        Caret = IndexAt(p);
        Show();
    }

    public void Release() => dragging = false;

    /// <summary>The edit ends (the tool changed, Escape, a click elsewhere); an empty new text goes away.</summary>
    public void Finish()
    {
        Hover(null);
        if (Layer is not { } l)
            return;
        Layer = null;
        box.Editing.TextInput = false;
        Show();
        if (Text.Length == 0 && created)
        {
            var stack = l.Parent?.Children ?? box.Layers;
            stack.Remove(stack.IndexOf(l));
        }
        else if (created || l.TextSettings != before)
            commit(l, created ? null : before);
        changed();
    }

    /// <summary>A style change from the Text menu; the edited layer (or `other`, a selected text layer) follows.</summary>
    public void SetStyle(Func<TextSettings, TextSettings> change, Layer? other)
    {
        Style = change(Style);
        var l = Layer ?? (other is { IsText: true } ? other : null);
        if (l == null)
            return;
        var old = l.TextSettings;
        var s = change(old);
        if (Layer != null)
        {
            l.SetText(s with { Text = Text });
            Show();
        }
        else
        {
            l.SetText(s);
            commit(l, old);
        }
    }

    // ---- the keyboard (the library sends it because Editing.TextInput is on) ----
    public void Key(Lmb.Key key, Modifiers mods)
    {
        if (Layer == null)
            return;
        bool shift = mods.HasFlag(Modifiers.Shift), ctrl = mods.HasFlag(Modifiers.Ctrl);
        int n = Text.Length;
        void Go(int to)
        {
            int from = Caret;
            Caret = Math.Clamp(to, 0, n);
            if (Caret > 0 && Caret < n && char.IsLowSurrogate(Text[Caret]))
                Caret += Caret < from ? -1 : 1; // (never inside a pair: on in the direction it moved)
            if (!shift)
                Anchor = Caret;
            Show();
        }
        switch (key)
        {
            case Lmb.Key.Left: Go(ctrl ? WordStart(Caret) : Caret - 1); return;
            case Lmb.Key.Right: Go(ctrl ? WordEnd(Caret) : Caret + 1 + (Caret + 1 < n && char.IsLowSurrogate(Text[Caret + 1]) ? 1 : 0)); return;
            case Lmb.Key.Home: Go(ctrl ? 0 : Layer.TextLineStart(Caret)); return;
            case Lmb.Key.End: Go(ctrl ? n : Layer.TextLineEnd(Caret)); return;
            case Lmb.Key.Up:
            case Lmb.Key.Down:
            {
                var c = Layer.TextCaret(Caret);
                double y = key == Lmb.Key.Up ? c.Y - c.Height / 2 : c.Y + c.Height * 1.5;
                Go(y < 0 || y > Layer.Size.Height ? (key == Lmb.Key.Up ? 0 : n) : Layer.TextIndexAt(new PointF(c.X, y)));
                return;
            }
            case Lmb.Key.Backspace:
                if (Caret == Anchor && Caret > 0)
                    Anchor = Caret - (Caret > 1 && char.IsLowSurrogate(Text[Caret - 1]) ? 2 : 1);
                Insert("");
                return;
            case Lmb.Key.Delete:
                if (Caret == Anchor && Caret < n)
                    Anchor = Caret + (Caret + 1 < n && char.IsHighSurrogate(Text[Caret]) ? 2 : 1);
                Insert("");
                return;
            case Lmb.Key.Enter: Insert("\n"); return;
            case Lmb.Key.Escape: Finish(); return;
        }
        if (!ctrl)
            return; // (characters come as EditText)
        switch (key)
        {
            case Lmb.Key.A: Anchor = 0; Caret = n; Show(); break;
            case Lmb.Key.C: clip = Selected; break;
            case Lmb.Key.X: clip = Selected; Insert(""); break;
            case Lmb.Key.V: Insert(clip); break;
            case Lmb.Key.B: SetStyle(s => s with { Weight = s.Weight >= 700 ? 400 : 700 }, null); break;
            case Lmb.Key.I: SetStyle(s => s with { Italic = !s.Italic }, null); break;
            case Lmb.Key.U: SetStyle(s => s with { Underline = !s.Underline }, null); break;
            case Lmb.Key.Z: Finish(); undo(); break;
        }
    }

    /// <summary>Typed text (or "" to delete): replaces the selection.</summary>
    public void Insert(string s)
    {
        if (Layer == null)
            return;
        int a = Math.Min(Caret, Anchor), b = Math.Max(Caret, Anchor);
        Text = Text[..a] + s + Text[b..];
        Caret = Anchor = a + s.Length;
        Layer.SetText(Layer.TextSettings with { Text = Text });
        Show();
    }

    public string Selected => Text[Math.Min(Caret, Anchor)..Math.Max(Caret, Anchor)];

    private int WordStart(int i)
    {
        while (i > 0 && Text[i - 1] == ' ')
            --i;
        while (i > 0 && Text[i - 1] != ' ' && Text[i - 1] != '\n')
            --i;
        return i;
    }

    private int WordEnd(int i)
    {
        while (i < Text.Length && Text[i] == ' ')
            ++i;
        while (i < Text.Length && Text[i] != ' ' && Text[i] != '\n')
            ++i;
        return i;
    }

    private void Begin(Layer l, bool isNew)
    {
        Layer = l;
        created = isNew;
        before = l.TextSettings;
        Text = before.Text;
        Caret = Anchor = Text.Length;
        box.Editing.TextInput = true;
        Show();
        changed();
    }

    // ---- the overlays: the caret, the selection and a dashed frame around the edited text ----
    private Overlay Make(ref Overlay? slot)
    {
        slot ??= box.Overlays.Add();
        slot.Z = 90;
        return slot;
    }

    private void AddRect(VectorPath path, RectF r) => AddRect(path, Layer!, r);

    private static void AddRect(VectorPath path, Layer layer, RectF r)
    {
        var t = layer.Transform;
        path.AddPolygon(new[]
        {
            t.MapToDocument(new PointF(r.X, r.Y)), t.MapToDocument(new PointF(r.X + r.Width, r.Y)),
            t.MapToDocument(new PointF(r.X + r.Width, r.Y + r.Height)), t.MapToDocument(new PointF(r.X, r.Y + r.Height)),
        });
    }

    private void Show()
    {
        var caret = Make(ref caretOverlay);
        var sel = Make(ref selectionOverlay);
        var frame = Make(ref frameOverlay);
        caret.Visible = sel.Visible = frame.Visible = Layer != null;
        if (Layer == null)
        {
            box.Editing.SetTextCursor(default);
            return;
        }
        var t = Layer.Transform;
        var c = Layer.TextCaret(Caret);
        var top = t.MapToDocument(new PointF(c.X, c.Y));
        var bottom = t.MapToDocument(new PointF(c.X, c.Y + c.Height));
        caret.StrokeColor = Color.FromRgb(0, 0, 0);
        caret.BlinkInterval = CaretBlink; // (SetPath shows it at once: steady while typing)
        caret.StrokeWidth = 2;
        caret.SetPath(new VectorPath().MoveTo(top.X, top.Y).LineTo(bottom.X, bottom.Y));
        // the input method's windows next to the caret
        box.Editing.SetTextCursor(new RectF(Math.Min(top.X, bottom.X), Math.Min(top.Y, bottom.Y), Math.Abs(bottom.X - top.X), Math.Abs(bottom.Y - top.Y)));
        var marked = new VectorPath();
        foreach (var r in Layer.TextRangeRects(Anchor, Caret))
            AddRect(marked, r);
        sel.FillColor = new Color(60, 120, 255, 90);
        sel.StrokeWidth = 0;
        sel.SetPath(marked);
        var outline = new VectorPath();
        AddRect(outline, new RectF(0, 0, Layer.Size.Width, Layer.Size.Height));
        frame.StrokeColor = Color.FromRgb(255, 255, 255);
        frame.GapColor = Color.FromRgb(0, 0, 0);
        frame.DashLength = 4;
        frame.StrokeWidth = 1;
        frame.SetPath(outline);
    }
}
