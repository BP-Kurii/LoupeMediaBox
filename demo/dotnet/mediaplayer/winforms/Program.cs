// LoupeMediaBox demo: a media player like VLC, in C# with Windows Forms.
//
// Playlist (right, drag & drop from Explorer, double click), more files at once as layers
// with a start delay each (below the playlist), the built-in control panel or an own one made
// of WinForms controls, time ranges, speed, volume, fullscreen, the
// enhanced still frame and the layer effects. Everything goes through the public API
// (control.Box).
//
//   lmb_demo_mediaplayer_winforms.exe [files...]
//   lmb_demo_mediaplayer_winforms.exe --selftest file     (hidden window)

using System.Globalization;
using Lmb;
using Lmb.WinForms;

namespace Lmb.Demo.MediaPlayer;

/// <summary>An own control panel of WinForms controls; it drives Box.ControlPanel like the built-in one.</summary>
sealed class OwnPanel : Panel
{
    private readonly LoupeMediaBox box;
    private readonly Button play;
    private readonly TrackBar time, volume;
    private readonly Label label;
    private readonly CheckBox repeat;
    private bool updating;

    public OwnPanel(LoupeMediaBox box)
    {
        this.box = box;
        Height = 40;
        BackColor = System.Drawing.Color.FromArgb(30, 32, 36);
        ForeColor = System.Drawing.Color.White;
        var cp = box.ControlPanel;
        var row = new FlowLayoutPanel { Dock = DockStyle.Fill, WrapContents = false, Padding = new Padding(4) };
        Button B(string text, Action a)
        {
            var b = new Button { Text = text, AutoSize = true, FlatStyle = FlatStyle.Flat };
            b.Click += (_, _) => a();
            row.Controls.Add(b);
            return b;
        }
        play = B("Play", cp.TogglePlay);
        B("Stop", cp.Stop);
        B("|<", cp.PrevFrame);
        B(">|", cp.NextFrame);
        time = new TrackBar { Minimum = 0, Maximum = 10000, TickStyle = TickStyle.None, Width = 300 };
        time.Scroll += (_, _) => { if (!updating) cp.CurrentTime = time.Value / 10000.0 * cp.Duration; };
        row.Controls.Add(time);
        label = new Label { AutoSize = true, Padding = new Padding(0, 6, 0, 0) };
        row.Controls.Add(label);
        var speed = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 60 };
        foreach (var s in new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0 })
            speed.Items.Add(s.ToString(CultureInfo.InvariantCulture) + "x");
        speed.SelectedIndex = 3;
        speed.SelectedIndexChanged += (_, _) => cp.Speed = double.Parse(((string)speed.SelectedItem!).TrimEnd('x'), CultureInfo.InvariantCulture);
        row.Controls.Add(speed);
        repeat = new CheckBox { Text = "Repeat", AutoSize = true };
        repeat.CheckedChanged += (_, _) => { if (!updating) cp.Repeat = repeat.Checked; };
        row.Controls.Add(repeat);
        B("Mute", () => cp.Muted = !cp.Muted);
        volume = new TrackBar { Minimum = 0, Maximum = 100, TickStyle = TickStyle.None, Width = 100 };
        volume.Scroll += (_, _) => { if (!updating) cp.Volume = volume.Value; };
        row.Controls.Add(volume);
        B("Full", () => box.Fullscreen = !box.Fullscreen);
        Controls.Add(row);
        Refresh2();
    }

    public void Refresh2()
    {
        var cp = box.ControlPanel;
        updating = true;
        play.Text = cp.IsPlaying ? "Pause" : "Play";
        double d = cp.Duration;
        time.Value = d > 0 ? Math.Clamp((int)(cp.CurrentTime / d * 10000), 0, 10000) : 0;
        label.Text = $"{Player.FormatTime(cp.CurrentTime)} / {Player.FormatTime(d)}";
        repeat.Checked = cp.Repeat;
        volume.Value = Math.Clamp((int)cp.Volume, 0, 100);
        volume.Visible = cp.HasAudio;
        updating = false;
    }
}

