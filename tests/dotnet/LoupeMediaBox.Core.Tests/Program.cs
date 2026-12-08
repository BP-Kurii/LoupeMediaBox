// Tests of the .NET binding. Run: dotnet run -- [name filter...]
// LMB_CORE_LIBRARY may point at the native library (CTest sets it).
using System.Reflection;
using Lmb;

namespace Lmb.Tests;

[AttributeUsage(AttributeTargets.Method)]
sealed class TestAttribute : Attribute
{
    public TestAttribute(string name) => Name = name;
    public string Name { get; }
}

sealed class CheckFailed : Exception
{
    public CheckFailed(string m) : base(m) { }
}

static partial class T
{
    static int failedChecks;
    // tests/data, found from the test's directory upwards
    public static string TestData
    {
        get
        {
            for (var d = new DirectoryInfo(AppContext.BaseDirectory); d != null; d = d.Parent)
            {
                var c = Path.Combine(d.FullName, "tests", "data");
                if (Directory.Exists(c))
                    return c;
            }
            return Path.Combine("tests", "data");
        }
    }
    public static void Check(bool ok, string what = "", [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
    {
        if (ok)
            return;
        ++failedChecks;
        Console.WriteLine($"    FAILED line {line}: {what}");
    }
    public static void Equal<TV>(TV expected, TV actual, [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
    {
        if (EqualityComparer<TV>.Default.Equals(expected, actual))
            return;
        ++failedChecks;
        Console.WriteLine($"    FAILED line {line}: expected {expected}, got {actual}");
    }
    public static void Require(bool ok, string what = "", [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
    {
        if (!ok)
            throw new CheckFailed($"REQUIRE line {line}: {what}");
    }

    static int Main(string[] args)
    {
        Environment.SetEnvironmentVariable("LMB_AUDIO", "none"); // (no sound in tests)
        Environment.SetEnvironmentVariable("LMB_HWDEC", "off");  // (never the GPU)
        var tests = typeof(T).GetMethods(BindingFlags.Static | BindingFlags.NonPublic | BindingFlags.Public)
            .Select(m => (m, a: m.GetCustomAttribute<TestAttribute>()))
            .Where(t => t.a != null && (args.Length == 0 || args.Any(f => t.a!.Name.Contains(f))))
            .ToList();
        int failedTests = 0;
        foreach (var (m, a) in tests)
        {
            int before = failedChecks;
            try
            {
                m.Invoke(null, null);
            }
            catch (TargetInvocationException e)
            {
                ++failedChecks;
                Console.WriteLine($"    {e.InnerException?.GetType().Name}: {e.InnerException?.Message}\n{e.InnerException?.StackTrace}");
            }
            bool ok = failedChecks == before;
            failedTests += ok ? 0 : 1;
            Console.WriteLine($"[{(ok ? " OK " : "FAIL")}] {a!.Name}");
        }
        Console.WriteLine($"\n{tests.Count} test(s), {failedTests} failed, {failedChecks} failed check(s)");
        return failedTests == 0 && tests.Count > 0 ? 0 : 1;
    }

    // ---- helpers ----
    public static string Data(params string[] parts)
    {
        for (var d = new DirectoryInfo(AppContext.BaseDirectory); d != null; d = d.Parent)
        {
            string p = Path.Combine(d.FullName, "tests", "data");
            if (Directory.Exists(p))
                return Path.Combine(new[] { p }.Concat(parts).ToArray());
        }
        throw new DirectoryNotFoundException("tests/data");
    }

    public static Image Solid(int w, int h, Color c)
    {
        var img = new Image(w, h);
        for (int i = 0; i < w * h; ++i)
        {
            img.Data[i * 4] = (byte)(c.B * c.A / 255);
            img.Data[i * 4 + 1] = (byte)(c.G * c.A / 255);
            img.Data[i * 4 + 2] = (byte)(c.R * c.A / 255);
            img.Data[i * 4 + 3] = c.A;
        }
        return img;
    }

    public static LoupeMediaBox MakeBox(int w = 200, int h = 100)
    {
        var box = new LoupeMediaBox();
        box.Zoom.FitOnLoad = false;
        box.SetViewportSize(w, h);
        return box;
    }
}
