// Finds and loads the native core library.

using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Lmb.Interop;

/// <summary>Finds the native lmb_core library: LMB_CORE_LIBRARY, the application
/// directory (and runtimes/&lt;rid&gt;/native), then a development build (build/*/bin, newest first).</summary>
internal static class NativeLoader
{
    private static IntPtr handle;

#pragma warning disable CA2255 // (a library registering its own native search path before any P/Invoke runs)
    [ModuleInitializer]
#pragma warning restore CA2255
    internal static void Register() =>
        NativeLibrary.SetDllImportResolver(typeof(NativeLoader).Assembly, Resolve);

    private static string[] FileNames() =>
        OperatingSystem.IsWindows() ? new[] { "lmb_core.dll", "liblmb_core.dll" }
        : OperatingSystem.IsMacOS() ? new[] { "liblmb_core.dylib" }
        : new[] { "liblmb_core.so" };

    private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? path)
    {
        if (name != Native.Library)
            return IntPtr.Zero;
        if (handle != IntPtr.Zero)
            return handle;
        foreach (string candidate in Candidates())
            if (File.Exists(candidate) && NativeLibrary.TryLoad(candidate, out handle))
                return handle;
        return IntPtr.Zero; // (the default search follows; DllNotFoundException if that fails too)
    }

    private static System.Collections.Generic.IEnumerable<string> Candidates()
    {
        string? env = Environment.GetEnvironmentVariable("LMB_CORE_LIBRARY");
        if (!string.IsNullOrEmpty(env))
            yield return env;
        string baseDir = AppContext.BaseDirectory;
        foreach (string f in FileNames())
        {
            yield return Path.Combine(baseDir, f);
            yield return Path.Combine(baseDir, "runtimes", RuntimeInformation.RuntimeIdentifier, "native", f);
        }
        // development: the repository's build/*/bin, newest first
        for (DirectoryInfo? d = new DirectoryInfo(baseDir); d != null; d = d.Parent)
        {
            string build = Path.Combine(d.FullName, "build");
            if (!Directory.Exists(build))
                continue;
            var libs = Directory.GetDirectories(build)
                .SelectMany(b => FileNames().Select(f => Path.Combine(b, "bin", f)))
                .Where(File.Exists)
                .Where(p => !p.Contains("asan") && !p.Contains("tsan")) // (sanitizer builds don't load into a normal process)
                .OrderByDescending(File.GetLastWriteTimeUtc);
            foreach (string lib in libs)
                yield return lib;
            yield break;
        }
    }
}
