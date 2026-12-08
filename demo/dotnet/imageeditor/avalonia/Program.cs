// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C# with Avalonia.
//
// Tools on the left and the layers panel on the right live in the box's dock areas
// (pinned; Tab hides both): layers and groups, styles, masks, transforms, effects, the
// document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../EditorCore.cs, shared with the WPF and WinForms versions).
//
//   lmb_demo_imageeditor_avalonia [images...]
//   lmb_demo_imageeditor_avalonia --selftest out-dir     (headless Avalonia)

using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Headless;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Themes.Fluent;
using Avalonia.Threading;
using Lmb;
using Lmb.Avalonia;
using ADock = Avalonia.Controls.Dock;
using AColor = Avalonia.Media.Color;

namespace Lmb.Demo.ImageEditor;

public sealed class App : Application
{
    public override void Initialize() => Styles.Add(new FluentTheme());

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var editor = new Editor();
            desktop.MainWindow = editor;
            var args = desktop.Args ?? Array.Empty<string>();
            if (args.Length == 0)
                editor.Core.NewDocument(1600, 1000);
            else if (editor.Core.OpenImage(args[0]))
                foreach (var a in args.Skip(1))
                    editor.Core.ImportLayer(a);
        }
        base.OnFrameworkInitializationCompleted();
    }
}

