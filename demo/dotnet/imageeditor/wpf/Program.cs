// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C# with WPF (code only).
//
// Tools on the left and the layers panel on the right live in the box's dock areas
// (pinned; Tab hides both): layers and groups, styles, masks, transforms, effects, the
// document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../EditorCore.cs, shared with the Avalonia and WinForms versions).
//
//   lmb_demo_imageeditor_wpf.exe [images...]
//   lmb_demo_imageeditor_wpf.exe --selftest out-dir     (window off screen)

using System.IO;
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

namespace Lmb.Demo.ImageEditor;

sealed class Editor : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly EditorCore Core;
    private readonly ListBox list = new();
    private readonly List<Layer> rows = new();
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2, 6, 2) };
    private readonly Dictionary<Tool, RadioButton> toolButtons = new();
    private readonly TextBox name = new();
    private readonly Slider opacity = new() { Minimum = 0, Maximum = 100 };
    private readonly ComboBox blend = new(), scope = new();
    private readonly CheckBox maskOn = new() { Content = "on" }, maskInverted = new() { Content = "inverted" };
    private readonly TextBox tx = new() { Width = 70 }, ty = new() { Width = 70 }, tscale = new() { Width = 70 }, tangle = new() { Width = 70 };
    private readonly CheckBox flipH = new() { Content = "mirror ↔" }, flipV = new() { Content = "mirror ↕" };
    private readonly StackPanel props = new();
    private bool updating, refreshPending;
    public int RefreshCount;

    public LoupeMediaBox Box => View.Box;

    public Editor()
    {
        Title = "LoupeMediaBox Image Editor";
        Width = 1300;
        Height = 820;
        Core = new EditorCore(View.Box, ScheduleRefresh, m => status.Text = m);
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
        BuildTools();
        BuildLayers();
        RefreshAll();
    }

    private void BuildTools()
    {
        var panel = new StackPanel { Margin = new Thickness(6), Background = SystemColors.ControlBrush };
        foreach (var (tool, label) in EditorCore.Tools)
        {
            var b = new RadioButton { Content = label, GroupName = "tool", Margin = new Thickness(0, 2, 0, 2) };
            b.Checked += (_, _) => { if (!updating) Core.SetTool(tool); };
            toolButtons[tool] = b;
            panel.Children.Add(b);
        }
        panel.Children.Add(new TextBlock { Text = "Size" });
        var size = new Slider { Minimum = 0, Maximum = 200, Value = 8 };
        size.ValueChanged += (_, e) => Box.Editing.BrushRadius = e.NewValue;
        panel.Children.Add(size);
        panel.Children.Add(new TextBlock { Text = "Strength" });
        var strength = new Slider { Minimum = 1, Maximum = 100, Value = 100 };
        strength.ValueChanged += (_, e) => Core.Strength = e.NewValue / 100.0;
        panel.Children.Add(strength);
        panel.Children.Add(new TextBlock { Text = "Color" });
        var colors = new WrapPanel();
        foreach (var c in new (byte, byte, byte)[] { (220, 40, 40), (40, 160, 60), (40, 80, 220), (0, 0, 0), (255, 255, 255), (250, 200, 0) })
        {
            var b = new Button { Width = 22, Height = 22, Background = new SolidColorBrush(WColor.FromRgb(c.Item1, c.Item2, c.Item3)), Margin = new Thickness(1) };
            b.Click += (_, _) => Core.Color = (c.Item1, c.Item2, c.Item3, 255);
            colors.Children.Add(b);
        }
        panel.Children.Add(colors);
        View.SetDockWidget(DockSide.Left, panel);
        Box.Docks.Left.Mode = DockMode.Pinned;
        Box.Docks.Left.Size = 150;
    }

    private void BuildLayers()
    {
        var panel = new DockPanel { Margin = new Thickness(6), Background = SystemColors.ControlBrush };
        var buttons = new WrapPanel();
        void B(string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(1), Padding = new Thickness(4, 1, 4, 1) };
            b.Click += (_, _) => a();
            buttons.Children.Add(b);
        }
        B("+", () => Core.AddEmptyLayer());
        B("G", () => Core.AddGroup());
        B("Open", () => { var f = PickFile("Open as layer"); if (f != null) Core.ImportLayer(f); });
        B("↑", () => Core.MoveCurrent(+1));
        B("↓", () => Core.MoveCurrent(-1));
        B("→G", Core.IntoGroupBelow);
        B("G←", Core.OutOfGroup);
        B("✕", Core.RemoveCurrent);
        B("Visible", () => { if (Core.Current != null) Core.Current.Visible = !Core.Current.Visible; });
        DockPanel.SetDock(props, WDock.Bottom);
        panel.Children.Add(props);
        DockPanel.SetDock(buttons, WDock.Bottom);
        panel.Children.Add(buttons);
        list.SelectionChanged += (_, _) =>
        {
            if (!updating && list.SelectedIndex >= 0 && list.SelectedIndex < rows.Count && rows[list.SelectedIndex] != Core.Current)
                Core.Select(rows[list.SelectedIndex]);
        };
        panel.Children.Add(list);
        void Row(string label, params UIElement[] cs)
        {
            var r = new DockPanel { Margin = new Thickness(0, 2, 0, 2) };
            var t = new TextBlock { Text = label, Width = 70, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(t, WDock.Left);
            r.Children.Add(t);
            var s = new StackPanel { Orientation = Orientation.Horizontal };
            foreach (var c in cs)
                s.Children.Add(c);
            r.Children.Add(s);
            props.Children.Add(r);
        }
        name.Width = 220;
        name.LostFocus += (_, _) => { if (Core.Current != null && !updating) { Core.Current.Name = name.Text; ScheduleRefresh(); } };
        Row("Name", name);
        opacity.Width = 220;
        opacity.ValueChanged += (_, e) => { if (Core.Current != null && !updating) Core.Current.Opacity = e.NewValue / 100.0; };
        Row("Opacity", opacity);
        blend.Width = 220;
        foreach (var n in Enum.GetNames<BlendMode>())
            blend.Items.Add(n);
        blend.SelectionChanged += (_, _) => { if (Core.Current != null && !updating && blend.SelectedIndex >= 0) { Core.Current.BlendMode = (BlendMode)blend.SelectedIndex; ScheduleRefresh(); } };
        Row("Blend", blend);
        scope.Width = 220;
        foreach (var n in new[] { "Global", "Within group", "Layer below only" })
            scope.Items.Add(n);
        scope.SelectionChanged += (_, _) => { if (Core.Current != null && !updating && scope.SelectedIndex >= 0) Core.Current.BlendScope = (BlendScope)scope.SelectedIndex; };
        Row("Scope", scope);
        var addMask = new Button { Content = "Add mask", Margin = new Thickness(0, 0, 4, 0) };
        addMask.Click += (_, _) => Core.AddMask(Core.Current);
        var removeMask = new Button { Content = "Remove", Margin = new Thickness(0, 0, 4, 0) };
        removeMask.Click += (_, _) => { Core.Current?.ClearMask(); ScheduleRefresh(); };
        maskOn.Click += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskEnabled = maskOn.IsChecked == true; };
        maskInverted.Click += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskInverted = maskInverted.IsChecked == true; };
        Row("Mask", addMask, removeMask, maskOn, maskInverted);
        foreach (var t in new[] { tx, ty, tscale, tangle })
            t.KeyDown += (_, e) => { if (e.Key == System.Windows.Input.Key.Enter) ApplyTransform(); };
        foreach (var c in new[] { flipH, flipV })
            c.Click += (_, _) => ApplyTransform();
        Row("Position", tx, ty);
        Row("Scale %", tscale);
        Row("Angle °", tangle);
        Row("", flipH, flipV);
        var apply = new Button { Content = "Apply", Margin = new Thickness(0, 0, 4, 0) };
        apply.Click += (_, _) => ApplyTransform();
        var reset = new Button { Content = "Reset transform", Margin = new Thickness(0, 0, 4, 0) };
        reset.Click += (_, _) => { Core.Current?.Transform.Reset(); ScheduleRefresh(); };
        var effects = new Button { Content = "Effects…" };
        effects.Click += (_, _) => ShowEffects();
        var layerStyle = new Button { Content = "Layer Style…", Margin = new Thickness(4, 0, 0, 0) };
        layerStyle.Click += (_, _) =>
        {
            if (!Core.StyleBegin())
                return;
            var dlg = new WpfStyleDialog(new StyleModel(Core.StyleValue, Core.SetStyleValue, Core.StyleLoadPattern, Core.StyleEntriesForDialog, Core.StyleAddMore, Core.StyleRemoveMore)) { Owner = this };
            if (dlg.ShowDialog() == true)
                Core.StyleCommit();
            else
                Core.StyleCancel();
        };
        Row("", apply, reset, effects, layerStyle);
        View.SetDockWidget(DockSide.Right, panel);
        Box.Docks.Right.Mode = DockMode.Pinned;
        Box.Docks.Right.Size = 360;
    }

    private static double Num(TextBox t, double fallback) =>
        double.TryParse(t.Text, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var v) ? v : fallback;

    private void ApplyTransform()
    {
        var l = Core.Current;
        if (l == null || updating || l.IsGroup)
            return;
        var t = l.Transform;
        t.X = Num(tx, t.X);
        t.Y = Num(ty, t.Y);
        t.ScaleX = t.ScaleY = Math.Max(0.01, Num(tscale, t.ScaleX * 100)) / 100.0;
        t.Angle = Num(tangle, t.Angle);
        t.FlipHorizontal = flipH.IsChecked == true;
        t.FlipVertical = flipV.IsChecked == true;
    }

    private void ShowEffects()
    {
        var l = Core.Current;
        if (l == null)
            return;
        var panel = new StackPanel { Margin = new Thickness(8) };
        foreach (var (label, prop, min, max) in EditorCore.Effects)
        {
            panel.Children.Add(new TextBlock { Text = label });
            var s = new Slider { Minimum = min, Maximum = max, Width = 280, Value = (double)typeof(Adjustments).GetProperty(prop)!.GetValue(l.Adjustments)! };
            s.ValueChanged += (_, e) => Core.SetEffect(prop, e.NewValue);
            panel.Children.Add(s);
        }
        new Window { Title = "Effects: " + l.Name, Content = panel, SizeToContent = SizeToContent.WidthAndHeight, Owner = this }.Show();
    }

    private void ScheduleRefresh()
    {
        if (refreshPending)
            return;
        refreshPending = true;
        Dispatcher.BeginInvoke(RefreshAll);
    }

    private void RefreshAll()
    {
        refreshPending = false;
        ++RefreshCount;
        updating = true;
        foreach (var (tool, b) in toolButtons)
            b.IsChecked = tool == Core.Tool;
        rows.Clear();
        list.Items.Clear();
        int selected = -1;
        foreach (var (l, depth) in Core.Walk())
        {
            if (l == Core.Current)
                selected = rows.Count;
            rows.Add(l);
            list.Items.Add(new string(' ', depth * 4) + (l.IsGroup ? "▸ " : "") + (string.IsNullOrEmpty(l.Name) ? "(layer)" : l.Name) +
                           $"   {l.BlendMode} {Math.Round(l.Opacity * 100)} %" + (l.HasMask ? "  mask" : "") + (l.Visible ? "" : "  (hidden)"));
        }
        list.SelectedIndex = selected;
        var c = Core.Current;
        props.IsEnabled = c != null;
        if (c != null)
        {
            var inv = System.Globalization.CultureInfo.InvariantCulture;
            name.Text = c.Name;
            opacity.Value = c.Opacity * 100;
            blend.SelectedIndex = (int)c.BlendMode;
            scope.SelectedIndex = (int)c.BlendScope;
            maskOn.IsChecked = c.MaskEnabled;
            maskInverted.IsChecked = c.MaskInverted;
            tx.Text = c.Transform.X.ToString("0.#", inv);
            ty.Text = c.Transform.Y.ToString("0.#", inv);
            tscale.Text = (c.Transform.ScaleX * 100).ToString("0.#", inv);
            tangle.Text = c.Transform.Angle.ToString("0.#", inv);
            flipH.IsChecked = c.Transform.FlipHorizontal;
            flipV.IsChecked = c.Transform.FlipVertical;
        }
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
        MenuItem Toggle(string header, bool on, Action<bool> a)
        {
            var m = new MenuItem { Header = header, IsCheckable = true, IsChecked = on };
            m.Click += (_, _) => a(m.IsChecked);
            return m;
        }
        MenuItem Sub(string header, params object[] items)
        {
            var m = new MenuItem { Header = header };
            foreach (var i in items)
                m.Items.Add(i);
            return m;
        }
        var b = Box;
        var menu = new Menu();
        menu.Items.Add(Sub("_File",
            Item("_New (1920 x 1080)", () => Core.NewDocument(1920, 1080), "Ctrl+N"),
            Item("_Open image…", () => { var f = PickFile("Open image (PSD/TIFF with layers)"); if (f != null) Core.OpenImage(f); }, "Ctrl+O"),
            Item("Open ._lmb…", () => { var f = PickFile("Open document"); if (f != null) Core.OpenLmb(f); }),
            Item("_Save .lmb…", () => { var f = SaveFile("Save document", "picture.lmb"); if (f != null) Core.SaveLmb(f); }, "Ctrl+S"),
            new Separator(),
            Item("Import as layer…", () => { var f = PickFile("Import as layer"); if (f != null) Core.ImportLayer(f); }, "Ctrl+I"),
            Item("_Export picture…", () => { var f = SaveFile("Export", "picture.png"); if (f != null) Core.ExportPicture(f); }, "Ctrl+E"),
            Item("Export _layer…", () =>
            {
                var l = Core.Current;
                var f = l == null ? null : SaveFile("Export layer", l.Name + ".png");
                if (l != null && f != null)
                    try { l.Save(f); } catch (IOException e) { status.Text = e.Message; }
            }),
            new Separator(), Item("_Quit", Close)));
        var editMenu = Sub("_Edit", Item("_Undo", Core.Undo, "Ctrl+Z"));
        menu.Items.Add(editMenu);
        var selectMenu = Sub("_Select");
        menu.Items.Add(selectMenu);
        var textMenu = Sub("_Text");
        menu.Items.Add(textMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu, ["Text"] = textMenu }); // (copy, paste, the selection, ...)
        menu.Items.Add(Sub("_Document",
            Item("Grow by 100 px", () => b.Document.SetSize(b.Document.Size.Width + 100, b.Document.Size.Height + 100)),
            Item("Turn 90° clockwise", () => b.Document.Turn(1)), Item("Turn 90° counter-clockwise", () => b.Document.Turn(-1)),
            Item("Automatic size", b.Document.Reset)));
        var viewMenu = Sub("_View",
            Item("Fit", b.Zoom.ZoomFit, "Ctrl+D0"), Item("100 %", b.Zoom.ZoomOriginal, "Ctrl+D1"),
            Toggle("Pixel grid (from 800 %)", true, on => b.Editing.PixelGrid = on), Toggle("Minimap", false, on => b.Minimap.Visible = on),
            Toggle("Pixel-exact zoom (nearest)", false, on => b.Zoom.Interpolation = on ? Interpolation.Nearest : Interpolation.Auto),
            Item("Hide / show the panels (Tab)", b.Docks.ToggleAll));
        menu.Items.Add(viewMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["View"] = viewMenu }); // (fullscreen with the panels at the edges)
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
        var editor = new Editor();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            editor.Left = -10000;
            editor.Top = -10000;
            editor.ShowInTaskbar = false;
            editor.Show();
            void Pump()
            {
                var frame = new DispatcherFrame();
                Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background, () => frame.Continue = false);
                Dispatcher.PushFrame(frame);
            }
            int rc = editor.Core.SelfTest(args[1], Pump);
            int before = editor.RefreshCount;
            for (int i = 0; i < 20; ++i)
                Pump();
            if (editor.RefreshCount - before > 1)
            {
                Console.WriteLine("FAILED: the UI keeps refreshing");
                rc = 1;
            }
            editor.Close();
            return rc;
        }
        editor.Loaded += (_, _) =>
        {
            if (args.Length == 0)
                editor.Core.NewDocument(1600, 1000);
            else if (editor.Core.OpenImage(args[0]))
                foreach (var a in args.Skip(1))
                    editor.Core.ImportLayer(a);
        };
        return app.Run(editor);
    }
}
