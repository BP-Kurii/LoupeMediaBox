// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C# with Avalonia.
//
// A label map over the image (class colors with an opacity), a pixel-exact brush with the
// library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG
// (../MaskCore.cs, shared with the WPF and WinForms versions).
//
//   lmb_demo_maskpaint_avalonia [image [mask.png]]
//   lmb_demo_maskpaint_avalonia --selftest out-dir     (headless Avalonia)

using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Headless;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Themes.Fluent;
using Avalonia.Threading;
using Lmb;
using Lmb.Avalonia;
using ADock = Avalonia.Controls.Dock;
using AColor = Avalonia.Media.Color;

namespace Lmb.Demo.MaskPaint;

public sealed class App : Application
{
    public override void Initialize() => Styles.Add(new FluentTheme());

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var w = new MaskPaintWindow();
            desktop.MainWindow = w;
            var args = desktop.Args ?? Array.Empty<string>();
            if (args.Length > 0 && w.Core.OpenImage(args[0]) && args.Length > 1)
                w.Core.LoadMask(args[1]);
        }
        base.OnFrameworkInitializationCompleted();
    }
}

public sealed class MaskPaintWindow : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly MaskCore Core;
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2) };
    private readonly Dictionary<MaskTool, RadioButton> tools = new();
    private readonly ListBox classes = new();
    private readonly Slider radius = new() { Minimum = 0, Maximum = 100 };
    private bool updating;

    public MaskPaintWindow()
    {
        Title = "LoupeMediaBox Mask Paint";
        Width = 1200;
        Height = 800;
        Core = new MaskCore(View.Box, Refresh, m => status.Text = m);
        View.Box.EditHover += (_, e) => ShowPixel(e.X, e.Y);
        View.Box.EditMove += (_, e) => ShowPixel(e.X, e.Y);
        var root = new DockPanel();
        var menu = BuildMenu();
        DockPanel.SetDock(menu, ADock.Top);
        root.Children.Add(menu);
        DockPanel.SetDock(status, ADock.Bottom);
        root.Children.Add(status);
        root.Children.Add(View);
        Content = root;
        BuildPanel();
        Refresh();
    }

    private void BuildPanel()
    {
        var panel = new StackPanel { Margin = new Thickness(6), Spacing = 4, Background = Brushes.WhiteSmoke };
        foreach (var (tool, label) in MaskCore.Tools)
        {
            var r = new RadioButton { Content = label, GroupName = "tool" };
            r.IsCheckedChanged += (_, _) => { if (r.IsChecked == true && !updating) Core.SetTool(tool); };
            tools[tool] = r;
            panel.Children.Add(r);
        }
        panel.Children.Add(new TextBlock { Text = "Classes" });
        classes.ItemsSource = MaskCore.Classes.Select((c, i) =>
        {
            var row = new StackPanel { Orientation = global::Avalonia.Layout.Orientation.Horizontal, Spacing = 6 };
            row.Children.Add(new Border { Width = 14, Height = 14, Background = new SolidColorBrush(AColor.FromArgb(c.A, c.R, c.G, c.B)) });
            row.Children.Add(new TextBlock { Text = $"{i}  {c.Name}" });
            return row;
        }).ToList();
        classes.SelectionChanged += (_, _) => { if (!updating && classes.SelectedIndex >= 0) Core.ActiveClass = classes.SelectedIndex; };
        panel.Children.Add(classes);
        void Slider(string label, Slider s, double value, Action<double> apply)
        {
            var t = new TextBlock { Text = $"{label}: {value:0}" };
            s.Value = value;
            s.ValueChanged += (_, e) => { t.Text = $"{label}: {e.NewValue:0}"; apply(e.NewValue); };
            panel.Children.Add(t);
            panel.Children.Add(s);
        }
        Slider("Brush radius (px)", radius, Core.Radius, v => Core.SetRadius((int)Math.Round(v)));
        Slider("Fill tolerance", new Slider { Minimum = 0, Maximum = 255 }, Core.Tolerance, v => Core.Tolerance = (int)Math.Round(v));
        Slider("Mask opacity %", new Slider { Minimum = 0, Maximum = 100 }, 60, v => Core.SetOverlayOpacity(v / 100.0));
        var show = new CheckBox { Content = "Show the mask", IsChecked = true };
        show.IsCheckedChanged += (_, _) => Core.SetOverlayVisible(show.IsChecked == true);
        panel.Children.Add(show);
        View.SetDockWidget(DockSide.Right, panel);
        View.Box.Docks.Right.Mode = DockMode.Pinned;
        View.Box.Docks.Right.Size = 220;
    }

    private void ShowPixel(int x, int y)
    {
        int c = Core.LabelAt(x, y);
        if (c >= 0)
            status.Text = $"x {x}  y {y}   class {c} ({MaskCore.Classes[c].Name})";
    }

    private void Refresh()
    {
        if (Core == null)
            return; // (while the core is being made)
        updating = true;
        foreach (var (t, r) in tools)
            r.IsChecked = t == Core.Tool;
        classes.SelectedIndex = Core.ActiveClass;
        updating = false;
    }

    private async Task<string?> PickFile(string title)
    {
        var picked = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { Title = title });
        return picked.Count > 0 ? picked[0].TryGetLocalPath() : null;
    }

    private async Task<string?> SaveFile(string title, string suggested) =>
        (await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions { Title = title, SuggestedFileName = suggested }))?.TryGetLocalPath();

    private Menu BuildMenu()
    {
        MenuItem Item(string header, Action a, string? key = null)
        {
            var m = new MenuItem { Header = header };
            m.Click += (_, _) => a();
            if (key != null)
            {
                m.InputGesture = KeyGesture.Parse(key);
                KeyBindings.Add(new KeyBinding { Gesture = KeyGesture.Parse(key), Command = new Relay(a) });
            }
            return m;
        }
        MenuItem Sub(string header, params object[] items)
        {
            var m = new MenuItem { Header = header };
            foreach (var i in items)
                m.Items.Add(i);
            return m;
        }
        var b = View.Box;
        var grid = new MenuItem { Header = "Pixel grid", ToggleType = MenuItemToggleType.CheckBox, IsChecked = true };
        grid.Click += (_, _) => b.Editing.PixelGrid = grid.IsChecked;
        var menu = new Menu();
        menu.Items.Add(Sub("_File",
            Item("_Open image…", async () => { var f = await PickFile("Open image"); if (f != null) Core.OpenImage(f); }, "Ctrl+O"),
            Item("_Load mask…", async () => { var f = await PickFile("Load mask"); if (f != null) Core.LoadMask(f); }, "Ctrl+L"),
            Item("_Save mask…", async () => { var f = await SaveFile("Save mask", "mask.png"); if (f != null) Core.SaveMask(f); }, "Ctrl+S"),
            Item("Save the colored _overlay…", async () => { var f = await SaveFile("Save overlay", "overlay.png"); if (f != null) Core.SaveOverlay(f); }),
            new Separator(), Item("_Quit", Close)));
        var editMenu = Sub("_Edit", Item("_Undo", Core.Undo, "Ctrl+Z"), Item("_Redo", Core.Redo, "Ctrl+Y"),
            Item("Smaller brush", () => radius.Value = Math.Max(0, radius.Value - 1), "OemOpenBrackets"),
            Item("Larger brush", () => radius.Value = Math.Min(100, radius.Value + 1), "OemCloseBrackets"));
        menu.Items.Add(editMenu);
        var selectMenu = Sub("_Select");
        menu.Items.Add(selectMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu }); // (copy, paste, the selection, ...)
        menu.Items.Add(Sub("_View", Item("Fit", b.Zoom.ZoomFit, "Ctrl+D0"), Item("100 %", b.Zoom.ZoomOriginal, "Ctrl+D1"), grid));
        return menu;
    }

    private sealed class Relay : System.Windows.Input.ICommand
    {
        private readonly Action action;
        public Relay(Action a) => action = a;
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => action();
    }
}

static class Program
{
    [STAThread]
    public static int Main(string[] args)
    {
        if (args.Length == 2 && args[0] == "--selftest")
        {
            AppBuilder.Configure<App>().UseHeadless(new AvaloniaHeadlessPlatformOptions()).SetupWithoutStarting();
            var w = new MaskPaintWindow();
            w.Show();
            Dispatcher.UIThread.RunJobs();
            int rc = w.Core.SelfTest(args[1], () => Dispatcher.UIThread.RunJobs());
            w.Close();
            w.View.Dispose();
            return rc;
        }
        return AppBuilder.Configure<App>().UsePlatformDetect().StartWithClassicDesktopLifetime(args);
    }
}
