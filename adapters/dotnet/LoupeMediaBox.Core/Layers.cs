// Layers and Layer (.NET): a layer stack and one layer over the C API's handles. One
// managed Layer per native layer; it becomes invalid when the layer is removed.

using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using Lmb.Interop;

namespace Lmb;

/// <summary>A layer stack: box.Layers or a group's Children.</summary>
public sealed unsafe class Layers : IReadOnlyList<Layer>
{
    private readonly LoupeMediaBox box;
    private readonly Layer? owner;
    internal Layers(LoupeMediaBox box, Layer? owner) => (this.box, this.owner) = (box, owner);
    private IntPtr G => owner?.H ?? IntPtr.Zero;

    /// <summary>The group these layers belong to (null: box.Layers).</summary>
    public Layer? Owner => owner;
    public int Count => Native.lmb_stack_count(box.H, G);
    public Layer this[int index] => box.LayerFor(Native.lmb_stack_at(box.H, G, index)) ?? throw new ArgumentOutOfRangeException(nameof(index));
    public Layer Add() => Insert(Count);
    public Layer Insert(int index) => box.LayerFor(Native.lmb_stack_insert(box.H, G, index, 0, "")) ?? throw new ArgumentOutOfRangeException(nameof(index));
    public Layer AddGroup(string name = "") => InsertGroup(Count, name);
    public Layer InsertGroup(int index, string name = "") => box.LayerFor(Native.lmb_stack_insert(box.H, G, index, 1, name)) ?? throw new ArgumentOutOfRangeException(nameof(index));
    /// <summary>A PSD's layer tree as a group on top (other files: an image layer). Throws IOException;
    /// <paramref name="warnings"/> receives what was left out (adjustment layers, effects, ...).</summary>
    public Layer AddLayered(string path, List<string>? warnings = null)
    {
        Span<byte> err = stackalloc byte[512];
        var notes = new byte[8192];
        IntPtr h;
        fixed (byte* e = err)
        fixed (byte* w = notes)
            h = Native.lmb_stack_add_layered(box.H, G, path, e, err.Length, w, notes.Length);
        var text = Strings.Error(notes);
        if (warnings != null && text.Length > 0)
            warnings.AddRange(text.Split('\n'));
        return box.LayerFor(h) ?? throw new System.IO.IOException(Strings.Error(err));
    }
    /// <summary>False when canceled (BeforeLayerRemove) or out of range.</summary>
    public bool Remove(int index) => Native.lmb_stack_remove(box.H, G, index) == 0;
    public bool Move(int from, int to) => Native.lmb_stack_move(box.H, G, from, to) == 0;
    /// <summary>One step toward the top; false at the top or when canceled.</summary>
    public bool MoveUp(int index) => CheckIndex(index) && index + 1 < Count && Move(index, index + 1);
    /// <summary>One step toward the bottom; false at the bottom or when canceled.</summary>
    public bool MoveDown(int index) => CheckIndex(index) && index > 0 && Move(index, index - 1);
    private bool CheckIndex(int index) => index >= 0 && index < Count ? true : throw new ArgumentOutOfRangeException(nameof(index));
    public void Clear()
    {
        for (int i = Count - 1; i >= 0; --i)
            Remove(i);
    }
    public int IndexOf(Layer layer)
    {
        for (int i = 0; i < Count; ++i)
            if (this[i] == layer)
                return i;
        return -1;
    }
    /// <summary>A layer by path ("Group/Sub/Name").</summary>
    public Layer? Find(string path) => box.LayerFor(Native.lmb_stack_find(box.H, G, path));
    public IReadOnlyList<Layer> FindByTag(string tag)
    {
        int n = Native.lmb_stack_find_by_tag(box.H, G, tag, null, 0);
        var handles = new IntPtr[Math.Max(0, n)];
        fixed (IntPtr* p = handles)
            n = Native.lmb_stack_find_by_tag(box.H, G, tag, p, handles.Length);
        var list = new List<Layer>();
        for (int i = 0; i < Math.Min(n, handles.Length); ++i)
            list.Add(box.LayerFor(handles[i])!);
        return list;
    }
    public IEnumerator<Layer> GetEnumerator()
    {
        for (int i = 0; i < Count; ++i)
            yield return this[i];
    }
    IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
}

