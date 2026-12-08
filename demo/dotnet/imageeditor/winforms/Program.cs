// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C# with Windows Forms.
//
// Tools on the left and the layers panel on the right live in the box's dock areas
// (pinned; Tab hides both): layers and groups, styles, masks, transforms, effects, the
// document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../EditorCore.cs, shared with the Avalonia and WPF versions).
//
//   lmb_demo_imageeditor_winforms.exe [images...]
//   lmb_demo_imageeditor_winforms.exe --selftest out-dir

using Lmb;
using Lmb.WinForms;

namespace Lmb.Demo.ImageEditor;

sealed class Editor : Form
{
    public readonly LoupeMediaBoxControl View = new() { Dock = DockStyle.Fill };
    public readonly EditorCore Core;
    private readonly ListBox list = new() { Dock = DockStyle.Fill, IntegralHeight = false };
    private readonly List<Layer> rows = new();
    private readonly ToolStripStatusLabel status = new();
    private readonly Dictionary<Tool, RadioButton> toolButtons = new();
    private readonly TextBox name = new() { Width = 220 };
    private readonly TrackBar opacity = new() { Minimum = 0, Maximum = 100, TickStyle = TickStyle.None, Width = 220 };
    private readonly ComboBox blend = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
    private readonly ComboBox scope = new() { DropDownStyle = ComboBoxStyle.DropDownList, Width = 220 };
    private readonly CheckBox maskOn = new() { Text = "on", AutoSize = true }, maskInverted = new() { Text = "inverted", AutoSize = true };
    private readonly NumericUpDown tx = new() { Minimum = -100000, Maximum = 100000, DecimalPlaces = 1, Width = 80 };
    private readonly NumericUpDown ty = new() { Minimum = -100000, Maximum = 100000, DecimalPlaces = 1, Width = 80 };
    private readonly NumericUpDown tscale = new() { Minimum = 1, Maximum = 10000, Increment = 5, DecimalPlaces = 1, Width = 80 };
    private readonly NumericUpDown tangle = new() { Minimum = -180, Maximum = 180, Increment = 5, DecimalPlaces = 1, Width = 80 };
    private readonly CheckBox flipH = new() { Text = "mirror ↔", AutoSize = true }, flipV = new() { Text = "mirror ↕", AutoSize = true };
    private readonly FlowLayoutPanel props = new() { Dock = DockStyle.Bottom, FlowDirection = FlowDirection.TopDown, AutoSize = true, WrapContents = false };
    private bool updating, refreshPending;
    public int RefreshCount;

    public LoupeMediaBox Box => View.Box;

    public Editor()
    {
        Text = "LoupeMediaBox Image Editor";
        Width = 1300;
        Height = 820;
        Core = new EditorCore(View.Box, ScheduleRefresh, m => status.Text = m);
        Controls.Add(View);
        var strip = new StatusStrip();
        strip.Items.Add(status);
        Controls.Add(strip);
        MainMenuStrip = BuildMenu();
        Controls.Add(MainMenuStrip);
        BuildTools();
        BuildLayers();
        RefreshAll();
    }

    private void BuildTools()
    {
        var panel = new FlowLayoutPanel { FlowDirection = FlowDirection.TopDown, Width = 150, Padding = new Padding(6), BackColor = System.Drawing.SystemColors.Control };
        foreach (var (tool, label) in EditorCore.Tools)
        {
            var b = new RadioButton { Text = label, AutoSize = true };
            b.CheckedChanged += (_, _) => { if (b.Checked && !updating) Core.SetTool(tool); };
            toolButtons[tool] = b;
            panel.Controls.Add(b);
        }
        var color = new Button { Text = "Color…", AutoSize = true };
        color.Click += (_, _) =>
        {
            using var dlg = new ColorDialog { Color = System.Drawing.Color.FromArgb(Core.Color.R, Core.Color.G, Core.Color.B) };
            if (dlg.ShowDialog(this) == DialogResult.OK)
                Core.Color = (dlg.Color.R, dlg.Color.G, dlg.Color.B, 255);
        };
        panel.Controls.Add(color);
        panel.Controls.Add(new Label { Text = "Size", AutoSize = true });
        var size = new TrackBar { Minimum = 0, Maximum = 200, Value = 8, TickStyle = TickStyle.None, Width = 130 };
        size.Scroll += (_, _) => Box.Editing.BrushRadius = size.Value;
        panel.Controls.Add(size);
        panel.Controls.Add(new Label { Text = "Strength", AutoSize = true });
        var strength = new TrackBar { Minimum = 1, Maximum = 100, Value = 100, TickStyle = TickStyle.None, Width = 130 };
        strength.Scroll += (_, _) => Core.Strength = strength.Value / 100.0;
        panel.Controls.Add(strength);
        View.SetDockWidget(DockSide.Left, panel);
        Box.Docks.Left.Mode = DockMode.Pinned;
        Box.Docks.Left.Size = 150;
    }

