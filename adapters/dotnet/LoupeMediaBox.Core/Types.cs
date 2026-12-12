// Value types and enums of the .NET binding, and the event argument classes.

using System;
using System.Text;
using Lmb.Interop;

namespace Lmb;

/// <summary>Straight (non-premultiplied) 8-bit RGBA color.</summary>
public readonly record struct Color(byte R, byte G, byte B, byte A = 255)
{
    public static Color FromRgb(byte r, byte g, byte b) => new(r, g, b, 255);
    public static Color FromArgb(uint argb) => new((byte)(argb >> 16), (byte)(argb >> 8), (byte)argb, (byte)(argb >> 24));
    public uint ToArgb() => (uint)A << 24 | (uint)R << 16 | (uint)G << 8 | B;
}

public readonly record struct PointF(double X, double Y);
public readonly record struct RectF(double X, double Y, double Width, double Height)
{
    public bool IsEmpty => Width <= 0 || Height <= 0;
}
public readonly record struct SizeI(int Width, int Height)
{
    public bool IsEmpty => Width <= 0 || Height <= 0;
}
public readonly record struct RectI(int X, int Y, int Width, int Height);

[Flags]
public enum Modifiers { None = 0, Shift = 1, Ctrl = 2, Alt = 4, AltGr = 8 }
public enum MouseButton { None = 0, Left, Right, Middle, X1, X2 }
public enum CursorShape { Arrow = 0, OpenHand, ClosedHand, ZoomIn, Crosshair, Hidden }
public enum FocusReason { Other = 0, Tab, Backtab, Mouse }
public enum PanAxis { Both = 0, HorizontalOnly, VerticalOnly }
public enum Interpolation { Auto = 0, Nearest, Bilinear }
public enum TransparencyBackground { Checkerboard = 0, SolidColor }
public enum HardwareDecoding { Off = 0, Auto, Cuda, Vaapi, Vdpau, D3d11va, Dxva2 }
public enum DoubleClickAction { None = 0, Fit, Fullscreen }
public enum BlendMode
{
    Normal, Multiply, Screen, Overlay, Darken, Lighten, ColorDodge, ColorBurn, HardLight, SoftLight, Difference, Exclusion,
    Hue, Saturation, Color, Luminosity, LinearDodge, LinearBurn, Subtract, Divide,
}
public enum BlendScope { Global = 0, WithinGroup, BelowOnly }
public enum Rotation { None = 0, Rotate90, Rotate180, Rotate270 }
public enum FillRule { NonZero = 0, EvenOdd }
public enum MarkerStyle { Crosshair = 0, Cross, Circle, Dot }
public enum MarkerColorMode { Single = 0, Sequence }
public enum MinimapCorner { TopLeft = 0, TopRight, BottomLeft, BottomRight }
public enum DockSide { Left = 0, Top, Right, Bottom }
public enum DockMode { AutoReveal = 0, Pinned, Hidden }
public enum DockRole { Tools = 0, ControlPanel }
public enum OverlaySpace { Image = 0, Widget }
public enum OverlayAlign { Left = 0, Center, Right }
public enum SyncMode { Relative = 0, Absolute }

/// <summary>lmb::Key: letters and digits as their ASCII codes, the others from 256 on.</summary>
public enum Key
{
    Unknown = 0,
    A = 'A', B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0 = '0', Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
    Space = ' ', Plus = '+', Comma = ',', Minus = '-', Period = '.',
    Escape = 256, Tab, Backspace, Enter, Insert, Delete, Pause, Home, End, Left, Up, Right, Down, PageUp, PageDown, Alt,
    F1 = 300, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    MediaPlayPause = 400, MediaStop, MediaNext, MediaPrevious, VolumeUp, VolumeDown, VolumeMute,
}

