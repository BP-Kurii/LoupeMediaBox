// LoupeMediaBox demo: a media player like VLC, in C# with Avalonia (Windows and Linux).
//
// Playlist (right, drag & drop, double click), more files at once as layers with a start
// delay each (below the playlist), the built-in control panel or an own one made of Avalonia
// controls, time ranges, speed, volume, fullscreen, the enhanced still
// frame and the layer effects. Everything goes through the public API (control.Box).
//
//   lmb_demo_mediaplayer_avalonia [files...]
//   lmb_demo_mediaplayer_avalonia --selftest file     (headless Avalonia, no window)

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

namespace Lmb.Demo.MediaPlayer;

public sealed class App : Application
{
    public override void Initialize() => Styles.Add(new FluentTheme());

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            var player = new Player();
            desktop.MainWindow = player;
            player.AddFiles(desktop.Args ?? Array.Empty<string>(), true);
        }
        base.OnFrameworkInitializationCompleted();
    }
}

/// <summary>An own control panel of Avalonia controls; it drives Box.ControlPanel like the built-in one.</summary>
public sealed class OwnPanel : Border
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
        Background = new SolidColorBrush(AColor.FromRgb(30, 32, 36));
        Padding = new Thickness(8, 4);
        var cp = box.ControlPanel;
        var row = new DockPanel { LastChildFill = true };
        Button B(string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(2, 0) };
            b.Click += (_, _) => a();
            return b;
        }
        play = B("Play", cp.TogglePlay);
        var left = new StackPanel { Orientation = Orientation.Horizontal };
        left.Children.Add(play);
        left.Children.Add(B("Stop", cp.Stop));
        left.Children.Add(B("|<", cp.PrevFrame));
        left.Children.Add(B(">|", cp.NextFrame));
        DockPanel.SetDock(left, ADock.Left);
        row.Children.Add(left);
        var right = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
        label = new TextBlock { Foreground = Brushes.White, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(6, 0) };
        right.Children.Add(label);
        var speed = new ComboBox { ItemsSource = new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0 }, SelectedIndex = 3 };
        speed.SelectionChanged += (_, _) => { if (speed.SelectedItem is double s) cp.Speed = s; };
        right.Children.Add(speed);
        repeat = new CheckBox { Content = "Repeat", Foreground = Brushes.White, Margin = new Thickness(6, 0) };
        repeat.IsCheckedChanged += (_, _) => { if (!updating) cp.Repeat = repeat.IsChecked == true; };
        right.Children.Add(repeat);
        right.Children.Add(B("Mute", () => cp.Muted = !cp.Muted));
        volume = new Slider { Minimum = 0, Maximum = 100, Width = 100 };
        volume.ValueChanged += (_, e) => { if (!updating) cp.Volume = e.NewValue; };
        right.Children.Add(volume);
        right.Children.Add(B("Full", () => box.Fullscreen = !box.Fullscreen));
        DockPanel.SetDock(right, ADock.Right);
        row.Children.Add(right);
        time = new Slider { Minimum = 0, Maximum = 10000, Margin = new Thickness(8, 0) };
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
        volume.IsVisible = cp.HasAudio;
        updating = false;
    }
}

public sealed class Player : Window
{
    public readonly LoupeMediaBoxControl View = new();
    public readonly ListBox List = new();
    private readonly List<string> files = new();
    private readonly TextBlock status = new() { Margin = new Thickness(6, 2) };
    private readonly CheckBox loopList = new() { Content = "Loop the playlist" };
    public OwnPanel? Panel;
    public int Current = -1;
    private readonly Dictionary<string, double> effects = new();
    public readonly MediaLayers Layers;
    public readonly ListBox LayerList = new() { Height = 120 };
    public readonly TextBox DelayEdit = new() { Width = 80 };
    public readonly Slider OpacityEdit = new() { Minimum = 0, Maximum = 100, Width = 120 };
    private readonly CheckBox visibleCheck = new() { Content = "Visible" };
    private readonly Button removeLayerButton = new() { Content = "Remove" };
    private bool showing;

    // (label, property, minimum, maximum, default): the effects window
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
        Height = 680;
        var box = Box;
        box.Zoom.AutoFit = true;
        box.ControlPanel.HoverPreview = true;
        box.DoubleClickAction = DoubleClickAction.Fullscreen;
        box.FullscreenHideCursor = true;
        box.MediaEnd += (_, _) => Dispatcher.UIThread.Post(() => PlaylistStep(+1, true));
        box.MediaLoaded += (_, _) => Refresh();
        box.MediaError += (_, e) => status.Text = e.Text;
        box.TimeUpdate += (_, _) => Refresh();
        box.Play += (_, _) => Refresh();
        box.Pause += (_, _) => Refresh();
        Layers = new MediaLayers(box, ApplyEffects);