    private void BuildLayers()
    {
        var panel = new Panel { Width = 340, Padding = new Padding(6), BackColor = System.Drawing.SystemColors.Control };
        var buttons = new FlowLayoutPanel { Dock = DockStyle.Bottom, AutoSize = true };
        void B(string text, Action a)
        {
            var b = new Button { Text = text, AutoSize = true, Margin = new Padding(1) };
            b.Click += (_, _) => a();
            buttons.Controls.Add(b);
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
        list.SelectedIndexChanged += (_, _) =>
        {
            if (!updating && list.SelectedIndex >= 0 && list.SelectedIndex < rows.Count && rows[list.SelectedIndex] != Core.Current)
                Core.Select(rows[list.SelectedIndex]);
        };
        void Row(string label, params Control[] cs)
        {
            var r = new FlowLayoutPanel { AutoSize = true, WrapContents = false };
            r.Controls.Add(new Label { Text = label, Width = 70, TextAlign = System.Drawing.ContentAlignment.MiddleLeft });
            r.Controls.AddRange(cs);
            props.Controls.Add(r);
        }
        name.LostFocus += (_, _) => { if (Core.Current != null && !updating) { Core.Current.Name = name.Text; ScheduleRefresh(); } };
        Row("Name", name);
        opacity.Scroll += (_, _) => { if (Core.Current != null && !updating) Core.Current.Opacity = opacity.Value / 100.0; };
        Row("Opacity", opacity);
        blend.Items.AddRange(Enum.GetNames<BlendMode>());
        blend.SelectedIndexChanged += (_, _) => { if (Core.Current != null && !updating) { Core.Current.BlendMode = (BlendMode)blend.SelectedIndex; ScheduleRefresh(); } };
        Row("Blend", blend);
        scope.Items.AddRange(new object[] { "Global", "Within group", "Layer below only" });
        scope.SelectedIndexChanged += (_, _) => { if (Core.Current != null && !updating) Core.Current.BlendScope = (BlendScope)scope.SelectedIndex; };
        Row("Scope", scope);
        var addMask = new Button { Text = "Add mask", AutoSize = true };
        addMask.Click += (_, _) => Core.AddMask(Core.Current);
        var removeMask = new Button { Text = "Remove", AutoSize = true };
        removeMask.Click += (_, _) => { Core.Current?.ClearMask(); ScheduleRefresh(); };
        maskOn.CheckedChanged += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskEnabled = maskOn.Checked; };
        maskInverted.CheckedChanged += (_, _) => { if (Core.Current != null && !updating) Core.Current.MaskInverted = maskInverted.Checked; };
        Row("Mask", addMask, removeMask, maskOn, maskInverted);
        foreach (var n in new[] { tx, ty, tscale, tangle })
            n.ValueChanged += (_, _) => ApplyTransform();
        foreach (var c in new[] { flipH, flipV })
            c.CheckedChanged += (_, _) => ApplyTransform();
        Row("Position", tx, ty);
        Row("Scale %", tscale);
        Row("Angle °", tangle);
        Row("", flipH, flipV);
        var reset = new Button { Text = "Reset transform", AutoSize = true };
        reset.Click += (_, _) => { Core.Current?.Transform.Reset(); ScheduleRefresh(); };
        var effects = new Button { Text = "Effects…", AutoSize = true };
        effects.Click += (_, _) => ShowEffects();
        var layerStyle = new Button { Text = "Layer Style…", AutoSize = true };
        layerStyle.Click += (_, _) =>
        {
            if (!Core.StyleBegin())
                return;
            using var dlg = new WinFormsStyleDialog(new StyleModel(Core.StyleValue, Core.SetStyleValue, Core.StyleLoadPattern, Core.StyleEntriesForDialog, Core.StyleAddMore, Core.StyleRemoveMore));
            if (dlg.ShowDialog(this) == DialogResult.OK)
                Core.StyleCommit();
            else
                Core.StyleCancel();
        };
        Row("", reset, effects, layerStyle);
        panel.Controls.Add(list);
        panel.Controls.Add(buttons);
        panel.Controls.Add(props);
        View.SetDockWidget(DockSide.Right, panel);
        Box.Docks.Right.Mode = DockMode.Pinned;
        Box.Docks.Right.Size = 340;
    }