sealed class Player : Form
{
    public readonly LoupeMediaBoxControl View = new() { Dock = DockStyle.Fill };
    public readonly ListBox List = new() { Dock = DockStyle.Fill, IntegralHeight = false };
    private readonly List<string> files = new();
    private readonly ToolStripStatusLabel status = new();
    private readonly CheckBox loopList = new() { Text = "Loop the playlist", Dock = DockStyle.Bottom };
    public OwnPanel? Panel;
    public int Current = -1;
    public AdjustmentValues Effects = new();
    public readonly MediaLayers Layers;
    public readonly ListBox LayerList = new() { Dock = DockStyle.Fill, IntegralHeight = false };
    public readonly TextBox DelayEdit = new() { Width = 80 };
    public readonly TrackBar OpacityEdit = new() { Minimum = 0, Maximum = 100, TickStyle = TickStyle.None, Width = 130 };
    private readonly CheckBox visibleCheck = new() { Text = "Visible", AutoSize = true };
    private readonly Button removeLayerButton = new() { Text = "Remove", AutoSize = true };
    private bool showing;

    /// <summary>The effect values applied to every file (a copy of the layer settings that matter here).</summary>
    public sealed class AdjustmentValues
    {
        public readonly Dictionary<string, double> Values = new();
        public void ApplyTo(Layer layer)
        {
            foreach (var (name, value) in Values)
                typeof(Adjustments).GetProperty(name)!.SetValue(layer.Adjustments, value);
        }
    }

    private static readonly (string Label, string Name, double Min, double Max, double Def)[] EffectList =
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
        Text = "LoupeMediaBox Media Player";
        Width = 1100;
        Height = 700;
        AllowDrop = true;
        var box = Box;
        box.Zoom.AutoFit = true;
        box.ControlPanel.HoverPreview = true;
        box.DoubleClickAction = DoubleClickAction.Fullscreen;
        box.FullscreenHideCursor = true;
        box.MediaEnd += (_, _) => BeginInvoke(() => PlaylistStep(+1, true));
        box.MediaLoaded += (_, _) => RefreshAll();
        box.MediaError += (_, e) => status.Text = e.Text;
        box.TimeUpdate += (_, _) => RefreshAll();
        box.Play += (_, _) => RefreshAll();
        box.Pause += (_, _) => RefreshAll();
        Layers = new MediaLayers(box, l => Effects.ApplyTo(l));