/// <summary>A layer (or a group of layers). Valid until removed (then members throw).</summary>
public sealed unsafe class Layer
{
    private readonly LoupeMediaBox box;
    private IntPtr handle;
    internal Layer(LoupeMediaBox box, IntPtr handle)
    {
        this.box = box;
        this.handle = handle;
        Adjustments = new Adjustments(this);
        Transform = new LayerTransform(this);
    }
    internal void Invalidate() => handle = IntPtr.Zero;
    internal IntPtr H => handle != IntPtr.Zero ? handle : throw new InvalidOperationException("the layer was removed");
    public bool IsValid => handle != IntPtr.Zero;

    public Adjustments Adjustments { get; }
    public LayerTransform Transform { get; }

    public string Name { get => Strings.Read((p, n) => Native.lmb_layer_get_name(H, (byte*)p, n)); set => Native.lmb_layer_set_name(H, value ?? ""); }
    public bool Visible { get => Native.lmb_layer_get_visible(H) != 0; set => Native.lmb_layer_set_visible(H, value ? 1 : 0); }
    public double Opacity { get => Native.lmb_layer_get_opacity(H); set => Native.lmb_layer_set_opacity(H, value); }
    public BlendMode BlendMode { get => (BlendMode)Native.lmb_layer_get_blend_mode(H); set => Native.lmb_layer_set_blend_mode(H, (int)value); }
    public BlendScope BlendScope { get => (BlendScope)Native.lmb_layer_get_blend_scope(H); set => Native.lmb_layer_set_blend_scope(H, (int)value); }
    /// <summary>Media: seconds after the timeline start it begins.</summary>
    public double Delay { get => Native.lmb_layer_get_delay(H); set => Native.lmb_layer_set_delay(H, value); }
    public double Volume { get => Native.lmb_layer_get_volume(H); set => Native.lmb_layer_set_volume(H, value); }
    public Rotation Rotation { get => (Rotation)Native.lmb_layer_get_rotation(H); set => Native.lmb_layer_set_rotation(H, (int)value); }
    public bool MaskEnabled { get => Native.lmb_layer_get_mask_enabled(H) != 0; set => Native.lmb_layer_set_mask_enabled(H, value ? 1 : 0); }
    public bool MaskInverted { get => Native.lmb_layer_get_mask_inverted(H) != 0; set => Native.lmb_layer_set_mask_inverted(H, value ? 1 : 0); }
    public bool EditLocked { get => Native.lmb_layer_get_edit_locked(H) != 0; set => Native.lmb_layer_set_edit_locked(H, value ? 1 : 0); }
    /// <summary>The profile of the layer's pixels (after Load: the file's); null: none (sRGB).</summary>
    public ColorProfile? ColorProfile
    {
        get => ColorProfile.FromGetter((b, n) => Native.lmb_layer_get_color_profile(H, (byte*)b, n));
        set => ColorProfile.Set(value, (p, n) => Native.lmb_layer_set_color_profile(H, (byte*)p, n));
    }
    /// <summary>False: the pixels are taken as they are (no conversion). Default true.</summary>
    public bool ColorManaged { get => Native.lmb_layer_get_color_managed(H) != 0; set => Native.lmb_layer_set_color_managed(H, value ? 1 : 0); }

    public bool IsGroup => Native.lmb_layer_is_group(H) != 0;
    public Layers Children => IsGroup ? new Layers(box, this) : throw new InvalidOperationException("not a group");
    public Layer? Parent => box.LayerFor(Native.lmb_layer_parent(H));
    public string Path => Strings.Read((p, n) => Native.lmb_layer_get_path(H, (byte*)p, n));
    /// <summary>Moves the layer into another stack (group null: box.Layers).</summary>
    public bool MoveTo(Layer? group, int index) => Native.lmb_layer_move_to(box.H, H, group?.H ?? IntPtr.Zero, index) == 0;

