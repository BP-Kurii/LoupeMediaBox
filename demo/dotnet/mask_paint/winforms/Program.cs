// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C# with Windows Forms.
//
// A label map over the image (class colors with an opacity), a pixel-exact brush with the
// library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG
// (../MaskCore.cs, shared with the Avalonia and WPF versions).
//
//   lmb_demo_maskpaint_winforms.exe [image [mask.png]]
//   lmb_demo_maskpaint_winforms.exe --selftest out-dir

using Lmb;
using Lmb.WinForms;

namespace Lmb.Demo.MaskPaint;

sealed class MaskPaintForm : Form
{
    public readonly LoupeMediaBoxControl View = new() { Dock = DockStyle.Fill };
    public readonly MaskCore Core;
    private readonly ToolStripStatusLabel status = new();
    private readonly Dictionary<MaskTool, RadioButton> tools = new();
    private readonly ListBox classes = new() { Height = 170, Width = 190, DrawMode = DrawMode.OwnerDrawFixed };
    private readonly TrackBar radius = new() { Minimum = 0, Maximum = 100, TickStyle = TickStyle.None, Width = 190 };
    private bool updating;

    public MaskPaintForm()
    {
        Text = "LoupeMediaBox Mask Paint";
        Width = 1200;
        Height = 800;
        Core = new MaskCore(View.Box, RefreshAll, m => status.Text = m);
        View.Box.EditHover += (_, e) => ShowPixel(e.X, e.Y);
        View.Box.EditMove += (_, e) => ShowPixel(e.X, e.Y);
        Controls.Add(View);
        var strip = new StatusStrip();
        strip.Items.Add(status);
        Controls.Add(strip);
        MainMenuStrip = BuildMenu();
        Controls.Add(MainMenuStrip);
        BuildPanel();
        RefreshAll();
    }