        var split = new SplitContainer { Dock = DockStyle.Fill, FixedPanel = FixedPanel.Panel2 };
        split.Panel1.Controls.Add(View);
        var buttons = new FlowLayoutPanel { Dock = DockStyle.Bottom, AutoSize = true };
        Button B(string text, Action a)
        {
            var b = new Button { Text = text, AutoSize = true };
            b.Click += (_, _) => a();
            buttons.Controls.Add(b);
            return b;
        }
        B("Add…", () => AddFiles(PickFiles("Add to playlist"), false));
        B("Remove", RemoveSelected);
        B("Clear", ClearPlaylist);
        List.DoubleClick += (_, _) => PlayItem(List.SelectedIndex);
        split.Panel2.Controls.Add(List);
        split.Panel2.Controls.Add(buttons);
        split.Panel2.Controls.Add(loopList);
        split.Panel2.Controls.Add(BuildLayers()); // (added last: docked first, at the very bottom)
        Controls.Add(split);
        var strip = new StatusStrip();
        strip.Items.Add(status);
        Controls.Add(strip);
        MainMenuStrip = BuildMenu();
        Controls.Add(MainMenuStrip);
        Load += (_, _) => split.SplitterDistance = Math.Max(100, split.Width - 260);
        DragEnter += (_, e) => { if (e.Data?.GetDataPresent(DataFormats.FileDrop) == true) e.Effect = DragDropEffects.Copy; };
        DragDrop += (_, e) => AddFiles((string[]?)e.Data?.GetData(DataFormats.FileDrop) ?? Array.Empty<string>(), box.Layers.Count == 0);
    }

    // ---- playlist ----
    public void AddFiles(IEnumerable<string> add, bool playFirst)
    {
        int first = files.Count;
        foreach (var f in add)
        {
            files.Add(f);
            List.Items.Add(Path.GetFileName(f));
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
        layer.Name = Path.GetFileName(files[row]);
        bool loaded = layer.Load(files[row]);
        RefreshLayers();
        if (!loaded)
            return false; // (the box shows the error)
        Effects.ApplyTo(layer);
        box.Zoom.ZoomFit();
        box.ControlPanel.Play();
        Text = $"{Path.GetFileName(files[row])} - LoupeMediaBox Media Player";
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
            if (atEnd && !loopList.Checked)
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
    private Control BuildLayers()
    {
        var panel = new Panel { Dock = DockStyle.Bottom, Height = 260, Padding = new Padding(0, 8, 0, 0) };
        var form = new TableLayoutPanel { Dock = DockStyle.Bottom, ColumnCount = 2, AutoSize = true };
        form.Controls.Add(new Label { Text = "Starts after (s)", AutoSize = true, Anchor = AnchorStyles.Left }, 0, 0);
        form.Controls.Add(DelayEdit, 1, 0);
        form.Controls.Add(new Label { Text = "Opacity", AutoSize = true, Anchor = AnchorStyles.Left }, 0, 1);
        form.Controls.Add(OpacityEdit, 1, 1);
        form.Controls.Add(visibleCheck, 1, 2);
        var buttons = new FlowLayoutPanel { Dock = DockStyle.Bottom, AutoSize = true };
        var add = new Button { Text = "Add as layer…", AutoSize = true };
        add.Click += (_, _) => AddLayers(PickFiles("Add as layer"));
        buttons.Controls.Add(add);
        removeLayerButton.Click += (_, _) => RemoveSelectedLayer();
        buttons.Controls.Add(removeLayerButton);
        LayerList.SelectedIndexChanged += (_, _) => ShowLayer();
        DelayEdit.TextChanged += (_, _) =>
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l && MediaLayers.ParseDelay(DelayEdit.Text, out double d))
            {
                l.Delay = d;
                UpdateLayerItems();
                RefreshAll();
            }
        };
        OpacityEdit.ValueChanged += (_, _) => { if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l) l.Opacity = OpacityEdit.Value / 100.0; };
        visibleCheck.CheckedChanged += (_, _) =>
        {
            if (!showing && Layers.At(LayerList.SelectedIndex) is Layer l)
            {
                l.Visible = visibleCheck.Checked;
                UpdateLayerItems();
            }
        };
        panel.Controls.Add(LayerList);
        panel.Controls.Add(new Label { Text = "Layers (top first)", Dock = DockStyle.Top, AutoSize = true });
        panel.Controls.Add(form);
        panel.Controls.Add(buttons);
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
        showing = true;
        LayerList.Items.Clear();
        foreach (var item in Layers.Items())
            LayerList.Items.Add(item);
        LayerList.SelectedIndex = Math.Min(row < 0 && Layers.Count > 0 ? 0 : row, Layers.Count - 1);
        showing = false;
        ShowLayer();
    }

    // the list texts only (the selection and the editors stay)
    private void UpdateLayerItems()
    {
        showing = true;
        var items = Layers.Items();
        for (int i = 0; i < items.Count && i < LayerList.Items.Count; ++i)
            if ((string)LayerList.Items[i] != items[i])
                LayerList.Items[i] = items[i];
        showing = false;
    }

    private void ShowLayer() // the selected layer's settings into the editors
    {
        if (showing)
            return;
        var l = Layers.At(LayerList.SelectedIndex);
        foreach (var c in new Control[] { DelayEdit, OpacityEdit, visibleCheck, removeLayerButton })
            c.Enabled = l != null;
        if (l == null)
            return;
        showing = true;
        DelayEdit.Text = l.Delay.ToString("0.##", CultureInfo.InvariantCulture);
        OpacityEdit.Value = (int)Math.Round(l.Opacity * 100);
        visibleCheck.Checked = l.Visible;
        showing = false;
    }

    private string[] PickFiles(string title)
    {
        using var dlg = new OpenFileDialog { Title = title, Multiselect = true };
        return dlg.ShowDialog(this) == DialogResult.OK ? dlg.FileNames : Array.Empty<string>();
    }

    // ---- panels and effects ----
    public void SetOwnPanel(bool own)
    {
        Panel = own ? new OwnPanel(Box) : null;
        View.SetCustomControlPanel(Panel);
    }

    public void SetEffect(string name, double value)
    {
        Effects.Values[name] = value;
        for (int i = 0; i < Box.Layers.Count; ++i)
            Effects.ApplyTo(Box.Layers[i]);
    }

    public void ShowEffects()
    {
        var form = new Form { Text = "Effects", AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, FormBorderStyle = FormBorderStyle.FixedToolWindow };
        var table = new TableLayoutPanel { ColumnCount = 2, AutoSize = true, Dock = DockStyle.Fill, Padding = new Padding(8) };
        var bars = new List<(TrackBar, double, double, double)>();
        foreach (var (label, name, min, max, def) in EffectList)
        {
            table.Controls.Add(new Label { Text = label, AutoSize = true, Anchor = AnchorStyles.Left });
            var bar = new TrackBar { Minimum = 0, Maximum = 1000, TickStyle = TickStyle.None, Width = 260 };
            bar.Value = (int)Math.Round((Effects.Values.GetValueOrDefault(name, def) - min) / (max - min) * 1000);
            bar.Scroll += (_, _) => SetEffect(name, min + (max - min) * bar.Value / 1000.0);
            table.Controls.Add(bar);
            bars.Add((bar, min, max, def));
        }
        var reset = new Button { Text = "Reset", AutoSize = true };
        reset.Click += (_, _) =>
        {
            int i = 0;
            foreach (var (bar, min, max, def) in bars)
            {
                bar.Value = (int)Math.Round((def - min) / (max - min) * 1000);
                SetEffect(EffectList[i++].Name, def);
            }
        };
        table.Controls.Add(reset);
        form.Controls.Add(table);
        form.Show(this);
    }

    private void RefreshAll()
    {
        Panel?.Refresh2();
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
    private MenuStrip BuildMenu()
    {
        var box = Box;
        var cp = box.ControlPanel;
        ToolStripMenuItem Item(string text, Action a, Keys keys = Keys.None)
        {
            var m = new ToolStripMenuItem(text) { ShortcutKeys = keys };
            m.Click += (_, _) => a();
            return m;
        }
        ToolStripMenuItem Toggle(string text, bool on, Action<bool> a)
        {
            var m = new ToolStripMenuItem(text) { CheckOnClick = true, Checked = on };
            m.CheckedChanged += (_, _) => a(m.Checked);
            return m;
        }
        ToolStripMenuItem Sub(string text, params ToolStripItem[] items)
        {
            var m = new ToolStripMenuItem(text);
            m.DropDownItems.AddRange(items);
            return m;
        }
        ToolStripMenuItem Radio(string text, bool on, Action a, List<ToolStripMenuItem> group)
        {
            var m = new ToolStripMenuItem(text) { Checked = on };
            m.Click += (_, _) =>
            {
                foreach (var g in group)
                    g.Checked = g == m;
                a();
            };
            group.Add(m);
            return m;
        }
        var speedGroup = new List<ToolStripMenuItem>();
        var speeds = new[] { 0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0 }
                         .Select(s => (ToolStripItem)Radio(s.ToString(CultureInfo.InvariantCulture) + "x", s == 1.0, () => cp.Speed = s, speedGroup)).ToArray();
        var hwGroup = new List<ToolStripMenuItem>();
        var panelGroup = new List<ToolStripMenuItem>();
        var menu = new MenuStrip();
        menu.Items.Add(Sub("&Media",
            Item("&Open…", () => { var f = PickFiles("Open"); if (f.Length > 0) { ClearPlaylist(); AddFiles(f, true); } }, Keys.Control | Keys.O),
            Item("&Add to playlist…", () => AddFiles(PickFiles("Add to playlist"), false)),
            Item("Add as &layer…", () => AddLayers(PickFiles("Add as layer")), Keys.Control | Keys.L),
            Item("Save &frame as…", () =>
            {
                using var dlg = new SaveFileDialog { FileName = "frame.png" };
                if (dlg.ShowDialog(this) == DialogResult.OK)
                    try { box.Save(dlg.FileName); } catch (IOException e) { status.Text = e.Message; }
            }, Keys.Control | Keys.S),
            new ToolStripSeparator(), Item("&Quit", Close)));
        menu.Items.Add(Sub("&Playback",
            Item("Play / pause", cp.TogglePlay), Item("Stop", cp.Stop), Item("Next frame", cp.NextFrame), Item("Previous frame", cp.PrevFrame),
            new ToolStripSeparator(), Item("Next in playlist", () => PlaylistStep(+1, false), Keys.Control | Keys.PageDown),
            Item("Previous in playlist", () => PlaylistStep(-1, false), Keys.Control | Keys.PageUp), new ToolStripSeparator(),
            Sub("&Speed", speeds), Toggle("&Repeat", false, on => cp.Repeat = on), Toggle("Start playing when loaded", true, on => cp.AutoPlay = on)));
        menu.Items.Add(Sub("&Time ranges",
            Item("Mark start (I)", () => cp.MarkTimeRangeStart()), Item("Mark end (O)", () => cp.MarkTimeRangeEnd()),
            Item("Select next (PgDn)", () => cp.SelectNextTimeRange()), Item("Select previous (PgUp)", () => cp.SelectPrevTimeRange()),
            Item("Delete selected (Del)", () => cp.RemoveSelectedTimeRange()), Item("Clear all", cp.ClearTimeRanges), new ToolStripSeparator(),
            Toggle("Play the selected range only", false, on => cp.PlaySelectedTimeRangeOnly = on),
            Toggle("Time ranges enabled", true, on => cp.TimeRangesEnabled = on)));
        menu.Items.Add(Sub("&Audio",
            Toggle("&Mute", false, on => cp.Muted = on), Item("Volume up", () => cp.Volume = Math.Min(100, cp.Volume + 10), Keys.Control | Keys.Up),
            Item("Volume down", () => cp.Volume = Math.Max(0, cp.Volume - 10), Keys.Control | Keys.Down)));
        menu.Items.Add(Sub("&Video",
            Toggle("Enhanced &still frame (paused)", true, on => cp.StillEnhancement = on), Item("&Effects…", ShowEffects, Keys.Control | Keys.E),
            Item("Rotate 90°", () =>
            {
                for (int i = 0; i < box.Layers.Count; ++i)
                    box.Layers[i].Rotation = (Rotation)(((int)box.Layers[i].Rotation + 1) % 4);
            }, Keys.Control | Keys.R),
            new ToolStripSeparator(), Radio("Hardware decoding: off (CPU)", true, () => box.HardwareDecoding = HardwareDecoding.Off, hwGroup),
            Radio("Hardware decoding: automatic (GPU)", false, () => box.HardwareDecoding = HardwareDecoding.Auto, hwGroup)));
        menu.Items.Add(Sub("V&iew",
            Item("&Fullscreen", () => box.Fullscreen = !box.Fullscreen, Keys.F11), Item("Fit", box.Zoom.ZoomFit, Keys.Control | Keys.D0),
            Item("Original size", box.Zoom.ZoomOriginal, Keys.Control | Keys.D1), new ToolStripSeparator(),
            Radio("Built-in control panel", true, () => SetOwnPanel(false), panelGroup),
            Radio("Own control panel (WinForms controls)", false, () => SetOwnPanel(true), panelGroup),
            Toggle("Timeline preview on hover", true, on => cp.HoverPreview = on), Toggle("Minimap", false, on => box.Minimap.Visible = on)));
        return menu;
    }
}

