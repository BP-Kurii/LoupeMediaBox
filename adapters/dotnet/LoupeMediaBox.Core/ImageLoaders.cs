// Image loaders written in .NET: a host's own formats, registered with the core.

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Lmb.Interop;

namespace Lmb;

/// <summary>A decoder for a still image format (the C++ IImageLoader), registered with
/// <see cref="ImageLoaders.Register"/>. The registry asks the host's loaders before the
/// built-in ones; it may call them from the library's worker threads.</summary>
public abstract class ImageLoader
{
    /// <summary>Unique ("AVIF"); the same name replaces a loader (also a built-in one).</summary>
    public abstract string Name { get; }
    /// <summary>".avif", ...: files with them count as images even when CanLoad can't tell.</summary>
    public virtual IReadOnlyList<string> Extensions => Array.Empty<string>();
    /// <summary>Recognizes the format from the start of the data (at least the first 64 KB of a file).</summary>
    public abstract bool CanLoad(ReadOnlySpan<byte> data);
    /// <summary>Decodes all of it: premultiplied BGRA (<see cref="Image"/>). Throw to report an error.</summary>
    public abstract Image Load(ReadOnlySpan<byte> data);
    /// <summary>Animated formats: the frames (composed, all of the same size) with their durations;
    /// null (the default): <see cref="Load"/> gives a still image.</summary>
    public virtual IReadOnlyList<ImageFrame>? LoadFrames(ReadOnlySpan<byte> data) => null;
    /// <summary>Documents with pages: how many (Layer.LoadPage, Layer.PageCount); the default 1.</summary>
    public virtual int PageCount(ReadOnlySpan<byte> data) => 1;
    /// <summary>One page (0-based); the default: <see cref="Load"/> for page 0.</summary>
    public virtual Image LoadPage(ReadOnlySpan<byte> data, int page) =>
        page == 0 ? Load(data) : throw new ArgumentOutOfRangeException(nameof(page), $"{Name}: there is no page {page + 1}");
}

/// <summary>One frame of an animation from <see cref="ImageLoader.LoadFrames"/>.</summary>
public readonly record struct ImageFrame(Image Image, int DurationMs);

/// <summary>The process-wide image loader registry.</summary>
public static unsafe class ImageLoaders
{
    private sealed record Entry(ImageLoader Loader, Native.ImageLoaderProbe Probe, Native.ImageLoaderLoad LoadFn,
                                Native.ImageLoaderPageCount CountFn, Native.ImageLoaderLoadPage PageFn);
    private static readonly Dictionary<string, Entry> registered = new(); // keeps the delegates alive

    public static void Register(ImageLoader loader)
    {
        ArgumentNullException.ThrowIfNull(loader);
        string name = loader.Name;
        if (string.IsNullOrEmpty(name))
            throw new ArgumentException("an image loader needs a name", nameof(loader));
        Native.ImageLoaderProbe probe = (_, data, size) =>
        {
            try { return loader.CanLoad(new ReadOnlySpan<byte>(data, checked((int)size))) ? 1 : 0; }
            catch (Exception) { return 0; }
        };
        Native.ImageLoaderLoad load = (_, data, size, sink) =>
        {
            try
            {
                var span = new ReadOnlySpan<byte>(data, checked((int)size));
                if (loader.LoadFrames(span) is { Count: > 0 } frames)
                {
                    foreach (ImageFrame f in frames)
                        fixed (byte* fp = f.Image.Data)
                            if (Native.lmb_image_sink_add_frame(sink, fp, f.Image.Width, f.Image.Height, f.Image.Stride,
                                                                Native.LMB_PIXELS_BGRA_PREMULTIPLIED, f.DurationMs) == 0)
                                throw new InvalidOperationException($"{name}: bad frame");
                    return 1;
                }
                Image img = loader.Load(span);
                fixed (byte* p = img.Data)
                    return Native.lmb_image_sink_set_pixels(sink, p, img.Width, img.Height, img.Stride, Native.LMB_PIXELS_BGRA_PREMULTIPLIED);
            }
            catch (Exception e) // (nothing may unwind into C)
            {
                Native.lmb_image_sink_set_error(sink, e.Message);
                return 0;
            }
        };
        Native.ImageLoaderPageCount count = (_, data, size) =>
        {
            try { return Math.Max(0, loader.PageCount(new ReadOnlySpan<byte>(data, checked((int)size)))); }
            catch (Exception) { return 0; }
        };
        Native.ImageLoaderLoadPage loadPage = (_, data, size, page, sink) =>
        {
            try
            {
                Image img = loader.LoadPage(new ReadOnlySpan<byte>(data, checked((int)size)), page);
                fixed (byte* p = img.Data)
                    return Native.lmb_image_sink_set_pixels(sink, p, img.Width, img.Height, img.Stride, Native.LMB_PIXELS_BGRA_PREMULTIPLIED);
            }
            catch (Exception e)
            {
                Native.lmb_image_sink_set_error(sink, e.Message);
                return 0;
            }
        };
        lock (registered)
        {
            if (Native.lmb_register_paged_image_loader(name, string.Join(";", loader.Extensions), Marshal.GetFunctionPointerForDelegate(probe),
                                                       Marshal.GetFunctionPointerForDelegate(load), Marshal.GetFunctionPointerForDelegate(count),
                                                       Marshal.GetFunctionPointerForDelegate(loadPage), IntPtr.Zero) == 0)
                throw new ArgumentException($"cannot register the image loader '{name}'", nameof(loader));
            registered[name] = new Entry(loader, probe, load, count, loadPage);
        }
    }

    /// <summary>Removes the loader with that name (also a built-in one, e.g. "EPS").</summary>
    public static bool Unregister(string name)
    {
        lock (registered)
        {
            bool ok = Native.lmb_unregister_image_loader(name) != 0;
            registered.Remove(name);
            return ok;
        }
    }

    /// <summary>The names in the order they are asked.</summary>
    public static IReadOnlyList<string> Names
    {
        get
        {
            var names = new List<string>();
            int n = Native.lmb_image_loader_count();
            for (int i = 0; i < n; ++i)
                names.Add(Strings.Read((buf, size) => Native.lmb_image_loader_name(i, (byte*)buf, size)));
            return names;
        }
    }

    /// <summary>Only the built-in loaders again.</summary>
    public static void Reset()
    {
        lock (registered)
        {
            Native.lmb_reset_image_loaders();
            registered.Clear();
        }
    }
}
