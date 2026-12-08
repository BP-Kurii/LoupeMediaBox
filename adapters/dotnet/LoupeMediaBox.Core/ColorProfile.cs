// Color profiles (.NET).

using System;
using Lmb.Interop;

namespace Lmb;

public enum ColorModel { Unknown, Rgb, Gray, Cmyk, Lab, Xyz }

/// <summary>zoom.DownscaleFilter: Mipmap (the level above, bilinear; default), Trilinear (two levels
/// blended: no jump while zooming), Lanczos (Lanczos-3, the sharpest).</summary>
public enum DownscaleFilter { Mipmap, Trilinear, Lanczos }

/// <summary>zoom.PanLimit: None (anywhere), Visible (PanLimitMargin pixels stay in view),
/// Contain (a larger image covers the view, a smaller one stays inside), Center (a smaller one centered).</summary>
public enum PanLimit { None, Visible, Contain, Center }

/// <summary>An ICC color profile, held as its ICC data.</summary>
public sealed unsafe class ColorProfile : IEquatable<ColorProfile>
{
    private readonly byte[] icc;

    /// <summary>Throws <see cref="ArgumentException"/> for data that isn't a usable profile.</summary>
    public ColorProfile(byte[] iccData)
    {
        icc = (byte[])iccData.Clone();
        int model, output;
        byte* err = stackalloc byte[256];
        fixed (byte* p = icc)
            if (Native.lmb_color_profile_info(p, (nuint)icc.Length, &model, &output, err, 256) == 0)
                throw new ArgumentException(Strings.FromPointer((IntPtr)err) is { Length: > 0 } m ? m : "not an ICC profile", nameof(iccData));
        ColorModel = (ColorModel)model;
        CanBeOutput = output != 0;
    }

    public static ColorProfile Load(string path) => new(System.IO.File.ReadAllBytes(path));

    /// <summary>"sRGB", "Display P3", "Adobe RGB", "ProPhoto RGB", "Rec. 2020", "Linear sRGB".</summary>
    public static ColorProfile Builtin(string name)
    {
        int n = Native.lmb_color_profile_builtin(name, null, 0);
        if (n <= 0)
            throw new ArgumentException($"unknown built-in profile '{name}'", nameof(name));
        var buf = new byte[n];
        fixed (byte* p = buf)
            Native.lmb_color_profile_builtin(name, p, n);
        return new ColorProfile(buf);
    }

    public static ColorProfile Srgb => Builtin("sRGB");
    public static ColorProfile DisplayP3 => Builtin("Display P3");
    public static ColorProfile AdobeRgb => Builtin("Adobe RGB");
    public static ColorProfile ProPhotoRgb => Builtin("ProPhoto RGB");
    public static ColorProfile Rec2020 => Builtin("Rec. 2020");
    public static ColorProfile LinearSrgb => Builtin("Linear sRGB");

    public byte[] IccData => (byte[])icc.Clone();
    public ColorModel ColorModel { get; }
    /// <summary>Usable as a document or display profile (matrix/TRC RGB).</summary>
    public bool CanBeOutput { get; }

    public string Description
    {
        get
        {
            fixed (byte* p = icc)
            {
                byte* data = p;
                int len = icc.Length;
                return Strings.Read((buf, size) => Native.lmb_color_profile_description(data, (nuint)len, (byte*)buf, size));
            }
        }
    }

    public bool Equals(ColorProfile? other) => other != null && icc.AsSpan().SequenceEqual(other.icc);
    public override bool Equals(object? obj) => Equals(obj as ColorProfile);
    public override int GetHashCode() => icc.Length ^ (icc.Length > 100 ? icc[99] << 8 : 0);
    public override string ToString() => $"ColorProfile({Description})";

    // ---- helpers for the bindings ----
    internal static ColorProfile? FromGetter(Func<IntPtr, int, int> getter)
    {
        int n = getter(IntPtr.Zero, 0);
        if (n <= 0)
            return null;
        var buf = new byte[n];
        fixed (byte* p = buf)
            getter((IntPtr)p, n);
        return new ColorProfile(buf);
    }

    internal static int Set(ColorProfile? profile, Func<IntPtr, nuint, int> setter)
    {
        if (profile == null)
            return setter(IntPtr.Zero, 0);
        fixed (byte* p = profile.icc)
            return setter((IntPtr)p, (nuint)profile.icc.Length);
    }

    /// <summary>Converts premultiplied BGRA pixels in place between two profiles (null: sRGB).</summary>
    public static void ConvertColors(Span<byte> bgra, int width, int height, int stride, ColorProfile? source, ColorProfile? destination)
    {
        if (bgra.Length < stride * height)
            throw new ArgumentException("too few pixels", nameof(bgra));
        byte[] s = source?.icc ?? Array.Empty<byte>(), d = destination?.icc ?? Array.Empty<byte>();
        fixed (byte* px = bgra)
        fixed (byte* sp = s)
        fixed (byte* dp = d)
            if (Native.lmb_convert_colors(px, width, height, stride, s.Length > 0 ? sp : null, (nuint)s.Length, d.Length > 0 ? dp : null, (nuint)d.Length) == 0)
                throw new ArgumentException("ConvertColors: bad buffer or profile");
    }
}
