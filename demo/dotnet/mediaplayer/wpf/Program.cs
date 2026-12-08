// LoupeMediaBox demo: a media player like VLC, in C# with WPF (code only, no XAML).
//
// Playlist (right, drag & drop from Explorer, double click), more files at once as layers
// with a start delay each (below the playlist), the built-in control panel or an own one made
// of WPF controls, time ranges, speed, volume, fullscreen, the enhanced
// still frame and the layer effects. Everything goes through the public API (control.Box).
//
//   lmb_demo_mediaplayer_wpf.exe [files...]
//   lmb_demo_mediaplayer_wpf.exe --selftest file     (window off screen)

using System.Globalization;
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

namespace Lmb.Demo.MediaPlayer;

/// <summary>An own control panel of WPF controls; it drives Box.ControlPanel like the built-in one.</summary>
sealed class OwnPanel : Border
{
    private readonly LoupeMediaBox box;
    private readonly Button play;
    private readonly Slider time, volume;
    private readonly TextBlock label;
    private readonly CheckBox repeat;
    private bool updating;

    public OwnPanel(LoupeMediaBox box)
    {
        this.box = box;
        Background = new SolidColorBrush(WColor.FromRgb(30, 32, 36));
        Padding = new Thickness(8, 4, 8, 4);
        var cp = box.ControlPanel;
        var row = new DockPanel();
        var left = new StackPanel { Orientation = Orientation.Horizontal };
        Button B(Panel parent, string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(2, 0, 2, 0), Padding = new Thickness(6, 2, 6, 2) };
            b.Click += (_, _) => a();
            parent.Children.Add(b);
            return b;
        }
        play = B(left, "Play", cp.TogglePlay);
        B(left, "Stop", cp.Stop);
        B(left, "|<", cp.PrevFrame);
        B(left, ">|", cp.NextFrame);
        DockPanel.SetDock(left, WDock.Left);
        row.Children.Add(left);
        var right = new StackPanel { Orientation = Orientation.Horizontal };
        label = new TextBlock { Foreground = Brushes.White, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(6, 0, 6, 0) };
        right.Children.Add(label);
        var speed = new ComboBox { Width = 60 };
        foreach (var s in new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0 })
            speed.Items.Add(s);
        speed.SelectedIndex = 3;
        speed.SelectionChanged += (_, _) => { if (speed.SelectedItem is double s) cp.Speed = s; };
        right.Children.Add(speed);
        repeat = new CheckBox { Content = "Repeat", Foreground = Brushes.White, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(6, 0, 6, 0) };
        repeat.Click += (_, _) => cp.Repeat = repeat.IsChecked == true;
        right.Children.Add(repeat);
        B(right, "Mute", () => cp.Muted = !cp.Muted);
        volume = new Slider { Minimum = 0, Maximum = 100, Width = 100, VerticalAlignment = VerticalAlignment.Center };
        volume.ValueChanged += (_, e) => { if (!updating) cp.Volume = e.NewValue; };
        right.Children.Add(volume);
        B(right, "Full", () => box.Fullscreen = !box.Fullscreen);
        DockPanel.SetDock(right, WDock.Right);
        row.Children.Add(right);
        time = new Slider { Minimum = 0, Maximum = 10000, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(8, 0, 8, 0) };
        time.ValueChanged += (_, e) => { if (!updating) cp.CurrentTime = e.NewValue / 10000.0 * cp.Duration; };
        row.Children.Add(time);
        Child = row;
        Refresh();
    }

    public void Refresh()
    {
        var cp = box.ControlPanel;
        updating = true;
        play.Content = cp.IsPlaying ? "Pause" : "Play";
        double d = cp.Duration;
        time.Value = d > 0 ? cp.CurrentTime / d * 10000 : 0;
        label.Text = $"{Player.FormatTime(cp.CurrentTime)} / {Player.FormatTime(d)}";
        repeat.IsChecked = cp.Repeat;
        volume.Value = cp.Volume;
        volume.Visibility = cp.HasAudio ? Visibility.Visible : Visibility.Collapsed;
        updating = false;
    }
}

