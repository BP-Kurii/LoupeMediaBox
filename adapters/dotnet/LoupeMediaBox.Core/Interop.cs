// Hand-written interop structs of the C API (the functions are generated in Native.g.cs).

using System;
using System.Runtime.InteropServices;

namespace Lmb.Interop;

public static unsafe partial class Native
{
    /// <summary>lmb_event (c_api.h): the payload of every event.</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct Event
    {
        public int type;
        public int layer_index;
        public IntPtr layer;
        public int flag;
        public int modifiers;
        public double x;
        public double y;
        public double image_x;
        public double image_y;
        public double value;
        public IntPtr message;
        public int cancel;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void EventCallback(IntPtr user, Event* e);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void DrawOverlayCallback(IntPtr user, IntPtr painter, int width, int height);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate int ImageLoaderProbe(IntPtr user, byte* data, nuint size);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate int ImageLoaderLoad(IntPtr user, byte* data, nuint size, IntPtr sink);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate int ImageLoaderPageCount(IntPtr user, byte* data, nuint size);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate int ImageLoaderLoadPage(IntPtr user, byte* data, nuint size, int page, IntPtr sink);
}