    // ---- content ----
    public bool Load(string path) => Native.lmb_layer_load(H, path) != 0;
    /// <summary>A page of a PDF/AI (Ghostscript) or multi-page TIFF; 0 is the first.</summary>
    public bool LoadPage(string path, int page) => Native.lmb_layer_load_page(H, path, page) != 0;
    /// <summary>The page shown (0 for files without pages).</summary>
    public int Page => Native.lmb_layer_page(H);
    /// <summary>How many pages the file has (1 for other images; 0: unreadable / a PDF without Ghostscript).</summary>
    public static int PageCount(string path) => Native.lmb_page_count(path);
    /// <summary>An image, video or audio file in memory (a video goes to a temporary file the layer keeps).</summary>
    public bool LoadFromMemory(ReadOnlySpan<byte> data)
    {
        fixed (byte* p = data)
            return Native.lmb_layer_load_from_memory(H, (IntPtr)p, (nuint)data.Length) != 0;
    }
    /// <summary>From a stream: its content from the current position to the end (afterwards the
    /// position is at the end). A MemoryStream's buffer is used without a copy.</summary>
    public bool Load(System.IO.Stream stream)
    {
        ArgumentNullException.ThrowIfNull(stream);
        if (stream is System.IO.MemoryStream ms && ms.TryGetBuffer(out ArraySegment<byte> buffer))
        {
            int start = (int)Math.Min(ms.Position, ms.Length);
            bool ok = LoadFromMemory(buffer.AsSpan(start, (int)ms.Length - start));
            ms.Position = ms.Length;
            return ok;
        }
        using var copy = new System.IO.MemoryStream();
        stream.CopyTo(copy);
        return LoadFromMemory(copy.GetBuffer().AsSpan(0, (int)copy.Length));
    }
    /// <summary>Premultiplied BGRA pixels.</summary>
    public bool SetImage(Image image)
    {
        fixed (byte* p = image.Data)
            return Native.lmb_layer_set_image(H, p, image.Width, image.Height, image.Stride) != 0;
    }
    public void ClearImage() => Native.lmb_layer_clear_image(H);
    /// <summary>As shown (turned by Rotation).</summary>
    public SizeI Size { get { int w, h; Native.lmb_layer_get_size(H, &w, &h); return new SizeI(w, h); } }
    /// <summary>A copy of the layer's pixels (as decoded / the current media frame, unturned), null when empty.</summary>
    public Image? Image
    {
        get
        {
            int w, h; // the decoded pixels: unturned, and reduced for a video playing zoomed out
            Native.lmb_layer_get_image_size(H, &w, &h);
            var s = new SizeI(w, h);
            if (s.IsEmpty)
                return null;
            var img = new Image(s.Width, s.Height);
            fixed (byte* p = img.Data)
                return Native.lmb_layer_copy_image(H, p, s.Width, s.Height, img.Stride) == 0 ? img : null;
        }
    }
    // ---- layer style: Photoshop's layer effects ----
    /// <summary>A copy of the layer's style; set a changed one back.</summary>
    public LayerStyle Style
    {
        get
        {
            var data = (System.Text.Json.Nodes.JsonObject)System.Text.Json.Nodes.JsonNode.Parse(
                Strings.Read((p, n) => Native.lmb_layer_get_style_json(H, (byte*)p, n)))!;
            void Walk(System.Text.Json.Nodes.JsonObject o)
            {
                foreach (var key in o.Select(p => p.Key).ToList())
                    if (o[key] is System.Text.Json.Nodes.JsonObject child)
                        Walk(child);
                    else if (o[key] is System.Text.Json.Nodes.JsonArray items)
                        foreach (var item in items.OfType<System.Text.Json.Nodes.JsonObject>())
                            Walk(item);
                    else if (key == "pattern" && o[key] is System.Text.Json.Nodes.JsonValue v && v.TryGetValue(out double index))
                    {
                        int w, h;
                        Image? img = null;
                        if (Native.lmb_layer_get_style_pattern(H, (int)index, null, 0, &w, &h) != 0)
                        {
                            img = new Image(w, h);
                            fixed (byte* d = img.Data)
                                Native.lmb_layer_get_style_pattern(H, (int)index, d, img.Stride, &w, &h);
                        }
                        o[key] = img == null ? null : System.Text.Json.Nodes.JsonValue.Create(img);
                    }
            }
            Walk(data);
            return new LayerStyle(data);
        }
        set
        {
            var (json, patterns) = value.ToNative();
            var handles = new List<GCHandle>();
            var native = new NativeStylePattern[Math.Max(1, patterns.Count)];
            try
            {
                for (int i = 0; i < patterns.Count; ++i)
                {
                    var hnd = GCHandle.Alloc(patterns[i].Data, GCHandleType.Pinned);
                    handles.Add(hnd);
                    native[i] = new NativeStylePattern { Data = hnd.AddrOfPinnedObject(), Width = patterns[i].Width, Height = patterns[i].Height, Stride = patterns[i].Stride };
                }
                var error = new byte[256];
                fixed (NativeStylePattern* np = native)
                fixed (byte* e = error)
                    if (Native.lmb_layer_set_style_json(H, json, (IntPtr)np, patterns.Count, e, error.Length) == 0)
                        throw new ArgumentException("Style: " + Strings.Error(error));
            }
            finally
            {
                foreach (var hnd in handles)
                    hnd.Free();
            }
        }
    }