    private void ApplyTransform()
    {
        var l = Core.Current;
        if (l == null || updating || l.IsGroup)
            return;
        var t = l.Transform;
        t.X = (double)tx.Value;
        t.Y = (double)ty.Value;
        t.ScaleX = t.ScaleY = (double)tscale.Value / 100.0;
        t.Angle = (double)tangle.Value;
        t.FlipHorizontal = flipH.Checked;
        t.FlipVertical = flipV.Checked;
    }

    private void ShowEffects()
    {
        var l = Core.Current;
        if (l == null)
            return;
        var form = new Form { Text = "Effects: " + l.Name, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, FormBorderStyle = FormBorderStyle.FixedToolWindow };
        var table = new TableLayoutPanel { ColumnCount = 2, AutoSize = true, Dock = DockStyle.Fill, Padding = new Padding(8) };
        foreach (var (label, prop, min, max) in EditorCore.Effects)
        {
            table.Controls.Add(new Label { Text = label, AutoSize = true, Anchor = AnchorStyles.Left });
            var bar = new TrackBar { Minimum = 0, Maximum = 1000, TickStyle = TickStyle.None, Width = 260 };
            double v = (double)typeof(Adjustments).GetProperty(prop)!.GetValue(l.Adjustments)!;
            bar.Value = (int)Math.Round((v - min) / (max - min) * 1000);
            bar.Scroll += (_, _) => Core.SetEffect(prop, min + (max - min) * bar.Value / 1000.0);
            table.Controls.Add(bar);
        }
        form.Controls.Add(table);
        form.Show(this);
    }

    private void ScheduleRefresh()
    {
        if (Core is null) // (the core's constructor reports a change before it is assigned; the constructor refreshes at its end)
            return;
        if (refreshPending || !IsHandleCreated)
        {
            if (!IsHandleCreated)
                RefreshAll();
            return;
        }
        refreshPending = true;
        BeginInvoke(RefreshAll);
    }

    private void RefreshAll()
    {
        refreshPending = false;
        ++RefreshCount;
        updating = true;
        foreach (var (tool, b) in toolButtons)
            b.Checked = tool == Core.Tool;
        rows.Clear();
        list.BeginUpdate();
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
        list.EndUpdate();
        var c = Core.Current;
        props.Enabled = c != null;
        if (c != null)
        {
            name.Text = c.Name;
            opacity.Value = Math.Clamp((int)Math.Round(c.Opacity * 100), 0, 100);
            blend.SelectedIndex = (int)c.BlendMode;
            scope.SelectedIndex = (int)c.BlendScope;
            maskOn.Checked = c.MaskEnabled;
            maskInverted.Checked = c.MaskInverted;
            tx.Value = Math.Clamp((decimal)c.Transform.X, tx.Minimum, tx.Maximum);
            ty.Value = Math.Clamp((decimal)c.Transform.Y, ty.Minimum, ty.Maximum);
            tscale.Value = Math.Clamp((decimal)(c.Transform.ScaleX * 100), tscale.Minimum, tscale.Maximum);
            tangle.Value = Math.Clamp((decimal)c.Transform.Angle, tangle.Minimum, tangle.Maximum);
            flipH.Checked = c.Transform.FlipHorizontal;
            flipV.Checked = c.Transform.FlipVertical;
        }
        updating = false;
    }

    private string? PickFile(string title)
    {
        using var dlg = new OpenFileDialog { Title = title };
        return dlg.ShowDialog(this) == DialogResult.OK ? dlg.FileName : null;
    }