        var root = new DockPanel();
        var menu = BuildMenu();
        DockPanel.SetDock(menu, ADock.Top);
        root.Children.Add(menu);
        DockPanel.SetDock(status, ADock.Bottom);
        root.Children.Add(status);
        var side = new DockPanel { Width = 260, Margin = new Thickness(4) };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal };
        Button B(string text, Action a)
        {
            var b = new Button { Content = text, Margin = new Thickness(0, 2, 4, 2) };
            b.Click += (_, _) => a();
            return b;
        }
        buttons.Children.Add(B("Add…", async () => AddFiles(await PickFiles("Add to playlist"), false)));
        buttons.Children.Add(B("Remove", RemoveSelected));
        buttons.Children.Add(B("Clear", ClearPlaylist));
        DockPanel.SetDock(loopList, ADock.Bottom);
        side.Children.Add(loopList);
        DockPanel.SetDock(buttons, ADock.Bottom);
        side.Children.Add(buttons);
        List.DoubleTapped += (_, _) => PlayItem(List.SelectedIndex);
        var layers = BuildLayers(B);
        DockPanel.SetDock(layers, ADock.Bottom);
        side.Children.Add(layers);
        side.Children.Add(List);
        DockPanel.SetDock(side, ADock.Right);
        root.Children.Add(side);
        root.Children.Add(View);
        Content = root;
        DragDrop.SetAllowDrop(this, true);
        AddHandler(DragDrop.DropEvent, (_, e) =>
        {
            var dropped = e.Data.GetFiles()?.Select(f => f.TryGetLocalPath()).OfType<string>().ToArray() ?? Array.Empty<string>();
            AddFiles(dropped, box.Layers.Count == 0);
        });
    }

    // ---- playlist ----
    public void AddFiles(IEnumerable<string> add, bool playFirst)
    {
        int first = files.Count;
        foreach (var f in add)
            files.Add(f);
        List.ItemsSource = files.Select(Path.GetFileName).ToList();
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
        layer.Name = Path.GetFileName(files[row]);
        bool loaded = layer.Load(files[row]);
        RefreshLayers();
        if (!loaded)
            return false; // (the box shows the error)
        ApplyEffects(layer);
        box.Zoom.ZoomFit();
        box.ControlPanel.Play();
        Title = $"{Path.GetFileName(files[row])} - LoupeMediaBox Media Player";
        Refresh();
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
        List.ItemsSource = files.Select(Path.GetFileName).ToList();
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
        List.ItemsSource = new List<string>();
        Current = -1;
        Box.Layers.Clear();
        RefreshLayers();
    }

    // ---- layers: more files at once, each with a start delay ----
    private Control BuildLayers(Func<string, Action, Button> button)
    {
        var panel = new StackPanel { Margin = new Thickness(0, 8, 0, 0) };
        panel.Children.Add(new TextBlock { Text = "Layers (top first)" });
        LayerList.SelectionChanged += (_, _) => ShowLayer();
        panel.Children.Add(LayerList);
        StackPanel Row(string label, Control c)
        {
            var r = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 2) };
            r.Children.Add(new TextBlock { Text = label, Width = 100, VerticalAlignment = VerticalAlignment.Center });
            r.Children.Add(c);
            return r;
        }
        DelayEdit.TextChanged += (_, _) =>
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l && MediaLayers.ParseDelay(DelayEdit.Text ?? "", out double d))
            {
                l.Delay = d;
                UpdateLayerItems();
                Refresh();
            }
        };
        panel.Children.Add(Row("Starts after (s)", DelayEdit));
        OpacityEdit.ValueChanged += (_, e) => { if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l) l.Opacity = e.NewValue / 100.0; };
        panel.Children.Add(Row("Opacity (%)", OpacityEdit));
        visibleCheck.IsCheckedChanged += (_, _) =>
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l)
            {
                l.Visible = visibleCheck.IsChecked == true;
                UpdateLayerItems();
            }
        };
        panel.Children.Add(visibleCheck);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal };
        buttons.Children.Add(button("Add as layer…", async () => AddLayers(await PickFiles("Add as layer"))));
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
        Refresh();
    }

    public void RemoveSelectedLayer()
    {
        Layers.Remove(LayerList.SelectedIndex);
        RefreshLayers();
        Refresh();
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
        foreach (var c in new Control[] { DelayEdit, OpacityEdit, visibleCheck, removeLayerButton })
            c.IsEnabled = l != null;
        if (l == null)
            return;
        showing = true;
        DelayEdit.Text = l.Delay.ToString("0.##", System.Globalization.CultureInfo.InvariantCulture);
        OpacityEdit.Value = Math.Round(l.Opacity * 100);
        visibleCheck.IsChecked = l.Visible;
        showing = false;
    }

    private async Task<IEnumerable<string>> PickFiles(string title)
    {
        var picked = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { Title = title, AllowMultiple = true });
        return picked.Select(f => f.TryGetLocalPath()).OfType<string>();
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
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), Margin = new Thickness(8) };
        var sliders = new List<(Slider, double)>();
        foreach (var (label, name, min, max, def) in Effects)
        {
            grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            var text = new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
            var s = new Slider { Minimum = min, Maximum = max, Value = effects.GetValueOrDefault(name, def), Width = 260 };
            s.ValueChanged += (_, e) => SetEffect(name, e.NewValue);
            Grid.SetRow(text, grid.RowDefinitions.Count - 1);
            Grid.SetRow(s, grid.RowDefinitions.Count - 1);
            Grid.SetColumn(s, 1);
            grid.Children.Add(text);
            grid.Children.Add(s);
            sliders.Add((s, def));
        }
        var reset = new Button { Content = "Reset", Margin = new Thickness(0, 8, 0, 0) };
        reset.Click += (_, _) => { foreach (var (s, def) in sliders) s.Value = def; };
        grid.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        Grid.SetRow(reset, grid.RowDefinitions.Count - 1);
        grid.Children.Add(reset);
        new Window { Title = "Effects", Content = grid, SizeToContent = SizeToContent.WidthAndHeight }.Show(this);
    }

    private void Refresh()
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
            if (key != null)
                m.InputGesture = KeyGesture.Parse(key);
            m.Click += (_, _) => a();
            if (key != null)
                KeyBindings.Add(new KeyBinding { Gesture = KeyGesture.Parse(key), Command = new Relay(a) });
            return m;
        }
        MenuItem Toggle(string header, bool on, Action<bool> a)
        {
            var m = new MenuItem { Header = header, ToggleType = MenuItemToggleType.CheckBox, IsChecked = on };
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
        var speeds = new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0 }
                         .Select(s => (object)new MenuItem { Header = $"{s:g}x", ToggleType = MenuItemToggleType.Radio, GroupName = "speed", IsChecked = s == 1.0 })
                         .ToArray();
        foreach (MenuItem m in speeds)
            m.Click += (_, _) => cp.Speed = double.Parse(((string)m.Header!).TrimEnd('x'), System.Globalization.CultureInfo.InvariantCulture);
        var menu = new Menu();
        menu.Items.Add(Sub("_Media",
            Item("_Open…", async () => { var f = (await PickFiles("Open")).ToList(); if (f.Count > 0) { ClearPlaylist(); AddFiles(f, true); } }, "Ctrl+O"),
            Item("_Add to playlist…", async () => AddFiles(await PickFiles("Add to playlist"), false)),
            Item("Add as _layer…", async () => AddLayers(await PickFiles("Add as layer")), "Ctrl+L"),
            Item("Save _frame as…", async () =>
            {
                var file = await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions { SuggestedFileName = "frame.png" });
                if (file?.TryGetLocalPath() is string path)
                    try { box.Save(path); } catch (IOException e) { status.Text = e.Message; }
            }, "Ctrl+S"),
            new Separator(), Item("_Quit", Close)));
        menu.Items.Add(Sub("_Playback",
            Item("Play / pause", cp.TogglePlay), Item("Stop", cp.Stop), Item("Next frame", cp.NextFrame), Item("Previous frame", cp.PrevFrame),
            new Separator(), Item("Next in playlist", () => PlaylistStep(+1, false), "Ctrl+PageDown"),
            Item("Previous in playlist", () => PlaylistStep(-1, false), "Ctrl+PageUp"), new Separator(),
            Sub("_Speed", speeds), Toggle("_Repeat", false, on => cp.Repeat = on),
            Toggle("Start playing when loaded", true, on => cp.AutoPlay = on)));
        menu.Items.Add(Sub("_Time ranges",
            Item("Mark start (I)", () => cp.MarkTimeRangeStart()), Item("Mark end (O)", () => cp.MarkTimeRangeEnd()),
            Item("Select next (PgDown)", () => cp.SelectNextTimeRange()), Item("Select previous (PgUp)", () => cp.SelectPrevTimeRange()),
            Item("Delete selected (Del)", () => cp.RemoveSelectedTimeRange()), Item("Clear all", cp.ClearTimeRanges), new Separator(),
            Toggle("Play the selected range only", false, on => cp.PlaySelectedTimeRangeOnly = on),
            Toggle("Time ranges enabled", true, on => cp.TimeRangesEnabled = on)));
        menu.Items.Add(Sub("_Audio",
            Toggle("_Mute", false, on => cp.Muted = on), Item("Volume up", () => cp.Volume = Math.Min(100, cp.Volume + 10), "Ctrl+Up"),
            Item("Volume down", () => cp.Volume = Math.Max(0, cp.Volume - 10), "Ctrl+Down")));
        var hwOff = new MenuItem { Header = "Hardware decoding: off (CPU)", ToggleType = MenuItemToggleType.Radio, GroupName = "hw", IsChecked = true };
        hwOff.Click += (_, _) => box.HardwareDecoding = HardwareDecoding.Off;
        var hwAuto = new MenuItem { Header = "Hardware decoding: automatic (GPU)", ToggleType = MenuItemToggleType.Radio, GroupName = "hw" };
        hwAuto.Click += (_, _) => box.HardwareDecoding = HardwareDecoding.Auto;
        menu.Items.Add(Sub("_Video",
            Toggle("Enhanced _still frame (paused)", true, on => cp.StillEnhancement = on), Item("_Effects…", ShowEffects, "Ctrl+E"),
            Item("Rotate 90°", () =>
            {
                for (int i = 0; i < box.Layers.Count; ++i)
                    box.Layers[i].Rotation = (Rotation)(((int)box.Layers[i].Rotation + 1) % 4);
            }, "Ctrl+R"),
            new Separator(), hwOff, hwAuto));
        var builtin = new MenuItem { Header = "Built-in control panel", ToggleType = MenuItemToggleType.Radio, GroupName = "panel", IsChecked = true };
        builtin.Click += (_, _) => SetOwnPanel(false);
        var own = new MenuItem { Header = "Own control panel (Avalonia controls)", ToggleType = MenuItemToggleType.Radio, GroupName = "panel" };
        own.Click += (_, _) => SetOwnPanel(true);
        menu.Items.Add(Sub("V_iew",
            Item("_Fullscreen", () => box.Fullscreen = !box.Fullscreen, "F11"), Item("Fit", box.Zoom.ZoomFit, "Ctrl+D0"),
            Item("Original size", box.Zoom.ZoomOriginal, "Ctrl+D1"), new Separator(), builtin, own,
            Toggle("Timeline preview on hover", true, on => cp.HoverPreview = on), Toggle("Minimap", false, on => box.Minimap.Visible = on)));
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
            return SelfTest(args[1]);
        return AppBuilder.Configure<App>().UsePlatformDetect().StartWithClassicDesktopLifetime(args);
    }

    // Headless check for CTest: plays the file, uses the panels, ranges, speed and effects.
    static int SelfTest(string file)
    {
        if (Library.FfmpegVersion == "")
        {
            Console.WriteLine("SKIPPED: no FFmpeg, the test video can't play");
            return 77;
        }
        AppBuilder.Configure<App>().UseHeadless(new AvaloniaHeadlessPlatformOptions()).SetupWithoutStarting();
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
                Dispatcher.UIThread.RunJobs();
                Thread.Sleep(5);
            }
        }
        var p = new Player();
        p.Show();
        Wait(50);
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
        cp.ClearTimeRanges(); // (else the end of the range ends the file: the playlist moves on by itself)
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
        Wait(20); // (Avalonia raises TextChanged from the dispatcher)
        Check(Math.Abs(box.Layers[1].Delay - 0.5) < 1e-9, "the delay edit reaches the layer");
        Check(Math.Abs(cp.Duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
        Check(p.Layers.Items()[0].Contains("+0.5 s"), "the list shows the delay");
        p.OpacityEdit.Value = 50;
        Check(Math.Abs(box.Layers[1].Opacity - 0.5) < 1e-9, "the opacity reaches the layer");
        Wait(50);
        p.RemoveSelectedLayer();
        Check(box.Layers.Count == 1 && Math.Abs(cp.Duration - alone) < 0.05, "removed again");
        Console.WriteLine(failures == 0 ? "media player self test: OK" : $"media player self test: {failures} failure(s)");
        p.Close();
        p.View.Dispose();
        return failures == 0 ? 0 : 1;
    }
}