    // ---- text layers ----
    /// <summary>Makes it a text layer (laid out and drawn by the library, sharp at any zoom); again to change it.</summary>
    public void SetText(TextSettings s)
    {
        var text = Marshal.StringToCoTaskMemUTF8(s.Text ?? "");
        var family = Marshal.StringToCoTaskMemUTF8(s.FontFamily ?? "sans-serif");
        try
        {
            var c = new NativeTextSettings
            {
                Text = text, FontFamily = family, Size = s.Size, Weight = s.Weight, Italic = s.Italic ? 1 : 0, Underline = s.Underline ? 1 : 0,
                Color = s.Color.ToArgb(), Align = (int)s.Align, LineHeight = s.LineHeight, LetterSpacing = s.LetterSpacing, BoxWidth = s.BoxWidth,
                StrokeColor = s.StrokeColor.ToArgb(), StrokeWidth = s.StrokeWidth,
            };
            if (Native.lmb_layer_set_text(H, (IntPtr)(&c)) == 0)
                throw new InvalidOperationException("SetText: a group has no image");
        }
        finally
        {
            Marshal.FreeCoTaskMem(text);
            Marshal.FreeCoTaskMem(family);
        }
    }
    public bool IsText => Native.lmb_layer_is_text(H) != 0;
    public TextSettings TextSettings
    {
        get
        {
            var c = new NativeTextSettings();
            Native.lmb_layer_get_text_settings(H, (IntPtr)(&c));
            return new TextSettings
            {
                Text = Strings.Read((p, n) => Native.lmb_layer_get_text(H, (byte*)p, n)),
                FontFamily = Strings.Read((p, n) => Native.lmb_layer_get_text_font_family(H, (byte*)p, n)),
                Size = c.Size, Weight = c.Weight, Italic = c.Italic != 0, Underline = c.Underline != 0, Color = Color.FromArgb(c.Color),
                Align = (TextAlign)c.Align, LineHeight = c.LineHeight, LetterSpacing = c.LetterSpacing, BoxWidth = c.BoxWidth,
                StrokeColor = Color.FromArgb(c.StrokeColor), StrokeWidth = c.StrokeWidth,
            };
        }
    }
    // The caret geometry in layer pixels as shown. Indexes are UTF-16 indexes into the text (like string).
    private string Text => Strings.Read((p, n) => Native.lmb_layer_get_text(H, (byte*)p, n));
    public RectF TextCaret(int index)
    {
        double x, y, w, h;
        Native.lmb_layer_text_caret(H, TextIndex.ToCodePoints(Text, index), &x, &y, &w, &h);
        return new RectF(x, y, w, h);
    }
    public int TextIndexAt(PointF p) => TextIndex.ToUtf16(Text, Native.lmb_layer_text_index_at(H, p.X, p.Y));
    public IReadOnlyList<RectF> TextRangeRects(int from, int to)
    {
        string t = Text;
        int a = TextIndex.ToCodePoints(t, from), b = TextIndex.ToCodePoints(t, to);
        int n = Native.lmb_layer_text_range_rects(H, a, b, null, 0);
        var buf = new double[Math.Max(1, 4 * n)];
        fixed (double* p = buf)
            Native.lmb_layer_text_range_rects(H, a, b, p, n);
        var list = new List<RectF>(n);
        for (int k = 0; k < n; ++k)
            list.Add(new RectF(buf[4 * k], buf[4 * k + 1], buf[4 * k + 2], buf[4 * k + 3]));
        return list;
    }
    public int TextLineStart(int index) { string t = Text; return TextIndex.ToUtf16(t, Native.lmb_layer_text_line_start(H, TextIndex.ToCodePoints(t, index))); }
    public int TextLineEnd(int index) { string t = Text; return TextIndex.ToUtf16(t, Native.lmb_layer_text_line_end(H, TextIndex.ToCodePoints(t, index))); }

