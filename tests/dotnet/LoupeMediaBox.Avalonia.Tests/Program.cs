// Tests of the Avalonia control in a headless Avalonia session.
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Input;
using Avalonia.Input.TextInput;
using Avalonia.Threading;
using Lmb;
using Lmb.Avalonia;
using AColor = Avalonia.Media.Color;
using ADock = Avalonia.Controls.Dock;
using AButton = Avalonia.Input.MouseButton;
using AKey = Avalonia.Input.Key;
using LmbKey = Lmb.Key;

namespace Lmb.AvaloniaTests;

public class App : Application
{
    public static AppBuilder BuildAvaloniaApp() => AppBuilder.Configure<App>().UseHeadless(new AvaloniaHeadlessPlatformOptions());
}

static class Program
{
    static int failed, checks;
    static void Check(bool ok, string what, [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
    {
        ++checks;
        if (!ok)
        {
            ++failed;
            Console.WriteLine($"    FAILED line {line}: {what}");
        }
    }

    static Lmb.Image Solid(int w, int h, byte r, byte g, byte b)
    {
        var img = new Lmb.Image(w, h);
        for (int i = 0; i < w * h; ++i)
            (img.Data[i * 4], img.Data[i * 4 + 1], img.Data[i * 4 + 2], img.Data[i * 4 + 3]) = (b, g, r, 255);
        return img;
    }

    static void Pump()
    {
        Dispatcher.UIThread.RunJobs();
    }

    static (Window window, DockPanel root, Menu menu, LoupeMediaBoxControl box) MakeWindow()
    {
        var menu = new Menu();
        menu.Items.Add(new MenuItem { Header = "File" });
        var box = new LoupeMediaBoxControl();
        var root = new DockPanel();
        DockPanel.SetDock(menu, ADock.Top);
        root.Children.Add(menu);
        root.Children.Add(box);
        var window = new Window { Width = 300, Height = 200, Content = root };
        window.Show();
        Pump();
        return (window, root, menu, box);
    }

    static int Main()
    {
        Environment.SetEnvironmentVariable("LMB_AUDIO", "none");
        Environment.SetEnvironmentVariable("LMB_HWDEC", "off");
        using var session = HeadlessUnitTestSession.StartNew(typeof(App));
        session.Dispatch(() =>
        {
            Run("avalonia: the viewport follows the control, the frame is rendered", () =>
            {
                var (window, _, _, c) = MakeWindow();
                SizeI v = c.Box.ViewportSize;
                Check(v.Width == (int)c.Bounds.Width && v.Height == (int)c.Bounds.Height && v.Width > 0, $"viewport {v} vs bounds {c.Bounds}");
                c.Zoom.FitOnLoad = false;
                c.Layers.Add().SetImage(Solid(20, 10, 200, 10, 10));
                Lmb.Image? frame = c.RenderFrame();
                Check(frame != null && frame.PixelColor(5, 5) == Lmb.Color.FromRgb(200, 10, 10), "the layer in the frame");
                window.Close();
                c.Dispose();
            });
            Run("avalonia: mouse drags pan, the wheel zooms, edit events in image coordinates", () =>
            {
                var (window, _, menu, c) = MakeWindow();
                c.Zoom.FitOnLoad = false;
                c.Layers.Add().SetImage(Solid(50, 50, 1, 2, 3));
                Point origin = c.TranslatePoint(new Point(0, 0), window) ?? new Point();
                window.MouseDown(origin + new Point(50, 50), AButton.Left);
                window.MouseMove(origin + new Point(70, 60));
                window.MouseUp(origin + new Point(70, 60), AButton.Left);
                Pump();
                Check(c.Zoom.OffsetX == 20 && c.Zoom.OffsetY == 10, $"panned to {c.Zoom.OffsetX}, {c.Zoom.OffsetY}");
                double before = c.Zoom.Factor;
                window.MouseWheel(origin + new Point(50, 50), new Vector(0, 1));
                Pump();
                Check(c.Zoom.Factor > before, "the wheel zooms in");
                c.Editing.Enabled = true;
                c.Zoom.ZoomTo(10);
                c.Zoom.OffsetX = 0;
                c.Zoom.OffsetY = 0;
                var edits = new List<EditEventArgs>();
                c.Box.EditPress += (_, e) => edits.Add(e);
                window.MouseDown(origin + new Point(25, 35), AButton.Left);
                window.MouseUp(origin + new Point(25, 35), AButton.Left);
                Pump();
                Check(edits.Count == 1 && edits[0].X == 2 && edits[0].Y == 3, $"edit press at {(edits.Count > 0 ? edits[0].Image : default)}");
                window.Close();
                c.Dispose();
            });
            Run("avalonia: keys go to the hotkeys while focused", () =>
            {
                var (window, _, _, c) = MakeWindow();
                c.Zoom.FitOnLoad = false;
                c.Layers.Add().SetImage(Solid(50, 50, 1, 2, 3));
                c.Focus();
                Pump();
                double before = c.Zoom.Factor;
                window.KeyPress(AKey.Add, RawInputModifiers.None, PhysicalKey.NumPadAdd, "+");
                window.KeyRelease(AKey.Add, RawInputModifiers.None, PhysicalKey.NumPadAdd, "+");
                Pump();
                Check(c.Zoom.Factor > before, $"zoomed in by the + hotkey ({before} -> {c.Zoom.Factor})");
                window.Close();
                c.Dispose();
            });
            Run("avalonia: Editing.TextInput: keys to EditKey, typed text to EditText, no hotkeys", () =>
            {
                var (window, _, _, c) = MakeWindow();
                c.Zoom.FitOnLoad = false;
                c.Layers.Add().SetImage(Solid(50, 50, 1, 2, 3));
                c.Focus();
                Pump();
                var typed = "";
                var keys = new List<LmbKey>();
                c.Box.EditText += (_, e) => typed += e.Value;
                c.Box.EditKey += (_, e) => keys.Add(e.Key);
                c.Editing.TextInput = true;
                double before = c.Zoom.Factor;
                window.KeyPress(AKey.Add, RawInputModifiers.None, PhysicalKey.NumPadAdd, "+");
                window.KeyRelease(AKey.Add, RawInputModifiers.None, PhysicalKey.NumPadAdd, "+");
                window.KeyTextInput("+ä");
                window.KeyPress(AKey.Back, RawInputModifiers.None, PhysicalKey.Backspace, null);
                Pump();
                Check(c.Zoom.Factor == before, "no zoom while typing");
                Check(typed == "+ä", $"typed: {typed}");
                Check(keys.Contains(LmbKey.Backspace) && keys.Contains(LmbKey.Plus), $"keys: {string.Join(",", keys)}");
                // the input method's client: only while typing, its caret from Editing.SetTextCursor
                c.Editing.SetTextCursor(new RectF(10, 20, 0, 5));
                var ask = new TextInputMethodClientRequestedEventArgs { RoutedEvent = InputElement.TextInputMethodClientRequestedEvent };
                c.RaiseEvent(ask);
                Check(ask.Client != null, "an input method client while typing");
                RectF w = c.Editing.TextCursorInWidget!.Value;
                Rect r = ask.Client!.CursorRectangle;
                double s = window.RenderScaling;
                Check(Math.Abs(r.X - w.X / s) < 1e-9 && Math.Abs(r.Height - w.Height / s) < 1e-9 && r.Height > 0, $"caret {r} vs {w}");
                c.Editing.TextInput = false;
                var none = new TextInputMethodClientRequestedEventArgs { RoutedEvent = InputElement.TextInputMethodClientRequestedEvent };
                c.RaiseEvent(none);
                Check(none.Client == null, "no input method client while not typing");
                window.Close();
                c.Dispose();
            });
            Run("avalonia: fullscreen moves the control into its own window and back; Alt brings the host's menu", () =>
            {
                var (window, root, menu, c) = MakeWindow();
                c.Box.EnterFullscreen();
                Pump();
                Check(c.FullscreenWindow != null, "a fullscreen window");
                Check(c.Parent != root, "moved out of the host");
                c.Focus();
                Pump();
                Window fs = c.FullscreenWindow!;
                fs.KeyPress(AKey.LeftAlt, RawInputModifiers.Alt, PhysicalKey.AltLeft, null);
                fs.KeyRelease(AKey.LeftAlt, RawInputModifiers.None, PhysicalKey.AltLeft, null);
                Pump();
                Check(c.FullscreenMenu == menu, "the host's menu over the box");
                Check(menu.Parent != root, "the menu left the host for now");
                c.Box.ExitFullscreen();
                Pump();
                Check(c.FullscreenWindow == null, "the fullscreen window is gone");
                Check(c.Parent == root && menu.Parent == root, "both back in the host");
                Check(root.Children.IndexOf(menu) == 0 && root.Children.IndexOf(c) == 1, "in their old places");
                window.Close();
                c.Dispose();
            });
            Run("avalonia: dock content at its geometry (pinned left area)", () =>
            {
                var (window, _, _, c) = MakeWindow();
                c.Layers.Add().SetImage(Solid(50, 50, 1, 2, 3));
                var tools = new Border { Background = global::Avalonia.Media.Brushes.Gray };
                c.SetDockWidget(DockSide.Left, tools);
                c.Docks.Left.Size = 60;
                c.Docks.Left.Mode = DockMode.Pinned;
                c.Box.Tick();
                Pump();
                Check(tools.IsVisible && Math.Abs(tools.Bounds.Width - 60) < 0.5 && tools.Bounds.X == 0, $"tools at {tools.Bounds}");
                Check(c.Docks.FreeArea.X == 60, $"free area {c.Docks.FreeArea}");
                c.SetDockWidget(DockSide.Left, null);
                Check(!c.Docks.Left.Enabled, "no content: off");
                window.Close();
                c.Dispose();
            });
        }, CancellationToken.None).GetAwaiter().GetResult();
        Console.WriteLine($"\n{checks} check(s), {failed} failed");
        return failed == 0 ? 0 : 1;
    }

    static void Run(string name, Action test)
    {
        int before = failed;
        try
        {
            test();
        }
        catch (Exception e)
        {
            ++failed;
            Console.WriteLine($"    {e.GetType().Name}: {e.Message}");
        }
        Console.WriteLine($"[{(failed == before ? " OK " : "FAIL")}] {name}");
    }
}
