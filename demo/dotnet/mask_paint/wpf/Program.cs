// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C# with WPF (code only).
//
// A label map over the image (class colors with an opacity), a pixel-exact brush with the
// library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG
// (../MaskCore.cs, shared with the Avalonia and WinForms versions).
//
//   lmb_demo_maskpaint_wpf.exe [image [mask.png]]
//   lmb_demo_maskpaint_wpf.exe --selftest out-dir     (window off screen)

using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using Lmb;
using Lmb.Wpf;
using WColor = System.Windows.Media.Color;
using WDock = System.Windows.Controls.Dock;

namespace Lmb.Demo.MaskPaint;

sealed class MaskPaintWindow : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly MaskCore Core;
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2, 6, 2) };
    private readonly Dictionary<MaskTool, RadioButton> tools = new();
    private readonly ListBox classes = new() { Height = 170 };
    private readonly Slider radius = new() { Minimum = 0, Maximum = 100 };
    private bool updating;

    public MaskPaintWindow()
    {
        Title = "LoupeMediaBox Mask Paint";
        Width = 1200;
        Height = 800;
        Core = new MaskCore(View.Box, RefreshAll, m => status.Text = m);
        View.Box.EditHover += (_, e) => ShowPixel(e.X, e.Y);
        View.Box.EditMove += (_, e) => ShowPixel(e.X, e.Y);
        var root = new DockPanel();
        var menu = BuildMenu();
        DockPanel.SetDock(menu, WDock.Top);
        root.Children.Add(menu);
        var bar = new StatusBar();
        bar.Items.Add(status);
        DockPanel.SetDock(bar, WDock.Bottom);
        root.Children.Add(bar);
        root.Children.Add(View);
        Content = root;
        BuildPanel();
        RefreshAll();
    }

    private void BuildPanel()
    {
        var panel = new StackPanel { Margin = new Thickness(6), Background = SystemColors.ControlBrush };
        foreach (var (tool, label) in MaskCore.Tools)
        {
            var r = new RadioButton { Content = label, GroupName = "tool", Margin = new Thickness(0, 2, 0, 2) };
            r.Checked += (_, _) => { if (!updating) Core.SetTool(tool); };
            tools[tool] = r;
            panel.Children.Add(r);
        }
        panel.Children.Add(new TextBlock { Text = "Classes" });
        for (int i = 0; i < MaskCore.Classes.Length; ++i)
        {
            var c = MaskCore.Classes[i];
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new Border { Width = 14, Height = 14, Margin = new Thickness(0, 0, 6, 0), Background = new SolidColorBrush(WColor.FromArgb(c.A, c.R, c.G, c.B)) });
            row.Children.Add(new TextBlock { Text = $"{i}  {c.Name}" });
            classes.Items.Add(row);
        }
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
        show.Click += (_, _) => Core.SetOverlayVisible(show.IsChecked == true);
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

    private void RefreshAll()
    {
        if (Core == null)
            return; // (while the core is being made)
        updating = true;
        foreach (var (t, r) in tools)
            r.IsChecked = t == Core.Tool;
        classes.SelectedIndex = Core.ActiveClass;
        updating = false;
    }

    private string? PickFile(string title)
    {
        var dlg = new Microsoft.Win32.OpenFileDialog { Title = title };
        return dlg.ShowDialog(this) == true ? dlg.FileName : null;
    }

    private string? SaveFile(string title, string suggested)
    {
        var dlg = new Microsoft.Win32.SaveFileDialog { Title = title, FileName = suggested };
        return dlg.ShowDialog(this) == true ? dlg.FileName : null;
    }

    private Menu BuildMenu()
    {
        MenuItem Item(string header, Action a, string? key = null)
        {
            var m = new MenuItem { Header = header };
            m.Click += (_, _) => a();
            if (key != null)
            {
                m.InputGestureText = key;
                InputBindings.Add(new KeyBinding(new Relay(a), (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(key)!));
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
        var grid = new MenuItem { Header = "Pixel grid", IsCheckable = true, IsChecked = true };
        grid.Click += (_, _) => b.Editing.PixelGrid = grid.IsChecked;
        var menu = new Menu();
        menu.Items.Add(Sub("_File",
            Item("_Open image…", () => { var f = PickFile("Open image"); if (f != null) Core.OpenImage(f); }, "Ctrl+O"),
            Item("_Load mask…", () => { var f = PickFile("Load mask"); if (f != null) Core.LoadMask(f); }, "Ctrl+L"),
            Item("_Save mask…", () => { var f = SaveFile("Save mask", "mask.png"); if (f != null) Core.SaveMask(f); }, "Ctrl+S"),
            Item("Save the colored _overlay…", () => { var f = SaveFile("Save overlay", "overlay.png"); if (f != null) Core.SaveOverlay(f); }),
            new Separator(), Item("_Quit", Close)));
        var editMenu = Sub("_Edit", Item("_Undo", Core.Undo, "Ctrl+Z"), Item("_Redo", Core.Redo, "Ctrl+Y"),
            Item("Smaller brush", () => radius.Value = Math.Max(0, radius.Value - 1)), Item("Larger brush", () => radius.Value = Math.Min(100, radius.Value + 1)));
        menu.Items.Add(editMenu);
        var selectMenu = Sub("_Select");
        menu.Items.Add(selectMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu }); // (copy, paste, the selection, ...)
        menu.Items.Add(Sub("_View", Item("Fit", b.Zoom.ZoomFit, "Ctrl+D0"), Item("100 %", b.Zoom.ZoomOriginal, "Ctrl+D1"), grid));
        return menu;
    }

    private sealed class Relay : ICommand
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
    static int Main(string[] args)
    {
        var app = new Application();
        var w = new MaskPaintWindow();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            w.Left = -10000;
            w.Top = -10000;
            w.ShowInTaskbar = false;
            w.Show();
            int rc = w.Core.SelfTest(args[1], () =>
            {
                var frame = new DispatcherFrame();
                Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background, () => frame.Continue = false);
                Dispatcher.PushFrame(frame);
            });
            w.Close();
            return rc;
        }
        w.Loaded += (_, _) =>
        {
            if (args.Length > 0 && w.Core.OpenImage(args[0]) && args.Length > 1)
                w.Core.LoadMask(args[1]);
        };
        return app.Run(w);
    }
}