    public bool IsMedia => Native.lmb_layer_is_media(H) != 0;
    public double MediaDuration => Native.lmb_layer_get_media_duration(H);
    public bool IsHardwareDecoded => Native.lmb_layer_is_hardware_decoded(H) != 0;
    public bool IsStillEnhanced => Native.lmb_layer_is_still_enhanced(H) != 0;
    public bool HasError => Native.lmb_layer_has_error(H) != 0;
    public string ErrorMessage => Strings.Read((p, n) => Native.lmb_layer_get_error(H, (byte*)p, n));

    // ---- tags ----
    public bool AddTag(string tag) => Native.lmb_layer_add_tag(H, tag) != 0;
    public bool RemoveTag(string tag) => Native.lmb_layer_remove_tag(H, tag) != 0;
    public bool HasTag(string tag) => Native.lmb_layer_has_tag(H, tag) != 0;
    public IReadOnlyList<string> Tags
    {
        get
        {
            var list = new List<string>();
            int n = Native.lmb_layer_tag_count(H);
            for (int i = 0; i < n; ++i)
                list.Add(Strings.Read((p, c) => Native.lmb_layer_get_tag(H, i, (byte*)p, c)));
            return list;
        }
    }

    // ---- masks ----
    /// <summary>A gray mask (premultiplied BGRA; luminance x alpha = visibility).</summary>
    public bool SetMask(Image mask)
    {
        fixed (byte* p = mask.Data)
            return Native.lmb_layer_set_mask(H, p, mask.Width, mask.Height, mask.Stride) != 0;
    }
    public void ClearMask() => Native.lmb_layer_clear_mask(H);
    public bool HasMask => Native.lmb_layer_has_mask(H) != 0;
    public bool SetVectorMask(VectorPath path, FillRule rule = FillRule.NonZero)
    {
        int[] cmds = path.Commands.ToArray();
        double[] coords = path.Coordinates.ToArray();
        fixed (int* c = cmds)
        fixed (double* x = coords)
            return Native.lmb_layer_set_vector_mask(H, c, cmds.Length, x, coords.Length, (int)rule) != 0;
    }
    public void ClearVectorMask() => Native.lmb_layer_clear_vector_mask(H);
    public bool HasVectorMask => Native.lmb_layer_has_vector_mask(H) != 0;

    // ---- saving ----
    public void Save(string path, bool withAdjustments = true)
    {
        Span<byte> err = stackalloc byte[512];
        fixed (byte* e = err)
            if (Native.lmb_layer_save_ex(H, path, withAdjustments ? 1 : 0, e, err.Length) != 0)
                throw new IOException(Strings.Error(err));
    }

    // ---- pixel access for editing hosts ----
    /// <summary>The layer's pixels to write into (image layers only, not EditLocked), else null.
    /// Dispose the lock (or call Unlock) and say what changed with MarkChanged.</summary>
    public PixelLock? LockPixels() => Lock(false);
    /// <summary>The pixel mask (gray: B = G = R = value) to write into, else null.</summary>
    public PixelLock? LockMaskPixels() => Lock(true);
    private PixelLock? Lock(bool mask)
    {
        byte* data;
        int w, h, s;
        int r = mask ? Native.lmb_layer_lock_mask_pixels(H, &data, &w, &h, &s) : Native.lmb_layer_lock_pixels(H, &data, &w, &h, &s);
        return r == 0 ? new PixelLock(this, mask, data, w, h, s) : null;
    }
    public bool PixelsModified => Native.lmb_layer_pixels_modified(H) != 0;
    /// <summary>An undo snapshot of a part (clamped to the image), null when empty.</summary>
    public Image? CopyRegion(RectI r, bool mask = false)
    {
        int w = r.Width, h = r.Height;
        if (Native.lmb_layer_copy_region(H, mask ? 1 : 0, r.X, r.Y, &w, &h, null, 0) != 0)
            return null;
        var img = new Image(w, h);
        int w2 = w, h2 = h;
        fixed (byte* p = img.Data)
            Native.lmb_layer_copy_region(H, mask ? 1 : 0, Math.Max(0, r.X), Math.Max(0, r.Y), &w2, &h2, p, img.Stride);
        return img;
    }
    public bool PasteRegion(Image part, int x, int y, bool mask = false)
    {
        fixed (byte* p = part.Data)
            return Native.lmb_layer_paste_region(H, mask ? 1 : 0, p, part.Width, part.Height, part.Stride, x, y) == 0;
    }