public enum HotkeyAction
{
    ZoomIn, ZoomOut, ZoomOriginal, ZoomFit, ZoomFill, PanUp, PanDown, PanLeft, PanRight,
    PlayPause, NextFrame, PrevFrame, SeekForward, SeekBackward, GoToBeginning, GoToEnd, VolumeUp, VolumeDown, Mute,
    ShowMinimap, HideMinimap, ToggleMinimap, ToggleFullscreen, ExitFullscreen, ToggleDocks,
    MarkTimeRangeStart, MarkTimeRangeEnd, PrevTimeRange, NextTimeRange, RemoveTimeRange, ToggleSelectedTimeRangeOnly,
}

/// <summary>A key with modifiers (hotkeys).</summary>
public readonly record struct KeyCombo(Key Key, Modifiers Modifiers = Modifiers.None);

/// <summary>Pixels: premultiplied BGRA, rows of Width * 4 bytes (= WPF Pbgra32, Win32 32-bit DIB).</summary>
public sealed class Image
{
    public int Width { get; }
    public int Height { get; }
    public byte[] Data { get; }
    public int Stride => Width * 4;
    public Image(int width, int height, byte[]? data = null)
    {
        Width = width;
        Height = height;
        Data = data ?? new byte[width * height * 4];
        if (Data.Length < width * height * 4)
            throw new ArgumentException("too little pixel data", nameof(data));
    }
    /// <summary>Decodes an image file (the first frame) through the library's loaders; null on failure.</summary>
    public static unsafe Image? Load(string path)
    {
        var err = stackalloc byte[256];
        IntPtr h = Native.lmb_image_load(path, err, 256);
        if (h == IntPtr.Zero)
            return null;
        try
        {
            int w = Native.lmb_image_width(h), ht = Native.lmb_image_height(h);
            var data = new byte[w * ht * 4];
            new ReadOnlySpan<byte>(Native.lmb_image_data(h), data.Length).CopyTo(data);
            return new Image(w, ht, data);
        }
        finally
        {
            Native.lmb_image_free(h);
        }
    }
    /// <summary>Limits for decoding files (process-wide). Lower them for files from untrusted sources.</summary>
    public static unsafe DecodeLimits DecodeLimits
    {
        get
        {
            long px, total;
            Native.lmb_get_decode_limits(&px, &total);
            return new DecodeLimits(px, total);
        }
        set => Native.lmb_set_decode_limits(value.MaxPixels, value.MaxTotalPixels);
    }
    /// <summary>The straight color of a pixel.</summary>
    public Color PixelColor(int x, int y)
    {
        int i = (y * Width + x) * 4;
        byte a = Data[i + 3];
        if (a == 0)
            return new Color(0, 0, 0, 0);
        byte Un(byte c) => (byte)Math.Min(255, (c * 255 + a / 2) / a);
        return new Color(Un(Data[i + 2]), Un(Data[i + 1]), Un(Data[i]), a);
    }
}

internal static unsafe class Strings
{
    /// <summary>Calls a C string getter twice: once for the length, once for the data.</summary>
    public static string Read(Func<IntPtr, int, int> getter)
    {
        int n = getter(IntPtr.Zero, 0);
        if (n <= 0)
            return "";
        byte[] buf = new byte[n + 1];
        fixed (byte* p = buf)
            getter((IntPtr)p, n + 1);
        return Encoding.UTF8.GetString(buf, 0, n);
    }

    public static string FromPointer(IntPtr p) => p == IntPtr.Zero ? "" : System.Runtime.InteropServices.Marshal.PtrToStringUTF8(p) ?? "";

    public static string Error(Span<byte> buf)
    {
        int n = buf.IndexOf((byte)0);
        return Encoding.UTF8.GetString(n < 0 ? buf : buf[..n]);
    }
}

/// <summary>An action that can be canceled (the Before* events).</summary>
public class CancelableEventArgs : EventArgs
{
    public bool Cancel { get; set; }
}

