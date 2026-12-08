// The input method's composition and candidate windows at the host's caret
// (Box.Editing.SetTextCursor), for the Windows adapters (WinForms, WPF): IMM32, which the
// text services framework IMEs follow too. Compiled into both adapters.

using System;
using System.Runtime.InteropServices;

namespace Lmb;

internal sealed class ImeWindows
{
    private (int, int, int, int) last;

    /// <summary>Tells the IME of `hwnd` the caret (client pixels of `hwnd`) when it changed.</summary>
    public void Place(IntPtr hwnd, RectF caret)
    {
        var r = ((int)Math.Floor(caret.X), (int)Math.Floor(caret.Y), (int)Math.Ceiling(caret.X + caret.Width), (int)Math.Ceiling(caret.Y + caret.Height));
        if (r == last || hwnd == IntPtr.Zero)
            return;
        last = r;
        IntPtr imc = ImmGetContext(hwnd);
        if (imc == IntPtr.Zero)
            return;
        var comp = new COMPOSITIONFORM { dwStyle = 0x0002 /* CFS_POINT */, ptCurrentPos = new POINT { x = r.Item1, y = r.Item2 } };
        ImmSetCompositionWindow(imc, ref comp);
        var cand = new CANDIDATEFORM
        {
            dwIndex = 0, dwStyle = 0x0080 /* CFS_EXCLUDE: next to the caret, never over it */,
            ptCurrentPos = new POINT { x = r.Item1, y = r.Item4 },
            rcArea = new RECT { left = r.Item1, top = r.Item2, right = r.Item3, bottom = r.Item4 },
        };
        ImmSetCandidateWindow(imc, ref cand);
        ImmReleaseContext(hwnd, imc);
    }

    /// <summary>The next Place tells the IME again (focus came back).</summary>
    public void Reset() => last = default;

    [StructLayout(LayoutKind.Sequential)] private struct POINT { public int x, y; }
    [StructLayout(LayoutKind.Sequential)] private struct RECT { public int left, top, right, bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct COMPOSITIONFORM { public uint dwStyle; public POINT ptCurrentPos; public RECT rcArea; }
    [StructLayout(LayoutKind.Sequential)] private struct CANDIDATEFORM { public uint dwIndex, dwStyle; public POINT ptCurrentPos; public RECT rcArea; }
    [DllImport("imm32.dll")] private static extern IntPtr ImmGetContext(IntPtr hwnd);
    [DllImport("imm32.dll")] private static extern bool ImmReleaseContext(IntPtr hwnd, IntPtr imc);
    [DllImport("imm32.dll")] private static extern bool ImmSetCompositionWindow(IntPtr imc, ref COMPOSITIONFORM form);
    [DllImport("imm32.dll")] private static extern bool ImmSetCandidateWindow(IntPtr imc, ref CANDIDATEFORM form);
}