public sealed class Editor : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly EditorCore Core;
    private readonly ListBox list = new();
    private readonly List<Layer> rows = new();
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2) };
    private readonly Dictionary<Tool, RadioButton> toolButtons = new();
    private readonly TextBox name = new();
    private readonly Slider opacity = new() { Minimum = 0, Maximum = 100 };
    private readonly ComboBox blend = new(), scope = new();
    private readonly CheckBox maskOn = new() { Content = "on" }, maskInverted = new() { Content = "inverted" };
    private readonly NumericUpDown tx = new() { Minimum = -100000, Maximum = 100000 }, ty = new() { Minimum = -100000, Maximum = 100000 };
    private readonly NumericUpDown tscale = new() { Minimum = 1, Maximum = 10000, Increment = 5 }, tangle = new() { Minimum = -180, Maximum = 180, Increment = 5 };
    private readonly CheckBox flipH = new() { Content = "mirror ↔" }, flipV = new() { Content = "mirror ↕" };
    private readonly StackPanel props = new() { Spacing = 4 };
    private bool updating, refreshPending;

    public LoupeMediaBox Box => View.Box;

    public Editor()
    {
        Title = "LoupeMediaBox Image Editor";
        Width = 1300;
        Height = 820;
        Core = new EditorCore(View.Box, ScheduleRefresh, m => status.Text = m);
        var root = new DockPanel();
        var menu = BuildMenu();
        DockPanel.SetDock(menu, ADock.Top);
        root.Children.Add(menu);
        DockPanel.SetDock(status, ADock.Bottom);
        root.Children.Add(status);
        root.Children.Add(View);
        Content = root;
        BuildTools();
        BuildLayers();
        Refresh();
    }

    // ---- panels (in the box's dock areas) ----
    private void BuildTools()
    {
        var panel = new StackPanel { Spacing = 4, Margin = new Thickness(6), Background = Brushes.WhiteSmoke };
        foreach (var (tool, label) in EditorCore.Tools)
        {
            var b = new RadioButton { Content = label, GroupName = "tool" };
            b.IsCheckedChanged += (_, _) => { if (b.IsChecked == true && !updating) Core.SetTool(tool); };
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
            var b = new Button { Width = 22, Height = 22, Background = new SolidColorBrush(AColor.FromRgb(c.Item1, c.Item2, c.Item3)), Margin = new Thickness(1) };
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
        var panel = new DockPanel { Margin = new Thickness(6), Background = Brushes.WhiteSmoke };
        var buttons = new WrapPanel();
        void B(string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(1) };
            b.Click += (_, _) => a();
            buttons.Children.Add(b);
        }
        B("+", () => Core.AddEmptyLayer());
        B("G", () => Core.AddGroup());
        B("Open", async () => { var f = await PickFile("Open as layer"); if (f != null) Core.ImportLayer(f); });
        B("↑", () => Core.MoveCurrent(+1));
        B("↓", () => Core.MoveCurrent(-1));
        B("→G", Core.IntoGroupBelow);
        B("G←", Core.OutOfGroup);
        B("✕", Core.RemoveCurrent);
        B("Visible", () => { if (Core.Current != null) Core.Current.Visible = !Core.Current.Visible; });
        DockPanel.SetDock(props, ADock.Bottom);
        panel.Children.Add(props);
        DockPanel.SetDock(buttons, ADock.Bottom);
        panel.Children.Add(buttons);
        list.SelectionChanged += (_, _) =>
        {
            if (!updating && list.SelectedIndex >= 0 && list.SelectedIndex < rows.Count && rows[list.SelectedIndex] != Core.Current)
                Core.Select(rows[list.SelectedIndex]);
        };
        panel.Children.Add(list);
        void Row(string label, Control c)
        {
            var r = new DockPanel();
            var t = new TextBlock { Text = label, Width = 70, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(t, ADock.Left);
            r.Children.Add(t);
            r.Children.Add(c);
            props.Children.Add(r);
        }
        name.LostFocus += (_, _) => { if (Core.Current != null && !updating) { Core.Current.Name = name.Text ?? ""; ScheduleRefresh(); } };
        Row("Name", name);
        opacity.ValueChanged += (_, e) => { if (Core.Current != null && !updating) Core.Current.Opacity = e.NewValue / 100.0; };
        Row("Opacity", opacity);
        blend.ItemsSource = Enum.GetNames<BlendMode>();
        blend.SelectionChanged += (_, _) => { if (Core.Current != null && !updating && blend.SelectedIndex >= 0) { Core.Current.BlendMode = (BlendMode)blend.SelectedIndex; ScheduleRefresh(); } };
        Row("Blend", blend);
        scope.ItemsSource = new[] { "Global", "Within group", "Layer below only" };
        scope.SelectionChanged += (_, _) => { if (Core.Current != null && !updating && scope.SelectedIndex >= 0) Core.Current.BlendScope = (BlendScope)scope.SelectedIndex; };
        Row("Scope", scope);
        var masks = new WrapPanel();
        var addMask = new Button { Content = "Add mask" };
        addMask.Click += (_, _) => Core.AddMask(Core.Current);
        var removeMask = new Button { Content = "Remove" };
        removeMask.Click += (_, _) => { Core.Current?.ClearMask(); ScheduleRefresh(); };
        maskOn.IsCheckedChanged += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskEnabled = maskOn.IsChecked == true; };
        maskInverted.IsCheckedChanged += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskInverted = maskInverted.IsChecked == true; };
        masks.Children.Add(addMask);
        masks.Children.Add(removeMask);
        masks.Children.Add(maskOn);
        masks.Children.Add(maskInverted);
        Row("Mask", masks);
        foreach (var n in new[] { tx, ty, tscale, tangle })
            n.ValueChanged += (_, _) => ApplyTransform();
        foreach (var c in new[] { flipH, flipV })
            c.IsCheckedChanged += (_, _) => ApplyTransform();
        var pos = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        pos.Children.Add(tx);
        pos.Children.Add(ty);
        Row("Position", pos);
        Row("Scale %", tscale);
        Row("Angle °", tangle);
        var flips = new StackPanel { Orientation = Orientation.Horizontal };
        flips.Children.Add(flipH);
        flips.Children.Add(flipV);
        Row("", flips);
        var extra = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        var reset = new Button { Content = "Reset transform" };
        reset.Click += (_, _) => { Core.Current?.Transform.Reset(); ScheduleRefresh(); };
        var effects = new Button { Content = "Effects…" };
        effects.Click += (_, _) => ShowEffects();
        var layerStyle = new Button { Content = "Layer Style…" };
        layerStyle.Click += async (_, _) => await EditLayerStyle();
        extra.Children.Add(reset);
        extra.Children.Add(effects);
        extra.Children.Add(layerStyle);
        Row("", extra);
        View.SetDockWidget(DockSide.Right, panel);
        Box.Docks.Right.Mode = DockMode.Pinned;
        Box.Docks.Right.Size = 360;
    }

    private void ApplyTransform()
    {
        var l = Core.Current;
        if (l == null || updating || l.IsGroup)
            return;
        var t = l.Transform;
        t.X = (double)(tx.Value ?? 0);
        t.Y = (double)(ty.Value ?? 0);
        t.ScaleX = t.ScaleY = (double)(tscale.Value ?? 100) / 100.0;
        t.Angle = (double)(tangle.Value ?? 0);
        t.FlipHorizontal = flipH.IsChecked == true;
        t.FlipVertical = flipV.IsChecked == true;
    }

    // the library draws Photoshop's layer effects; the dialog changes them live
    private async Task EditLayerStyle()
    {
        if (!Core.StyleBegin())
            return;
        var dlg = new AvaloniaStyleDialog(new StyleModel(Core.StyleValue, Core.SetStyleValue, Core.StyleLoadPattern, Core.StyleEntriesForDialog, Core.StyleAddMore, Core.StyleRemoveMore));
        if (await dlg.ShowDialog<bool>(this))
            Core.StyleCommit();
        else
            Core.StyleCancel();
    }

    private void ShowEffects()
    {
        var l = Core.Current;
        if (l == null)
            return;
        var panel = new StackPanel { Margin = new Thickness(8), Spacing = 2 };
        foreach (var (label, prop, min, max) in EditorCore.Effects)
        {
            panel.Children.Add(new TextBlock { Text = label });
            var s = new Slider { Minimum = min, Maximum = max, Width = 280, Value = (double)typeof(Adjustments).GetProperty(prop)!.GetValue(l.Adjustments)! };
            s.ValueChanged += (_, e) => Core.SetEffect(prop, e.NewValue);
            panel.Children.Add(s);
        }
        new Window { Title = "Effects: " + l.Name, Content = panel, SizeToContent = SizeToContent.WidthAndHeight }.Show(this);
    }

    // ---- refresh ----
    private void ScheduleRefresh()
    {
        if (refreshPending)
            return;
        refreshPending = true;
        Dispatcher.UIThread.Post(Refresh);
    }

    public int RefreshCount;

    private void Refresh()
    {
        refreshPending = false;
        ++RefreshCount;
        updating = true;
        foreach (var (tool, b) in toolButtons)
            b.IsChecked = tool == Core.Tool;
        rows.Clear();
        var items = new List<string>();
        int selected = -1;
        foreach (var (l, depth) in Core.Walk())
        {
            if (l == Core.Current)
                selected = rows.Count;
            rows.Add(l);
            items.Add(new string(' ', depth * 4) + (l.IsGroup ? "▸ " : "") + (string.IsNullOrEmpty(l.Name) ? "(layer)" : l.Name) +
                      $"   {l.BlendMode} {Math.Round(l.Opacity * 100)} %" + (l.HasMask ? "  mask" : "") + (l.Visible ? "" : "  (hidden)"));
        }
        list.ItemsSource = items;
        list.SelectedIndex = selected;
        var c = Core.Current;
        props.IsEnabled = c != null;
        if (c != null)
        {
            name.Text = c.Name;
            opacity.Value = c.Opacity * 100;
            blend.SelectedIndex = (int)c.BlendMode;
            scope.SelectedIndex = (int)c.BlendScope;
            maskOn.IsChecked = c.MaskEnabled;
            maskInverted.IsChecked = c.MaskInverted;
            tx.Value = (decimal)c.Transform.X;
            ty.Value = (decimal)c.Transform.Y;
            tscale.Value = (decimal)(c.Transform.ScaleX * 100);
            tangle.Value = (decimal)c.Transform.Angle;
            flipH.IsChecked = c.Transform.FlipHorizontal;
            flipV.IsChecked = c.Transform.FlipVertical;
        }
        updating = false;
    }

    // ---- menus ----
    private async Task<string?> PickFile(string title)
    {
        var picked = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { Title = title });
        return picked.Count > 0 ? picked[0].TryGetLocalPath() : null;
    }

    private async Task<string?> SaveFile(string title, string suggested)
    {
        var f = await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions { Title = title, SuggestedFileName = suggested });
        return f?.TryGetLocalPath();
    }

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
        MenuItem Toggle(string header, bool on, Action<bool> a)
        {
            var m = new MenuItem { Header = header, ToggleType = MenuItemToggleType.CheckBox, IsChecked = on };
            m.Click += (_, _) => a(m.IsChecked);
            return m;
        }
        var b = Box;
        var menu = new Menu();
        menu.Items.Add(Sub("_File",
            Item("_New (1920 x 1080)", () => Core.NewDocument(1920, 1080), "Ctrl+N"),
            Item("_Open image…", async () => { var f = await PickFile("Open image (PSD/TIFF with layers)"); if (f != null) Core.OpenImage(f); }, "Ctrl+O"),
            Item("Open ._lmb…", async () => { var f = await PickFile("Open document"); if (f != null) Core.OpenLmb(f); }),
            Item("_Save .lmb…", async () => { var f = await SaveFile("Save document", "picture.lmb"); if (f != null) Core.SaveLmb(f); }, "Ctrl+S"),
            new Separator(),
            Item("Import as layer…", async () => { var f = await PickFile("Import as layer"); if (f != null) Core.ImportLayer(f); }, "Ctrl+I"),
            Item("_Export picture…", async () => { var f = await SaveFile("Export", "picture.png"); if (f != null) Core.ExportPicture(f); }, "Ctrl+E"),
            Item("Export _layer…", async () =>
            {
                var l = Core.Current;
                var f = l == null ? null : await SaveFile("Export layer", l.Name + ".png");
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
            var editor = new Editor();
            editor.Show();
            void Pump() => Dispatcher.UIThread.RunJobs();
            Pump();
            int rc = editor.Core.SelfTest(args[1], Pump);
            // the Layer Style dialog (not shown): its "On" checkbox switches an effect live, Cancel undoes it
            editor.Core.AddEmptyLayer();
            if (editor.Core.StyleBegin())
            {
                var dlg = new AvaloniaStyleDialog(new StyleModel(editor.Core.StyleValue, editor.Core.SetStyleValue, editor.Core.StyleLoadPattern, editor.Core.StyleEntriesForDialog, editor.Core.StyleAddMore, editor.Core.StyleRemoveMore));
                dlg.Show(editor.Core.Current == null ? 0 : LayerStyle.Schema["sections"]!.AsArray().Select(s => (string)s!["label"]!).ToList().IndexOf("Stroke"));
                bool live = dlg.Toggle("enabled") && (bool)editor.Core.Current!.Style.Stroke["enabled"]!;
                int rows = dlg.EntryCount; // "Add another": a second stroke, its entry shown; "Remove" takes it away
                live = live && dlg.More(true) && dlg.EntryCount == rows + 1 && dlg.ShownLabel == "Stroke 2" &&
                       editor.Core.Current!.Style.MoreStrokes.Length == 1;
                live = live && dlg.More(false) && dlg.EntryCount == rows && editor.Core.Current!.Style.MoreStrokes.Length == 0;
                editor.Core.StyleCancel();
                if (!live || (bool)editor.Core.Current!.Style.Stroke["enabled"]!)
                {
                    Console.WriteLine("FAILED: the Layer Style dialog");
                    rc = 1;
                }
            }
            // the UI comes to rest (no refresh loop)
            int before = editor.RefreshCount;
            for (int i = 0; i < 20; ++i)
                Pump();
            if (editor.RefreshCount - before > 1)
            {
                Console.WriteLine("FAILED: the UI keeps refreshing");
                rc = 1;
            }
            editor.Close();
            editor.View.Dispose();
            return rc;
        }
        return AppBuilder.Configure<App>().UsePlatformDetect().StartWithClassicDesktopLifetime(args);
    }
}
