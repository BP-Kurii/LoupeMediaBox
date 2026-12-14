// The Mask Paint window: a label map over the image (class colors with an opacity), a
// pixel-exact brush with the library's brush cursor, an eraser, a fill by color, undo/redo,
// the mask as a gray PNG. The controls are laid out in MaskPaintForm.Designer.cs.

using Lmb;
using Lmb.WinForms;

namespace Lmb.Demo.MaskPaint;

public partial class MaskPaintForm : Form
{
    public readonly MaskCore Core;
    private readonly Dictionary<MaskTool, RadioButton> tools;
    // keys without Ctrl/Alt are no valid ShortcutKeys (WinForms throws): shown in the menu, handled in KeyDown
    private readonly Dictionary<Keys, Action> plainKeys = new();
    private bool updating;

    public MaskPaintForm()
    {
        InitializeComponent();
        Core = new MaskCore(View.Box, RefreshAll, m => statusLabel.Text = m);
        View.Box.EditHover += (_, e) => ShowPixel(e.X, e.Y);
        View.Box.EditMove += (_, e) => ShowPixel(e.X, e.Y);

        tools = new()
        {
            [MaskTool.Hand] = handRadio, [MaskTool.Brush] = brushRadio, [MaskTool.Eraser] = eraserRadio, [MaskTool.Fill] = fillRadio,
            [MaskTool.SelectRect] = selectRectRadio, [MaskTool.SelectEllipse] = selectEllipseRadio,
            [MaskTool.SelectLasso] = selectLassoRadio, [MaskTool.SelectWand] = selectWandRadio,
        };
        foreach (var (tool, radio) in tools)
            radio.CheckedChanged += (_, _) => { if (radio.Checked && !updating) Core.SetTool(tool); };
        foreach (var (name, _, _, _, _) in MaskCore.Classes)
            classList.Items.Add(name);

        radiusTrack.Value = Core.Radius;
        toleranceTrack.Value = Core.Tolerance;
        UpdateSliderLabels();

        // the tool panel lives in the box's right dock area (it slides with the box's layout)
        toolPanel.Dock = DockStyle.None;
        View.SetDockWidget(DockSide.Right, toolPanel);
        View.Box.Docks.Right.Mode = DockMode.Pinned;
        View.Box.Docks.Right.Size = 220;

        plainKeys[Keys.OemOpenBrackets] = SmallerBrush;
        plainKeys[Keys.OemCloseBrackets] = LargerBrush;
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, ToolStripMenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu }); // (copy, paste, the selection, ...)
        RefreshAll();
    }

    private void ShowPixel(int x, int y)
    {
        int c = Core.LabelAt(x, y);
        if (c >= 0)
            statusLabel.Text = $"x {x}  y {y}   class {c} ({MaskCore.Classes[c].Name})";
    }

    private void RefreshAll()
    {
        if (Core == null)
            return; // (while the core is being made)
        updating = true;
        foreach (var (t, r) in tools)
            r.Checked = t == Core.Tool;
        if (classList.Items.Count > 0)
            classList.SelectedIndex = Core.ActiveClass;
        updating = false;
    }

    private void UpdateSliderLabels()
    {
        radiusLabel.Text = $"Brush radius (px): {radiusTrack.Value}";
        toleranceLabel.Text = $"Fill tolerance: {toleranceTrack.Value}";
        opacityLabel.Text = $"Mask opacity %: {opacityTrack.Value}";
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

    private void SmallerBrush()
    {
        radiusTrack.Value = Math.Max(radiusTrack.Minimum, radiusTrack.Value - 1);
        Core.SetRadius(radiusTrack.Value);
        UpdateSliderLabels();
    }

    private void LargerBrush()
    {
        radiusTrack.Value = Math.Min(radiusTrack.Maximum, radiusTrack.Value + 1);
        Core.SetRadius(radiusTrack.Value);
        UpdateSliderLabels();
    }

    // ---- event handlers (wired in the designer) ----------------------------------------------
    private void OpenImage_Click(object? sender, EventArgs e) { if (PickFile("Open image") is string f) Core.OpenImage(f); }
    private void LoadMask_Click(object? sender, EventArgs e) { if (PickFile("Load mask") is string f) Core.LoadMask(f); }
    private void SaveMask_Click(object? sender, EventArgs e) { if (SaveFile("Save mask", "mask.png") is string f) Core.SaveMask(f); }
    private void SaveOverlay_Click(object? sender, EventArgs e) { if (SaveFile("Save overlay", "overlay.png") is string f) Core.SaveOverlay(f); }
    private void Quit_Click(object? sender, EventArgs e) => Close();
    private void Undo_Click(object? sender, EventArgs e) => Core.Undo();
    private void Redo_Click(object? sender, EventArgs e) => Core.Redo();
    private void SmallerBrush_Click(object? sender, EventArgs e) => SmallerBrush();
    private void LargerBrush_Click(object? sender, EventArgs e) => LargerBrush();
    private void Fit_Click(object? sender, EventArgs e) => View.Box.Zoom.ZoomFit();
    private void Original_Click(object? sender, EventArgs e) => View.Box.Zoom.ZoomOriginal();
    private void PixelGrid_CheckedChanged(object? sender, EventArgs e) => View.Box.Editing.PixelGrid = pixelGridMenuItem.Checked;

    private void ClassList_SelectedIndexChanged(object? sender, EventArgs e)
    {
        if (!updating && classList.SelectedIndex >= 0)
            Core.ActiveClass = classList.SelectedIndex;
    }

    private void ClassList_DrawItem(object? sender, DrawItemEventArgs e)
    {
        if (e.Index < 0)
            return;
        e.DrawBackground();
        var c = MaskCore.Classes[e.Index];
        using (var b = new SolidBrush(System.Drawing.Color.FromArgb(c.A, c.R, c.G, c.B)))
            e.Graphics.FillRectangle(b, e.Bounds.X + 2, e.Bounds.Y + 2, 12, e.Bounds.Height - 4);
        using (var t = new SolidBrush(e.ForeColor))
            e.Graphics.DrawString($"{e.Index}  {c.Name}", e.Font ?? Font, t, e.Bounds.X + 18, e.Bounds.Y);
        e.DrawFocusRectangle();
    }

    private void RadiusTrack_Scroll(object? sender, EventArgs e) { Core.SetRadius(radiusTrack.Value); UpdateSliderLabels(); }
    private void ToleranceTrack_Scroll(object? sender, EventArgs e) { Core.Tolerance = toleranceTrack.Value; UpdateSliderLabels(); }
    private void OpacityTrack_Scroll(object? sender, EventArgs e) { Core.SetOverlayOpacity(opacityTrack.Value / 100.0); UpdateSliderLabels(); }
    private void ShowMask_CheckedChanged(object? sender, EventArgs e) => Core.SetOverlayVisible(showMaskCheck.Checked);

    private void MaskPaintForm_KeyDown(object? sender, KeyEventArgs e)
    {
        if (ActiveControl is NumericUpDown or TextBoxBase || !plainKeys.TryGetValue(e.KeyData, out var run))
            return;
        run();
        e.Handled = e.SuppressKeyPress = true;
    }
}
