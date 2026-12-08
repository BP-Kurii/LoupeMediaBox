// Text layer settings (.NET).

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Lmb.Interop;

namespace Lmb;

public enum TextAlign { Left = 0, Center, Right }

/// <summary>A text layer's settings (lmb/text.h): layer.SetText(new TextSettings { Text = "Hello", Size = 48 }).</summary>
public sealed record TextSettings
{
    public string Text { get; init; } = "";                 // '\n' starts a new line
    public string FontFamily { get; init; } = "sans-serif"; // a CSS family list ("Noto Serif, serif")
    public double Size { get; init; } = 32;                 // font size in image pixels
    public int Weight { get; init; } = 400;                 // 100..900 (700 = bold)
    public bool Italic { get; init; }
    public bool Underline { get; init; }
    public Color Color { get; init; } = Color.FromRgb(0, 0, 0);
    public TextAlign Align { get; init; } = TextAlign.Left;
    public double LineHeight { get; init; } = 1.25;         // line distance in multiples of Size
    public double LetterSpacing { get; init; }              // extra pixels after each character
    public double BoxWidth { get; init; }                   // > 0: lines wrap at this width; 0: only at '\n'
    public Color StrokeColor { get; init; } = Color.FromRgb(0, 0, 0);
    public double StrokeWidth { get; init; }                // an outline around the letters (0: none)
}

public sealed class EditKeyEventArgs : EventArgs
{
    public EditKeyEventArgs(Key key, Modifiers modifiers, bool autoRepeat) => (Key, Modifiers, AutoRepeat) = (key, modifiers, autoRepeat);
    public Key Key { get; }
    public Modifiers Modifiers { get; }
    public bool AutoRepeat { get; }
}

public static unsafe class Fonts
{
    /// <summary>The font families installed on this system (sorted), for a font chooser.</summary>
    public static IReadOnlyList<string> Families
    {
        get
        {
            string all = Strings.Read((p, n) => Native.lmb_font_families((byte*)p, n));
            return all.Length == 0 ? Array.Empty<string>() : all.Split('\n');
        }
    }
}

[StructLayout(LayoutKind.Sequential)]
internal struct NativeStylePattern // lmb_style_pattern
{
    public IntPtr Data;
    public int Width, Height, Stride;
}

[StructLayout(LayoutKind.Sequential)]
internal struct NativeTextSettings // lmb_text_settings
{
    public IntPtr Text, FontFamily;
    public double Size;
    public int Weight, Italic, Underline;
    public uint Color;
    public int Align;
    public double LineHeight, LetterSpacing, BoxWidth;
    public uint StrokeColor;
    public double StrokeWidth;
}

/// <summary>C# strings count UTF-16 units, the library code points: the text API converts.</summary>
internal static class TextIndex
{
    public static int ToCodePoints(string s, int utf16)
    {
        utf16 = Math.Clamp(utf16, 0, s.Length);
        int cp = 0;
        for (int i = 0; i < utf16; ++i, ++cp)
            if (char.IsHighSurrogate(s[i]) && i + 1 < s.Length && char.IsLowSurrogate(s[i + 1]))
                ++i;
        return cp;
    }

    public static int ToUtf16(string s, int codePoints)
    {
        int i = 0;
        for (int cp = 0; cp < codePoints && i < s.Length; ++cp)
            i += char.IsHighSurrogate(s[i]) && i + 1 < s.Length && char.IsLowSurrogate(s[i + 1]) ? 2 : 1;
        return i;
    }
}