/// <summary>The steps of a paused frame's enhanced still (StillEnhanceEventArgs.Steps bits).</summary>
public enum EnhanceStep
{
    Merge, RepairBlocks, Deblur, MotionDeblur, Deblock, Dering, Deband, DenoiseSpatial, DenoiseTemporal, AntiFlicker,
    ShadowsHighlights, Sharpen, Grain, Tone
}

/// <summary>BeforeStillEnhance (Cancel = all steps: the host makes the still) / StillEnhance: the
/// enhanced still for the host's own models. Pictures are valid during the event only; later
/// answers go to ControlPanel.ProvideStill(Id, image).</summary>
public sealed unsafe class StillEnhanceEventArgs : CancelableEventArgs
{
    private readonly LoupeMediaBox box;
    private readonly bool after;
    internal StillEnhanceEventArgs(LoupeMediaBox box, Layer layer, int steps, bool after)
    {
        this.box = box;
        this.after = after;
        Layer = layer;
        Steps = steps;
        ulong id;
        double t;
        int x, y, w, h;
        Native.lmb_still_event_info(box.H, &id, &t, &x, &y, &w, &h);
        Id = id;
        Time = t;
        VisibleRegion = (x, y, w, h);
    }
    public ulong Id { get; }
    public Layer Layer { get; }
    public double Time { get; }
    /// <summary>The part of the frame the view shows (frame pixels).</summary>
    public (int X, int Y, int Width, int Height) VisibleRegion { get; }
    /// <summary>EnhanceStep bits: before, the ones that would run (clear some to leave them out); after, the ones that ran.</summary>
    public int Steps { get; set; }
    public bool Runs(EnhanceStep s) => (Steps & (1 << (int)s)) != 0;
    public void CancelStep(EnhanceStep s) => Steps &= ~(1 << (int)s);
    public void CancelAll()
    {
        Steps = 0;
        Cancel = true;
    }
    /// <summary>The shown frame as decoded (full resolution, before the layer's adjustments).</summary>
    public Image? Source => Layer.Image;
    /// <summary>StillEnhance: the built-in still.</summary>
    public Image? Result
    {
        get
        {
            if (!after)
                return null;
            int w, h;
            Native.lmb_layer_get_image_size(Layer.H, &w, &h);
            var img = new Image(w, h);
            fixed (byte* p = img.Data)
                return Native.lmb_still_event_copy_result(box.H, p, w, h, img.Stride) == 0 ? img : null;
        }
    }
    /// <summary>StillEnhance: replaces the built-in still (same size).</summary>
    public bool SetResult(Image image)
    {
        fixed (byte* p = image.Data)
            return Native.lmb_still_event_set_result(box.H, p, image.Width, image.Height, image.Stride) == 0;
    }
}

public sealed class ValueEventArgs<T> : EventArgs
{
    public ValueEventArgs(T value) => Value = value;
    public T Value { get; }
}

public sealed class CancelableValueEventArgs<T> : CancelableEventArgs
{
    public CancelableValueEventArgs(T value) => Value = value;
    public T Value { get; }
}

/// <summary>Library information.</summary>
public static class Library
{
    public static string Version => Strings.FromPointer(Native.lmb_version());
    public static int CApiVersion => Native.lmb_c_api_version();
    public const int ExpectedCApiVersion = 2;
    /// <summary>The FFmpeg in use, "" when none was found.</summary>
    public static unsafe string FfmpegVersion => Strings.Read((p, n) => Native.lmb_ffmpeg_version((byte*)p, n));
}

/// <summary>Limits for decoding files: pixels of one picture (frame, layer, page) and of one
/// file's layers or animation frames together. Clamped: 1 &lt;= MaxPixels &lt;= 2^28,
/// MaxTotalPixels &gt;= MaxPixels.</summary>
public readonly record struct DecodeLimits(long MaxPixels = 1L << 28, long MaxTotalPixels = 1L << 32);