    private void BuildPanel()
    {
        var panel = new FlowLayoutPanel { FlowDirection = FlowDirection.TopDown, Width = 210, Padding = new Padding(6), BackColor = System.Drawing.SystemColors.Control };
        foreach (var (tool, label) in MaskCore.Tools)
        {
            var r = new RadioButton { Text = label, AutoSize = true };
            r.CheckedChanged += (_, _) => { if (r.Checked && !updating) Core.SetTool(tool); };
            tools[tool] = r;
            panel.Controls.Add(r);
        }
        panel.Controls.Add(new Label { Text = "Classes", AutoSize = true });
        foreach (var (name, _, _, _, _) in MaskCore.Classes)
            classes.Items.Add(name);
        classes.DrawItem += (_, e) =>
        {
            if (e.Index < 0)
                return;
            e.DrawBackground();
            var c = MaskCore.Classes[e.Index];
            using (var b = new System.Drawing.SolidBrush(System.Drawing.Color.FromArgb(c.A, c.R, c.G, c.B)))
                e.Graphics.FillRectangle(b, e.Bounds.X + 2, e.Bounds.Y + 2, 12, e.Bounds.Height - 4);
            using (var t = new System.Drawing.SolidBrush(e.ForeColor))
                e.Graphics.DrawString($"{e.Index}  {c.Name}", e.Font ?? Font, t, e.Bounds.X + 18, e.Bounds.Y);
            e.DrawFocusRectangle();
        };
        classes.SelectedIndexChanged += (_, _) => { if (!updating && classes.SelectedIndex >= 0) Core.ActiveClass = classes.SelectedIndex; };
        panel.Controls.Add(classes);
        void Slider(string label, TrackBar t, int value, Action<int> apply)
        {
            var l = new Label { Text = $"{label}: {value}", AutoSize = true };
            t.Value = value;
            t.Scroll += (_, _) => { l.Text = $"{label}: {t.Value}"; apply(t.Value); };
            panel.Controls.Add(l);
            panel.Controls.Add(t);
        }
        Slider("Brush radius (px)", radius, Core.Radius, v => Core.SetRadius(v));
        Slider("Fill tolerance", new TrackBar { Minimum = 0, Maximum = 255, TickStyle = TickStyle.None, Width = 190 }, Core.Tolerance, v => Core.Tolerance = v);
        Slider("Mask opacity %", new TrackBar { Minimum = 0, Maximum = 100, TickStyle = TickStyle.None, Width = 190 }, 60, v => Core.SetOverlayOpacity(v / 100.0));
        var show = new CheckBox { Text = "Show the mask", Checked = true, AutoSize = true };
        show.CheckedChanged += (_, _) => Core.SetOverlayVisible(show.Checked);
        panel.Controls.Add(show);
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
            r.Checked = t == Core.Tool;
        if (classes.Items.Count > 0)
            classes.SelectedIndex = Core.ActiveClass;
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
        var plainKeys = new Dictionary<Keys, Action>();
        ToolStripMenuItem Item(string text, Action a, Keys keys = Keys.None)
        {
            var m = new ToolStripMenuItem(text);
            if (ToolStripManager.IsValidShortcut(keys))
                m.ShortcutKeys = keys;
            else if (keys != Keys.None)
            {
                // a character key without Ctrl/Alt is no valid ShortcutKeys (WinForms throws):
                // shown in the menu, handled in the form's KeyDown
                m.ShortcutKeyDisplayString = keys switch { Keys.OemOpenBrackets => "[", Keys.OemCloseBrackets => "]", _ => keys.ToString() };
                plainKeys[keys] = a;
            }
            m.Click += (_, _) => a();
            return m;
        }
        ToolStripMenuItem Sub(string text, params ToolStripItem[] items)
        {
            var m = new ToolStripMenuItem(text);
            m.DropDownItems.AddRange(items);
            return m;
        }
        var b = View.Box;
        var grid = new ToolStripMenuItem("Pixel grid") { CheckOnClick = true, Checked = true };
        grid.CheckedChanged += (_, _) => b.Editing.PixelGrid = grid.Checked;
        var menu = new MenuStrip();
        menu.Items.Add(Sub("&File",
            Item("&Open image…", () => { var f = PickFile("Open image"); if (f != null) Core.OpenImage(f); }, Keys.Control | Keys.O),
            Item("&Load mask…", () => { var f = PickFile("Load mask"); if (f != null) Core.LoadMask(f); }, Keys.Control | Keys.L),
            Item("&Save mask…", () => { var f = SaveFile("Save mask", "mask.png"); if (f != null) Core.SaveMask(f); }, Keys.Control | Keys.S),
            Item("Save the colored &overlay…", () => { var f = SaveFile("Save overlay", "overlay.png"); if (f != null) Core.SaveOverlay(f); }),
            new ToolStripSeparator(), Item("&Quit", Close)));
        var editMenu = Sub("&Edit", Item("&Undo", Core.Undo, Keys.Control | Keys.Z), Item("&Redo", Core.Redo, Keys.Control | Keys.Y),
            Item("Smaller brush", () => { radius.Value = Math.Max(0, radius.Value - 1); Core.SetRadius(radius.Value); }, Keys.OemOpenBrackets),
            Item("Larger brush", () => { radius.Value = Math.Min(100, radius.Value + 1); Core.SetRadius(radius.Value); }, Keys.OemCloseBrackets));
        menu.Items.Add(editMenu);
        var selectMenu = Sub("&Select");
        menu.Items.Add(selectMenu);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, ToolStripMenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu }); // (copy, paste, the selection, ...)
        menu.Items.Add(Sub("&View", Item("Fit", b.Zoom.ZoomFit, Keys.Control | Keys.D0), Item("100 %", b.Zoom.ZoomOriginal, Keys.Control | Keys.D1), grid));
        KeyPreview = true;
        KeyDown += (_, e) =>
        {
            if (ActiveControl is NumericUpDown or TextBoxBase || !plainKeys.TryGetValue(e.KeyData, out var run))
                return;
            run();
            e.Handled = e.SuppressKeyPress = true;
        };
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
        var w = new MaskPaintForm();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            w.CreateControl();
            return w.Core.SelfTest(args[1], Application.DoEvents);
        }
        w.Shown += (_, _) =>
        {
            if (args.Length > 0 && w.Core.OpenImage(args[0]) && args.Length > 1)
                w.Core.LoadMask(args[1]);
        };
        Application.Run(w);
        return 0;
    }
}