    public override string ToString() => IsValid ? $"Layer \"{Name}\"" : "Layer (removed)";
}

/// <summary>Writable layer pixels (premultiplied BGRA rows of Stride bytes).</summary>
public sealed unsafe class PixelLock : IDisposable
{
    private Layer? layer;
    private readonly bool mask;
    private byte* data;
    private int x0, y0, x1, y1; // the changed part (empty: x1 <= x0)
    internal PixelLock(Layer layer, bool mask, byte* data, int w, int h, int s)
    {
        this.layer = layer;
        this.mask = mask;
        this.data = data;
        (Width, Height, Stride) = (w, h, s);
    }
    public int Width { get; }
    public int Height { get; }
    public int Stride { get; }
    public Span<byte> Pixels => data != null ? new Span<byte>(data, Stride * Height) : throw new ObjectDisposedException(nameof(PixelLock));
    public IntPtr Address => (IntPtr)data;
    /// <summary>Adds a changed rectangle (unioned until Unlock).</summary>
    public void MarkChanged(int x, int y, int w, int h)
    {
        if (w <= 0 || h <= 0)
            return;
        if (x1 <= x0)
            (x0, y0, x1, y1) = (x, y, x + w, y + h);
        else
            (x0, y0, x1, y1) = (Math.Min(x0, x), Math.Min(y0, y), Math.Max(x1, x + w), Math.Max(y1, y + h));
    }
    public void MarkAllChanged() => MarkChanged(0, 0, Width, Height);
    public void Unlock()
    {
        if (layer == null)
            return;
        int w = Math.Max(0, x1 - x0), h = Math.Max(0, y1 - y0);
        if (mask)
            Native.lmb_layer_unlock_mask_pixels(layer.H, x0, y0, w, h);
        else
            Native.lmb_layer_unlock_pixels(layer.H, x0, y0, w, h);
        layer = null;
        data = null;
    }
    public void Dispose() => Unlock();
}