    private string? SaveFile(string title, string suggested)
    {
        using var dlg = new SaveFileDialog { Title = title, FileName = suggested };
        return dlg.ShowDialog(this) == DialogResult.OK ? dlg.FileName : null;
    }

    private MenuStrip BuildMenu()
    {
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
        var b = Box;
        var menu = new MenuStrip();
        menu.Items.Add(Sub("&File",
            Item("&New (1920 x 1080)", () => Core.NewDocument(1920, 1080), Keys.Control | Keys.N),
            Item("&Open image…", () => { var f = PickFile("Open image (PSD/TIFF with layers)"); if (f != null) Core.OpenImage(f); }, Keys.Control | Keys.O),
            Item("Open .&lmb…", () => { var f = PickFile("Open document"); if (f != null) Core.OpenLmb(f); }),
            Item("&Save .lmb…", () => { var f = SaveFile("Save document", "picture.lmb"); if (f != null) Core.SaveLmb(f); }, Keys.Control | Keys.S),
            new ToolStripSeparator(),
            Item("Import as layer…", () => { var f = PickFile("Import as layer"); if (f != null) Core.ImportLayer(f); }, Keys.Control | Keys.I),
            Item("&Export picture…", () => { var f = SaveFile("Export", "picture.png"); if (f != null) Core.ExportPicture(f); }, Keys.Control | Keys.E),
            Item("Export &layer…", () =>
            {
                var l = Core.Current;
                var f = l == null ? null : SaveFile("Export layer", l.Name + ".png");
                if (l != null && f != null)
                    try { l.Save(f); } catch (IOException e) { status.Text = e.Message; }
            }),
            new ToolStripSeparator(), Item("&Quit", Close)));
        var editMenu = Sub("&Edit", Item("&Undo", Core.Undo, Keys.Control | Keys.Z));
        menu.Items.Add(editMenu);
        var selectMenu = Sub("&Select");
        menu.Items.Add(selectMenu);
        var textMenu = Sub("&Text");
        menu.Items.Add(textMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, ToolStripMenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu, ["Text"] = textMenu }, () => Core.Box.Editing.TextInput); // (copy, paste, the selection, ...)
        menu.Items.Add(Sub("&Document",
            Item("Grow by 100 px", () => b.Document.SetSize(b.Document.Size.Width + 100, b.Document.Size.Height + 100)),
            Item("Turn 90° clockwise", () => b.Document.Turn(1)), Item("Turn 90° counter-clockwise", () => b.Document.Turn(-1)),
            Item("Automatic size", b.Document.Reset)));
        var viewMenu = Sub("&View",
            Item("Fit", b.Zoom.ZoomFit, Keys.Control | Keys.D0), Item("100 %", b.Zoom.ZoomOriginal, Keys.Control | Keys.D1),
            Toggle("Pixel grid (from 800 %)", true, on => b.Editing.PixelGrid = on), Toggle("Minimap", false, on => b.Minimap.Visible = on),
            Toggle("Pixel-exact zoom (nearest)", false, on => b.Zoom.Interpolation = on ? Interpolation.Nearest : Interpolation.Auto),
            Item("Hide / show the panels (Tab)", b.Docks.ToggleAll));
        menu.Items.Add(viewMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, ToolStripMenuItem> { ["View"] = viewMenu }, () => Core.Box.Editing.TextInput); // (fullscreen with the panels at the edges)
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
        var editor = new Editor();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            editor.CreateControl();
            void Pump() => Application.DoEvents();
            int rc = editor.Core.SelfTest(args[1], Pump);
            int before = editor.RefreshCount;
            for (int i = 0; i < 20; ++i)
                Pump();
            if (editor.RefreshCount - before > 1)
            {
                Console.WriteLine("FAILED: the UI keeps refreshing");
                rc = 1;
            }
            return rc;
        }
        editor.Shown += (_, _) =>
        {
            if (args.Length == 0)
                editor.Core.NewDocument(1600, 1000);
            else if (editor.Core.OpenImage(args[0]))
                foreach (var a in args.Skip(1))
                    editor.Core.ImportLayer(a);
        };
        Application.Run(editor);
        return 0;
    }
}