static class Program
{
    [STAThread]
    static int Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        if (args.Length == 2 && args[0] == "--selftest")
            return SelfTest(args[1]);
        var player = new Player();
        player.Shown += (_, _) => player.AddFiles(args, true);
        Application.Run(player);
        return 0;
    }

    // Check on Windows: plays the file, uses the panels, ranges, speed and effects (hidden window).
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
                Application.DoEvents();
                Thread.Sleep(5);
            }
        }
        using var p = new Player();
        p.CreateControl();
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
        Check(box.Layers.Count == 2 && p.LayerList.Items.Count == 2 && p.LayerList.SelectedIndex == 0, "added as the top layer");
        p.DelayEdit.Text = "0.5";
        Check(Math.Abs(box.Layers[1].Delay - 0.5) < 1e-9, "the delay edit reaches the layer");
        Check(Math.Abs(cp.Duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
        p.OpacityEdit.Value = 50;
        Check(Math.Abs(box.Layers[1].Opacity - 0.5) < 1e-9, "the opacity reaches the layer");
        p.RemoveSelectedLayer();
        Check(box.Layers.Count == 1 && Math.Abs(cp.Duration - alone) < 0.05, "removed again");
        Console.WriteLine(failures == 0 ? "media player self test: OK" : $"media player self test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }
}