/// <summary>layer.Adjustments (lmb/adjustments.h): non-destructive effects.</summary>
public sealed class Adjustments
{
    private readonly Layer layer;
    internal Adjustments(Layer layer) => this.layer = layer;
    private double Get(int p) => Native.lmb_layer_get_adjustment(layer.H, p);
    private void Set(int p, double v) => Native.lmb_layer_set_adjustment(layer.H, p, v);
    public bool Enabled { get => Get(Native.LMB_ADJUST_ENABLED) != 0; set => Set(Native.LMB_ADJUST_ENABLED, value ? 1 : 0); }
    public double Brightness { get => Get(Native.LMB_ADJUST_BRIGHTNESS); set => Set(Native.LMB_ADJUST_BRIGHTNESS, value); }
    public double Contrast { get => Get(Native.LMB_ADJUST_CONTRAST); set => Set(Native.LMB_ADJUST_CONTRAST, value); }
    public double Gamma { get => Get(Native.LMB_ADJUST_GAMMA); set => Set(Native.LMB_ADJUST_GAMMA, value); }
    public double Saturation { get => Get(Native.LMB_ADJUST_SATURATION); set => Set(Native.LMB_ADJUST_SATURATION, value); }
    public double Hue { get => Get(Native.LMB_ADJUST_HUE); set => Set(Native.LMB_ADJUST_HUE, value); }
    public bool Threshold { get => Get(Native.LMB_ADJUST_THRESHOLD) != 0; set => Set(Native.LMB_ADJUST_THRESHOLD, value ? 1 : 0); }
    public double ThresholdLevel { get => Get(Native.LMB_ADJUST_THRESHOLD_LEVEL); set => Set(Native.LMB_ADJUST_THRESHOLD_LEVEL, value); }
    public double Sharpen { get => Get(Native.LMB_ADJUST_SHARPEN); set => Set(Native.LMB_ADJUST_SHARPEN, value); }
    public double SharpenRadius { get => Get(Native.LMB_ADJUST_SHARPEN_RADIUS); set => Set(Native.LMB_ADJUST_SHARPEN_RADIUS, value); }
    public double GrainVariance { get => Get(Native.LMB_ADJUST_GRAIN_VARIANCE); set => Set(Native.LMB_ADJUST_GRAIN_VARIANCE, value); }
    public double DenoiseLumaSpatial { get => Get(Native.LMB_ADJUST_DENOISE_LUMA_SPATIAL); set => Set(Native.LMB_ADJUST_DENOISE_LUMA_SPATIAL, value); }
    public double DenoiseLumaTemporal { get => Get(Native.LMB_ADJUST_DENOISE_LUMA_TEMPORAL); set => Set(Native.LMB_ADJUST_DENOISE_LUMA_TEMPORAL, value); }
    public double DenoiseChromaSpatial { get => Get(Native.LMB_ADJUST_DENOISE_CHROMA_SPATIAL); set => Set(Native.LMB_ADJUST_DENOISE_CHROMA_SPATIAL, value); }
    public double DenoiseChromaTemporal { get => Get(Native.LMB_ADJUST_DENOISE_CHROMA_TEMPORAL); set => Set(Native.LMB_ADJUST_DENOISE_CHROMA_TEMPORAL, value); }
    public double AntiFlicker { get => Get(Native.LMB_ADJUST_ANTI_FLICKER); set => Set(Native.LMB_ADJUST_ANTI_FLICKER, value); }
    public double Deblur { get => Get(Native.LMB_ADJUST_DEBLUR); set => Set(Native.LMB_ADJUST_DEBLUR, value); }
    public double DeblurRadius { get => Get(Native.LMB_ADJUST_DEBLUR_RADIUS); set => Set(Native.LMB_ADJUST_DEBLUR_RADIUS, value); }
    public double MotionDeblur { get => Get(Native.LMB_ADJUST_MOTION_DEBLUR); set => Set(Native.LMB_ADJUST_MOTION_DEBLUR, value); }
    public double MotionDeblurShutter { get => Get(Native.LMB_ADJUST_MOTION_DEBLUR_SHUTTER); set => Set(Native.LMB_ADJUST_MOTION_DEBLUR_SHUTTER, value); }
    public double Deblock { get => Get(Native.LMB_ADJUST_DEBLOCK); set => Set(Native.LMB_ADJUST_DEBLOCK, value); }
    public double Dering { get => Get(Native.LMB_ADJUST_DERING); set => Set(Native.LMB_ADJUST_DERING, value); }
    public double Deband { get => Get(Native.LMB_ADJUST_DEBAND); set => Set(Native.LMB_ADJUST_DEBAND, value); }
    public bool RepairBlocks { get => Get(Native.LMB_ADJUST_REPAIR_BLOCKS) != 0; set => Set(Native.LMB_ADJUST_REPAIR_BLOCKS, value ? 1 : 0); }
    public double Shadows { get => Get(Native.LMB_ADJUST_SHADOWS); set => Set(Native.LMB_ADJUST_SHADOWS, value); }
    public double Highlights { get => Get(Native.LMB_ADJUST_HIGHLIGHTS); set => Set(Native.LMB_ADJUST_HIGHLIGHTS, value); }
    public double ShadowRadius { get => Get(Native.LMB_ADJUST_SHADOW_RADIUS); set => Set(Native.LMB_ADJUST_SHADOW_RADIUS, value); }
    public void Reset() => Native.lmb_layer_reset_adjustments(layer.H);
    /// <summary>Enabled and not the identity.</summary>
    public bool IsActive => Native.lmb_layer_adjustments_active(layer.H) != 0;
}

