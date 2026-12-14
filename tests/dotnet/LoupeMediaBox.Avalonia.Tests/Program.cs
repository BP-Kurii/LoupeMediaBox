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

sealed class ViewModel : System.ComponentModel.INotifyPropertyChanged
{
    private double volume = 100;
    private bool showMinimap;
    public int Writes;
    public event System.ComponentModel.PropertyChangedEventHandler? PropertyChanged;
    public double Volume { get => volume; set { ++Writes; if (volume != value) { volume = value; PropertyChanged?.Invoke(this, new(nameof(Volume))); } } }
    public bool ShowMinimap { get => showMinimap; set { ++Writes; if (showMinimap != value) { showMinimap = value; PropertyChanged?.Invoke(this, new(nameof(ShowMinimap))); } } }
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
        var session = HeadlessUnitTestSession.StartNew(typeof(App));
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
            Run("avalonia: designer content: settings, layer definitions with style, sync, built when initialized", () =>
            {
                string dir = Path.Combine(Path.GetTempPath(), "lmb_avalonia_content");
                Directory.CreateDirectory(dir);
                using (var src = new LoupeMediaBox())
                {
                    src.Layers.Add().SetImage(Solid(8, 6, 200, 10, 10));
                    src.Save(Path.Combine(dir, "red.png"));
                }
                var a = new LoupeMediaBoxControl();
                var b = new LoupeMediaBoxControl();
                // as XAML does it: properties inside BeginInit/EndInit, the layers built at the end
                a.BeginInit();
                b.BeginInit();
                a.LayerBaseDirectory = dir;
                var red = new LayerDefinition { Source = "red.png", Opacity = 0.5 };
                red.Style.Stroke.Enabled = true;
                red.Style.Stroke.Size = 4;
                a.LayerDefinitions.Add(red);
                a.LayerDefinitions.Add(new LayerDefinition { Source = "gone.png" });
                a.MinimapVisible = true;
                a.MarkerSize = 11;
                a.DocumentName = "Card";
                a.SyncWith = b;
                Check(a.Layers.Count == 0, "nothing built while initializing");
                a.EndInit();
                b.EndInit();
                var panel = new StackPanel();
                panel.Children.Add(a);
                panel.Children.Add(b);
                var window = new Window { Width = 300, Height = 200, Content = panel };
                window.Show(); // (Avalonia initializes a control once it is in a window's tree)
                Pump();
                Check(a.Layers.Count == 2, $"{a.Layers.Count} layers");
                Check(a.Layers[0].Opacity == 0.5 && a.Layers[0].Size == new SizeI(8, 6), "the picture with its opacity");
                Check((bool)a.Layers[0].Style.Stroke["enabled"]! && (double)a.Layers[0].Style.Stroke["size"]! == 4, "its stroke");
                Check(a.ContentWarnings.Count == 1 && a.ContentWarnings[0].Contains("gone.png"), "a warning for the missing one");
                Check(a.Minimap.Visible && a.Markers.Size == 11 && a.Document.Name == "Card", "designer settings reach the box");
                Check(a.Box.Sync.SyncedCount == 1 && b.Box.Sync.SyncedCount == 1, $"synced ({a.Box.Sync.SyncedCount})");
                // changed later: built again
                a.LayerDefinitions.RemoveAt(1);
                Check(a.Layers.Count == 1, "built again");
                a.LayerDefinitions.Clear();
                Check(a.Layers.Count == 0, "emptied");
                a.SyncWith = null;
                Check(a.Box.Sync.SyncedCount == 0, "unsynced");
                window.Close();
                a.Dispose();
                b.Dispose();
            });
            Run("avalonia: two-way binding: the view model sets the box, changes in the box reach the view model", () =>
            {
                var (window, _, _, c) = MakeWindow();
                var vm = new ViewModel();
                c.Bind(LoupeMediaBoxControl.VolumeProperty, new global::Avalonia.Data.Binding(nameof(ViewModel.Volume)) { Source = vm, Mode = global::Avalonia.Data.BindingMode.TwoWay });
                c.Bind(LoupeMediaBoxControl.MinimapVisibleProperty, new global::Avalonia.Data.Binding(nameof(ViewModel.ShowMinimap)) { Source = vm, Mode = global::Avalonia.Data.BindingMode.TwoWay });
                Pump();
                Check(c.Box.ControlPanel.Volume == 100 && !c.Box.Minimap.Visible, "the starting values");
                vm.Volume = 30;
                vm.ShowMinimap = true;
                Pump();
                Check(c.Box.ControlPanel.Volume == 30 && c.Box.Minimap.Visible, "view model -> box");
                // changed in the box (the control panel's slider, the minimap hotkey or the API)
                c.Box.ControlPanel.Volume = 70;
                c.Box.Minimap.Visible = false;
                Pump();
                Check(vm.Volume == 70 && !vm.ShowMinimap, $"box -> view model ({vm.Volume}, {vm.ShowMinimap})");
                Check(c.Volume == 70 && c.GetValue(LoupeMediaBoxControl.VolumeProperty) == 70, "the property too");
                // the binding stays after a value from the box, and the box's limits come back
                vm.Volume = 150;
                Pump();
                Check(c.Box.ControlPanel.Volume == 100 && vm.Volume == 100, $"clamped by the box ({vm.Volume})");
                vm.Volume = 20;
                Pump();
                Check(c.Box.ControlPanel.Volume == 20, "still bound");
                int writes = vm.Writes;
                c.Box.ControlPanel.Muted = true; // (another property: no echo into Volume)
                Pump();
                Check(vm.Writes == writes, $"no extra writes ({vm.Writes - writes})");
                window.Close();
                c.Dispose();
            });
        }, CancellationToken.None).GetAwaiter().GetResult();
        // Avalonia 11.2's session sometimes throws a NullReferenceException from its own
        // Dispose (a race while its dispatcher thread stops, seen on Windows); the tests are done then.
        try
        {
            session.Dispose();
        }
        catch (NullReferenceException)
        {
        }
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