sealed class Player : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly ListBox List = new();
    private readonly List<string> files = new();
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2, 6, 2) };
    private readonly CheckBox loopList = new() { Content = "Loop the playlist", Margin = new Thickness(0, 4, 0, 0) };
    public OwnPanel? Panel;
    public int Current = -1;
    private readonly Dictionary<string, double> effects = new();
    public readonly MediaLayers Layers;
    public readonly ListBox LayerList = new() { Height = 120, Margin = new Thickness(0, 2, 0, 2) };
    public readonly TextBox DelayEdit = new() { Width = 80 };
    public readonly Slider OpacityEdit = new() { Minimum = 0, Maximum = 100, Width = 120 };
    private readonly CheckBox visibleCheck = new() { Content = "Visible", Margin = new Thickness(0, 2, 0, 2) };
    private readonly Button removeLayerButton = new() { Content = "Remove", Margin = new Thickness(0, 4, 4, 0), Padding = new Thickness(6, 2, 6, 2) };
    private bool showing;

    private static readonly (string Label, string Name, double Min, double Max, double Def)[] Effects =
    {
        ("Brightness", nameof(Adjustments.Brightness), -1, 1, 0), ("Contrast", nameof(Adjustments.Contrast), 0, 3, 1),
        ("Gamma", nameof(Adjustments.Gamma), 0.2, 3, 1), ("Saturation", nameof(Adjustments.Saturation), 0, 3, 1),
        ("Hue", nameof(Adjustments.Hue), -180, 180, 0), ("Shadows", nameof(Adjustments.Shadows), 0, 1, 0),
        ("Highlights", nameof(Adjustments.Highlights), 0, 1, 0), ("Sharpen", nameof(Adjustments.Sharpen), 0, 3, 0),
        ("Denoise (spatial)", nameof(Adjustments.DenoiseLumaSpatial), 0, 10, 0),
        ("Denoise (over time)", nameof(Adjustments.DenoiseLumaTemporal), 0, 10, 0),
        ("Anti-flicker (frames)", nameof(Adjustments.AntiFlicker), 0, 50, 0), ("Deblock", nameof(Adjustments.Deblock), 0, 1, 0),
        ("Deband", nameof(Adjustments.Deband), 0, 1, 0), ("Deblur (paused)", nameof(Adjustments.Deblur), 0, 1, 0),
    };

    public LoupeMediaBox Box => View.Box;

    public static string FormatTime(double s)
    {
        if (!(s >= 0)) s = 0;
        int total = (int)s;
        return $"{total / 3600}:{total / 60 % 60:00}:{total % 60:00}.{(int)((s - total) * 10)}";
    }

    public Player()
    {
        Title = "LoupeMediaBox Media Player";
        Width = 1100;
        Height = 700;
        AllowDrop = true;
        var box = Box;
        box.Zoom.AutoFit = true;
        box.ControlPanel.HoverPreview = true;
        box.DoubleClickAction = DoubleClickAction.Fullscreen;
        box.FullscreenHideCursor = true;
        box.MediaEnd += (_, _) => Dispatcher.BeginInvoke(() => PlaylistStep(+1, true));
        box.MediaLoaded += (_, _) => RefreshAll();
        box.MediaError += (_, e) => status.Text = e.Text;
        box.TimeUpdate += (_, _) => RefreshAll();
        box.Play += (_, _) => RefreshAll();
        box.Pause += (_, _) => RefreshAll();
        Layers = new MediaLayers(box, ApplyEffects);

        var root = new DockPanel();
        var menu = BuildMenu();
        DockPanel.SetDock(menu, WDock.Top);
        root.Children.Add(menu);
        var bar = new StatusBar();
        bar.Items.Add(status);
        DockPanel.SetDock(bar, WDock.Bottom);
        root.Children.Add(bar);
        var side = new DockPanel { Width = 260, Margin = new Thickness(4) };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal };
        void B(string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(0, 4, 4, 0), Padding = new Thickness(6, 2, 6, 2) };
            b.Click += (_, _) => a();
            buttons.Children.Add(b);
        }
        B("Add…", () => AddFiles(PickFiles("Add to playlist"), false));
        B("Remove", RemoveSelected);
        B("Clear", ClearPlaylist);
        DockPanel.SetDock(loopList, WDock.Bottom);
        side.Children.Add(loopList);
        DockPanel.SetDock(buttons, WDock.Bottom);
        side.Children.Add(buttons);
        List.MouseDoubleClick += (_, _) => PlayItem(List.SelectedIndex);
        var layers = BuildLayers();
        DockPanel.SetDock(layers, WDock.Bottom);
        side.Children.Add(layers);
        side.Children.Add(List);
        DockPanel.SetDock(side, WDock.Right);
        root.Children.Add(side);
        root.Children.Add(View);
        Content = root;
        Drop += (_, e) =>
        {
            if (e.Data.GetData(DataFormats.FileDrop) is string[] dropped)
                AddFiles(dropped, box.Layers.Count == 0);
        };
    }

    // ---- playlist ----
    public void AddFiles(IEnumerable<string> add, bool playFirst)
    {
        int first = files.Count;
        foreach (var f in add)
        {
            files.Add(f);
            List.Items.Add(System.IO.Path.GetFileName(f));
        }
        if (playFirst && files.Count > first)
            PlayItem(first);
    }

    public bool PlayItem(int row)
    {
        if (row < 0 || row >= files.Count)
            return false;
        Current = row;
        List.SelectedIndex = row;
        var box = Box;
        box.Layers.Clear();
        box.ControlPanel.ClearTimeRanges();
        var layer = box.Layers.Add();
        layer.Name = System.IO.Path.GetFileName(files[row]);
        bool loaded = layer.Load(files[row]);
        RefreshLayers();
        if (!loaded)
            return false; // (the box shows the error)
        ApplyEffects(layer);
        box.Zoom.ZoomFit();
        box.ControlPanel.Play();
        Title = $"{System.IO.Path.GetFileName(files[row])} - LoupeMediaBox Media Player";
        RefreshAll();
        return true;
    }

    public void PlaylistStep(int step, bool atEnd)
    {
        if ((atEnd && Box.ControlPanel.Repeat) || files.Count == 0)
            return;
        int next = Current + step;
        if (next >= files.Count)
        {
            if (atEnd && loopList.IsChecked != true)
                return;
            next = 0;
        }
        if (next < 0)
            next = files.Count - 1;
        PlayItem(next);
    }

    private void RemoveSelected()
    {
        int r = List.SelectedIndex;
        if (r < 0)
            return;
        files.RemoveAt(r);
        List.Items.RemoveAt(r);
        if (r == Current)
        {
            Current = -1;
            Box.Layers.Clear();
            RefreshLayers();
        }
        else if (r < Current)
            --Current;
    }

    private void ClearPlaylist()
    {
        files.Clear();
        List.Items.Clear();
        Current = -1;
        Box.Layers.Clear();
        RefreshLayers();
    }

    // ---- layers: more files at once, each with a start delay ----
    private UIElement BuildLayers()
    {
        var panel = new StackPanel { Margin = new Thickness(0, 8, 0, 0) };
        panel.Children.Add(new TextBlock { Text = "Layers (top first)" });
        LayerList.SelectionChanged += (_, _) => ShowLayer();
        panel.Children.Add(LayerList);
        StackPanel Row(string label, UIElement c)
        {
            var r = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 2, 0, 2) };
            r.Children.Add(new TextBlock { Text = label, Width = 100, VerticalAlignment = VerticalAlignment.Center });
            r.Children.Add(c);
            return r;
        }
        DelayEdit.TextChanged += (_, _) =>
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l && MediaLayers.ParseDelay(DelayEdit.Text, out double d))
            {
                l.Delay = d;
                UpdateLayerItems();
                RefreshAll();
            }
        };
        panel.Children.Add(Row("Starts after (s)", DelayEdit));
        OpacityEdit.ValueChanged += (_, e) => { if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l) l.Opacity = e.NewValue / 100.0; };
        panel.Children.Add(Row("Opacity (%)", OpacityEdit));
        void VisibleChanged()
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l)
            {
                l.Visible = visibleCheck.IsChecked == true;
                UpdateLayerItems();
            }
        }
        visibleCheck.Checked += (_, _) => VisibleChanged();
        visibleCheck.Unchecked += (_, _) => VisibleChanged();
        panel.Children.Add(visibleCheck);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal };
        var add = new Button { Content = "Add as layer…", Margin = new Thickness(0, 4, 4, 0), Padding = new Thickness(6, 2, 6, 2) };
        add.Click += (_, _) => AddLayers(PickFiles("Add as layer"));
        buttons.Children.Add(add);
        removeLayerButton.Click += (_, _) => RemoveSelectedLayer();
        buttons.Children.Add(removeLayerButton);
        panel.Children.Add(buttons);
        ShowLayer();
        return panel;
    }

    public void AddLayers(IEnumerable<string> add)
    {
        if (!Layers.Add(add))
            return;
        RefreshLayers();
        LayerList.SelectedIndex = 0; // (the new top one)
        RefreshAll();
    }

    public void RemoveSelectedLayer()
    {
        Layers.Remove(LayerList.SelectedIndex);
        RefreshLayers();
        RefreshAll();
    }

    private void RefreshLayers()
    {
        int row = LayerList.SelectedIndex;
        LayerList.ItemsSource = Layers.Items();
        LayerList.SelectedIndex = Math.Min(row < 0 && Layers.Count > 0 ? 0 : row, Layers.Count - 1);
        ShowLayer();
    }

    // the list texts only (the selection and the editors stay)
    private void UpdateLayerItems()
    {
        int row = LayerList.SelectedIndex;
        showing = true;
        LayerList.ItemsSource = Layers.Items();
        LayerList.SelectedIndex = row;
        showing = false;
    }

    private void ShowLayer() // the selected layer's settings into the editors
    {
        if (showing)
            return;
        var l = Layers.At(LayerList.SelectedIndex);
        foreach (var c in new UIElement[] { DelayEdit, OpacityEdit, visibleCheck, removeLayerButton })
            c.IsEnabled = l != null;
        if (l == null)
            return;
        showing = true;
        DelayEdit.Text = l.Delay.ToString("0.##", CultureInfo.InvariantCulture);
        OpacityEdit.Value = Math.Round(l.Opacity * 100);
        visibleCheck.IsChecked = l.Visible;
        showing = false;
    }

    private string[] PickFiles(string title)
    {
        var dlg = new Microsoft.Win32.OpenFileDialog { Title = title, Multiselect = true };
        return dlg.ShowDialog(this) == true ? dlg.FileNames : Array.Empty<string>();
    }

    // ---- panels and effects ----
    public void SetOwnPanel(bool own)
    {
        Panel = own ? new OwnPanel(Box) : null;
        View.SetCustomControlPanel(Panel);
    }

    public void SetEffect(string name, double value)
    {
        effects[name] = value;
        for (int i = 0; i < Box.Layers.Count; ++i)
            ApplyEffects(Box.Layers[i]);
    }

    private void ApplyEffects(Layer layer)
    {
        foreach (var (name, value) in effects)
            typeof(Adjustments).GetProperty(name)!.SetValue(layer.Adjustments, value);
    }

    public void ShowEffects()
    {
        var grid = new Grid { Margin = new Thickness(8) };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition());
        var sliders = new List<(Slider, double)>();
        foreach (var (label, name, min, max, def) in Effects)
        {
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var text = new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
            var s = new Slider { Minimum = min, Maximum = max, Value = effects.GetValueOrDefault(name, def), Width = 260, Margin = new Thickness(0, 2, 0, 2) };
            s.ValueChanged += (_, e) => SetEffect(name, e.NewValue);
            Grid.SetRow(text, grid.RowDefinitions.Count - 1);
            Grid.SetRow(s, grid.RowDefinitions.Count - 1);
            Grid.SetColumn(s, 1);
            grid.Children.Add(text);
            grid.Children.Add(s);
            sliders.Add((s, def));
        }
        var reset = new Button { Content = "Reset", Margin = new Thickness(0, 8, 0, 0), HorizontalAlignment = HorizontalAlignment.Left };
        reset.Click += (_, _) => { foreach (var (s, def) in sliders) s.Value = def; };
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        Grid.SetRow(reset, grid.RowDefinitions.Count - 1);
        grid.Children.Add(reset);
        new Window { Title = "Effects", Content = grid, SizeToContent = SizeToContent.WidthAndHeight, Owner = this, ResizeMode = ResizeMode.NoResize }.Show();
    }

    private void RefreshAll()
    {
        Panel?.Refresh();
        var box = Box;
        if (box.Layers.Count == 0)
            return;
        var l = box.Layers[0];
        var cp = box.ControlPanel;
        status.Text = $"{l.Size.Width} x {l.Size.Height}   {FormatTime(cp.CurrentTime)} / {FormatTime(cp.Duration)}   {cp.Speed:g}x" +
                      (l.IsHardwareDecoded ? "   GPU" : "") + (l.IsStillEnhanced ? "   enhanced still" : "") +
                      (box.Layers.Count > 1 ? $"   {box.Layers.Count} layers" : "");
    }

    // ---- menus ----
    private Menu BuildMenu()
    {
        var box = Box;
        var cp = box.ControlPanel;
        MenuItem Item(string header, Action a, string? key = null)
        {
            var m = new MenuItem { Header = header };
            m.Click += (_, _) => a();
            if (key != null)
            {
                m.InputGestureText = key;
                var gesture = (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(key)!;
                InputBindings.Add(new KeyBinding(new Relay(a), gesture));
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
        MenuItem Radio(string header, bool on, Action a, List<MenuItem> group)
        {
            var m = new MenuItem { Header = header, IsCheckable = true, IsChecked = on };
            m.Click += (_, _) =>
            {
                foreach (var g in group)
                    g.IsChecked = g == m;
                a();
            };
            group.Add(m);
            return m;
        }
        var speedGroup = new List<MenuItem>();
        var speeds = new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0 }
                         .Select(s => (object)Radio(s.ToString(CultureInfo.InvariantCulture) + "x", s == 1.0, () => cp.Speed = s, speedGroup)).ToArray();
        var hwGroup = new List<MenuItem>();
        var panelGroup = new List<MenuItem>();
        var menu = new Menu();
        menu.Items.Add(Sub("_Media",
            Item("_Open…", () => { var f = PickFiles("Open"); if (f.Length > 0) { ClearPlaylist(); AddFiles(f, true); } }, "Ctrl+O"),
            Item("_Add to playlist…", () => AddFiles(PickFiles("Add to playlist"), false)),
            Item("Add as _layer…", () => AddLayers(PickFiles("Add as layer")), "Ctrl+L"),
            Item("Save _frame as…", () =>
            {
                var dlg = new Microsoft.Win32.SaveFileDialog { FileName = "frame.png" };
                if (dlg.ShowDialog(this) == true)
                    try { box.Save(dlg.FileName); } catch (IOException e) { status.Text = e.Message; }
            }, "Ctrl+S"),
            new Separator(), Item("_Quit", Close)));
        menu.Items.Add(Sub("_Playback",
            Item("Play / pause", cp.TogglePlay), Item("Stop", cp.Stop), Item("Next frame", cp.NextFrame), Item("Previous frame", cp.PrevFrame),
            new Separator(), Item("Next in playlist", () => PlaylistStep(+1, false), "Ctrl+PageDown"),
            Item("Previous in playlist", () => PlaylistStep(-1, false), "Ctrl+PageUp"), new Separator(),
            Sub("_Speed", speeds), Toggle("_Repeat", false, on => cp.Repeat = on), Toggle("Start playing when loaded", true, on => cp.AutoPlay = on)));
        menu.Items.Add(Sub("_Time ranges",
            Item("Mark start (I)", () => cp.MarkTimeRangeStart()), Item("Mark end (O)", () => cp.MarkTimeRangeEnd()),
            Item("Select next (PgDn)", () => cp.SelectNextTimeRange()), Item("Select previous (PgUp)", () => cp.SelectPrevTimeRange()),
            Item("Delete selected (Del)", () => cp.RemoveSelectedTimeRange()), Item("Clear all", cp.ClearTimeRanges), new Separator(),
            Toggle("Play the selected range only", false, on => cp.PlaySelectedTimeRangeOnly = on),
            Toggle("Time ranges enabled", true, on => cp.TimeRangesEnabled = on)));
        menu.Items.Add(Sub("_Audio",
            Toggle("_Mute", false, on => cp.Muted = on), Item("Volume up", () => cp.Volume = Math.Min(100, cp.Volume + 10), "Ctrl+Up"),
            Item("Volume down", () => cp.Volume = Math.Max(0, cp.Volume - 10), "Ctrl+Down")));
        menu.Items.Add(Sub("_Video",
            Toggle("Enhanced _still frame (paused)", true, on => cp.StillEnhancement = on), Item("_Effects…", ShowEffects, "Ctrl+E"),
            Item("Rotate 90°", () =>
            {
                for (int i = 0; i < box.Layers.Count; ++i)
                    box.Layers[i].Rotation = (Rotation)(((int)box.Layers[i].Rotation + 1) % 4);
            }, "Ctrl+R"),
            new Separator(), Radio("Hardware decoding: off (CPU)", true, () => box.HardwareDecoding = HardwareDecoding.Off, hwGroup),
            Radio("Hardware decoding: automatic (GPU)", false, () => box.HardwareDecoding = HardwareDecoding.Auto, hwGroup)));
        menu.Items.Add(Sub("V_iew",
            Item("_Fullscreen", () => box.Fullscreen = !box.Fullscreen, "F11"), Item("Fit", box.Zoom.ZoomFit, "Ctrl+D0"),
            Item("Original size", box.Zoom.ZoomOriginal, "Ctrl+D1"), new Separator(),
            Radio("Built-in control panel", true, () => SetOwnPanel(false), panelGroup),
            Radio("Own control panel (WPF controls)", false, () => SetOwnPanel(true), panelGroup),
            Toggle("Timeline preview on hover", true, on => cp.HoverPreview = on), Toggle("Minimap", false, on => box.Minimap.Visible = on)));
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
        if (args.Length == 2 && args[0] == "--selftest")
            return SelfTest(args[1]);
        var player = new Player();
        player.Loaded += (_, _) => player.AddFiles(args, true);
        return app.Run(player);
    }

    // Check on Windows: plays the file, uses the panels, ranges, speed and effects (window off screen).
    static int SelfTest(string file)
    {
        int failures = 0;
        void Check(bool ok, string what)
        {
            if (ok) return;
            Console.WriteLine($"FAILED: {what}");
            ++failures;
        }
        void Wait(int ms)
        {
            var end = DateTime.UtcNow.AddMilliseconds(ms);
            while (DateTime.UtcNow < end)
            {
                var frame = new DispatcherFrame();
                Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background, () => frame.Continue = false);
                Dispatcher.PushFrame(frame);
                Thread.Sleep(5);
            }
        }
        var p = new Player { Left = -10000, Top = -10000, ShowInTaskbar = false };
        p.Show();
        var box = p.Box;
        var cp = box.ControlPanel;
        p.AddFiles(new[] { file, file }, true);
        Check(box.Layers.Count == 1 && box.Layers[0].IsMedia, "the file loads as media");
        Wait(300);
        double d = cp.Duration;
        Check(d > 0, "duration known");
        cp.Pause();
        cp.CurrentTime = 0.3 * d;
        Wait(100);
        cp.MarkTimeRangeStart();
        cp.CurrentTime = 0.6 * d;
        Wait(100);
        cp.MarkTimeRangeEnd();
        Check(cp.SelectedTimeRange == 0, "a time range was made and selected");
        cp.Speed = 2.0;
        p.SetOwnPanel(true);
        Wait(100);
        Check(p.Panel != null, "the own panel was made");
        p.SetOwnPanel(false);
        p.SetEffect(nameof(Adjustments.Brightness), 0.1);
        p.SetEffect(nameof(Adjustments.Shadows), 0.3);
        Check(Math.Abs(box.Layers[0].Adjustments.Brightness - 0.1) < 1e-9, "effects reach the layer");
        cp.ClearTimeRanges();
        cp.CurrentTime = 0;
        cp.Play();
        Wait(300);
        int before = p.Current;
        p.PlaylistStep(+1, false);
        Check(box.Layers.Count == 1 && p.Current == (before + 1) % 2, "the next playlist entry plays");
        Check(Math.Abs(box.Layers[0].Adjustments.Shadows - 0.3) < 1e-9, "effects stay for the next entry");
        // a second file as a layer that starts later: the timeline gets longer by that
        cp.Pause();
        double alone = cp.Duration;
        p.AddLayers(new[] { file });
        Check(box.Layers.Count == 2 && p.Layers.Items().Count == 2 && p.LayerList.SelectedIndex == 0, "added as the top layer");
        p.DelayEdit.Text = "0.5";
        Check(Math.Abs(box.Layers[1].Delay - 0.5) < 1e-9, "the delay edit reaches the layer");
        Check(Math.Abs(cp.Duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
        p.OpacityEdit.Value = 50;
        Check(Math.Abs(box.Layers[1].Opacity - 0.5) < 1e-9, "the opacity reaches the layer");
        p.RemoveSelectedLayer();
        Check(box.Layers.Count == 1 && Math.Abs(cp.Duration - alone) < 0.05, "removed again");
        Console.WriteLine(failures == 0 ? "media player self test: OK" : $"media player self test: {failures} failure(s)");
        p.Close();
        return failures == 0 ? 0 : 1;
    }
}