/// <summary>layer.Transform (lmb/transform.h): position, scale, free rotation, mirroring on the document.</summary>
public sealed unsafe class LayerTransform
{
    private readonly Layer layer;
    internal LayerTransform(Layer layer) => this.layer = layer;
    private double Get(int p) => Native.lmb_layer_get_transform(layer.H, p);
    private void Set(int p, double v) => Native.lmb_layer_set_transform(layer.H, p, v);
    public double X { get => Get(Native.LMB_TRANSFORM_X); set => Set(Native.LMB_TRANSFORM_X, value); }
    public double Y { get => Get(Native.LMB_TRANSFORM_Y); set => Set(Native.LMB_TRANSFORM_Y, value); }
    public double ScaleX { get => Get(Native.LMB_TRANSFORM_SCALE_X); set => Set(Native.LMB_TRANSFORM_SCALE_X, value); }
    public double ScaleY { get => Get(Native.LMB_TRANSFORM_SCALE_Y); set => Set(Native.LMB_TRANSFORM_SCALE_Y, value); }
    /// <summary>Degrees clockwise around the layer's center.</summary>
    public double Angle { get => Get(Native.LMB_TRANSFORM_ANGLE); set => Set(Native.LMB_TRANSFORM_ANGLE, value); }
    public bool FlipHorizontal { get => Get(Native.LMB_TRANSFORM_FLIP_HORIZONTAL) != 0; set => Set(Native.LMB_TRANSFORM_FLIP_HORIZONTAL, value ? 1 : 0); }
    public bool FlipVertical { get => Get(Native.LMB_TRANSFORM_FLIP_VERTICAL) != 0; set => Set(Native.LMB_TRANSFORM_FLIP_VERTICAL, value ? 1 : 0); }
    public void Reset() => Native.lmb_layer_reset_transform(layer.H);
    public bool IsIdentity => X == 0 && Y == 0 && ScaleX == 1 && ScaleY == 1 && Angle == 0 && !FlipHorizontal && !FlipVertical;
    public PointF MapToDocument(PointF p) { double x = p.X, y = p.Y; Native.lmb_layer_map_transform(layer.H, 1, &x, &y); return new PointF(x, y); }
    public PointF MapFromDocument(PointF p) { double x = p.X, y = p.Y; Native.lmb_layer_map_transform(layer.H, 0, &x, &y); return new PointF(x, y); }
    public RectF Bounds { get { double x, y, w, h; Native.lmb_layer_transform_bounds(layer.H, &x, &y, &w, &h); return new RectF(x, y, w, h); } }
}

/// <summary>A vector outline (masks, overlays, painters) in the C API's path encoding.</summary>
public sealed class VectorPath
{
    internal List<int> Commands { get; } = new();
    internal List<double> Coordinates { get; } = new();
    public VectorPath MoveTo(double x, double y) { Commands.Add(Native.LMB_PATH_MOVE); Coordinates.AddRange(new[] { x, y }); return this; }
    public VectorPath LineTo(double x, double y) { Commands.Add(Native.LMB_PATH_LINE); Coordinates.AddRange(new[] { x, y }); return this; }
    public VectorPath QuadTo(double cx, double cy, double x, double y) { Commands.Add(Native.LMB_PATH_QUAD); Coordinates.AddRange(new[] { cx, cy, x, y }); return this; }
    public VectorPath CubicTo(double c1x, double c1y, double c2x, double c2y, double x, double y)
    { Commands.Add(Native.LMB_PATH_CUBIC); Coordinates.AddRange(new[] { c1x, c1y, c2x, c2y, x, y }); return this; }
    public VectorPath Close() { Commands.Add(Native.LMB_PATH_CLOSE); return this; }
    public VectorPath AddRect(double x, double y, double w, double h) => MoveTo(x, y).LineTo(x + w, y).LineTo(x + w, y + h).LineTo(x, y + h).Close();
    public VectorPath AddPolygon(IEnumerable<PointF> points)
    {
        bool first = true;
        foreach (PointF p in points)
        {
            if (first) MoveTo(p.X, p.Y); else LineTo(p.X, p.Y);
            first = false;
        }
        return first ? this : Close();
    }
    public VectorPath AddEllipse(double cx, double cy, double rx, double ry)
    {
        const double k = 0.5522847498307936; // cubic Bezier circle
        MoveTo(cx + rx, cy);
        CubicTo(cx + rx, cy + k * ry, cx + k * rx, cy + ry, cx, cy + ry);
        CubicTo(cx - k * rx, cy + ry, cx - rx, cy + k * ry, cx - rx, cy);
        CubicTo(cx - rx, cy - k * ry, cx - k * rx, cy - ry, cx, cy - ry);
        CubicTo(cx + k * rx, cy - ry, cx + rx, cy - k * ry, cx + rx, cy);
        return Close();
    }
    public bool IsEmpty => Commands.Count == 0;

    /// <summary>The flat encoding of overlays and painters: command, then its coordinates.</summary>
    internal double[] Flat()
    {
        var flat = new List<double>();
        int c = 0;
        foreach (int cmd in Commands)
        {
            flat.Add(cmd);
            int n = cmd switch { 0 or 1 => 2, 2 => 4, 3 => 6, _ => 0 };
            for (int i = 0; i < n; ++i)
                flat.Add(Coordinates[c++]);
        }
        return flat.ToArray();
    }
}
