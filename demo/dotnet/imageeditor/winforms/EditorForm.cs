// The image editor window: tools on the left and the layers panel on the right live in the
// box's dock areas (pinned; Tab hides both): layers and groups, styles, masks, transforms,
// effects, the document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../EditorCore.cs, shared with the Avalonia and WPF versions). The controls are laid out in
// EditorForm.Designer.cs.

using Lmb;
using Lmb.WinForms;

namespace Lmb.Demo.ImageEditor;

public partial class EditorForm : Form
{
    public readonly EditorCore Core;
    private readonly List<Layer> rows = new();
    private readonly Dictionary<Tool, RadioButton> toolButtons;
    private bool updating, refreshPending;
    public int RefreshCount;

    public LoupeMediaBox Box => View.Box;

    public EditorForm()
    {
        InitializeComponent();
        Core = new EditorCore(View.Box, ScheduleRefresh, m => statusLabel.Text = m);
        toolButtons = new()
        {
            [Tool.Hand] = handRadio, [Tool.Move] = moveRadio, [Tool.Brush] = brushRadio, [Tool.Eraser] = eraserRadio,
            [Tool.MaskHide] = maskHideRadio, [Tool.MaskReveal] = maskRevealRadio, [Tool.SelectRect] = selectRectRadio,
            [Tool.SelectEllipse] = selectEllipseRadio, [Tool.SelectLasso] = selectLassoRadio, [Tool.SelectWand] = selectWandRadio,
            [Tool.Text] = textRadio,
        };
        blendCombo.Items.AddRange(Enum.GetNames<BlendMode>());

        // the two panels live in the box's dock areas (pinned at the edges, Tab hides them)
        toolPanel.Dock = DockStyle.None;
        View.SetDockWidget(DockSide.Left, toolPanel);
        Box.Docks.Left.Mode = DockMode.Pinned;
        Box.Docks.Left.Size = 150;
        layersPanel.Dock = DockStyle.None;
        View.SetDockWidget(DockSide.Right, layersPanel);
        Box.Docks.Right.Mode = DockMode.Pinned;
        Box.Docks.Right.Size = 340;

        // copy, paste, the selection, the text tool, fullscreen with the panels at the edges, ...
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, ToolStripMenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu, ["Text"] = textMenu, ["View"] = viewMenu },
                      () => Core.Box.Editing.TextInput);
        RefreshAll();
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
        layerList.BeginUpdate();
        layerList.Items.Clear();
        int selected = -1;
        foreach (var (l, depth) in Core.Walk())
        {
            if (l == Core.Current)
                selected = rows.Count;
            rows.Add(l);
            layerList.Items.Add(new string(' ', depth * 4) + (l.IsGroup ? "▸ " : "") + (string.IsNullOrEmpty(l.Name) ? "(layer)" : l.Name) +
                                $"   {l.BlendMode} {Math.Round(l.Opacity * 100)} %" + (l.HasMask ? "  mask" : "") + (l.Visible ? "" : "  (hidden)"));
        }
        layerList.SelectedIndex = selected;
        layerList.EndUpdate();
        var c = Core.Current;
        props.Enabled = c != null;
        if (c != null)
        {
            nameBox.Text = c.Name;
            opacityTrack.Value = Math.Clamp((int)Math.Round(c.Opacity * 100), 0, 100);
            blendCombo.SelectedIndex = (int)c.BlendMode;
            scopeCombo.SelectedIndex = (int)c.BlendScope;
            maskOnCheck.Checked = c.MaskEnabled;
            maskInvertedCheck.Checked = c.MaskInverted;
            xEdit.Value = Math.Clamp((decimal)c.Transform.X, xEdit.Minimum, xEdit.Maximum);
            yEdit.Value = Math.Clamp((decimal)c.Transform.Y, yEdit.Minimum, yEdit.Maximum);
            scaleEdit.Value = Math.Clamp((decimal)(c.Transform.ScaleX * 100), scaleEdit.Minimum, scaleEdit.Maximum);
            angleEdit.Value = Math.Clamp((decimal)c.Transform.Angle, angleEdit.Minimum, angleEdit.Maximum);
            flipHCheck.Checked = c.Transform.FlipHorizontal;
            flipVCheck.Checked = c.Transform.FlipVertical;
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

    // ---- event handlers (wired in the designer) ----------------------------------------------
    private void ToolRadio_CheckedChanged(object? sender, EventArgs e)
    {
        if (updating || sender is not RadioButton { Checked: true } radio)
            return;
        foreach (var (tool, b) in toolButtons)
            if (b == radio)
                Core.SetTool(tool);
    }

    private void Color_Click(object? sender, EventArgs e)
    {
        using var dlg = new ColorDialog { Color = System.Drawing.Color.FromArgb(Core.Color.R, Core.Color.G, Core.Color.B) };
        if (dlg.ShowDialog(this) == DialogResult.OK)
            Core.Color = (dlg.Color.R, dlg.Color.G, dlg.Color.B, 255);
    }

    private void Size_Scroll(object? sender, EventArgs e) => Box.Editing.BrushRadius = sizeTrack.Value;
    private void Strength_Scroll(object? sender, EventArgs e) => Core.Strength = strengthTrack.Value / 100.0;

    private void AddLayer_Click(object? sender, EventArgs e) => Core.AddEmptyLayer();
    private void AddGroup_Click(object? sender, EventArgs e) => Core.AddGroup();

    private void OpenLayer_Click(object? sender, EventArgs e)
    {
        var f = PickFile("Import as layer");
        if (f != null)
            Core.ImportLayer(f);
    }

    private void Up_Click(object? sender, EventArgs e) => Core.MoveCurrent(+1);
    private void Down_Click(object? sender, EventArgs e) => Core.MoveCurrent(-1);
    private void IntoGroup_Click(object? sender, EventArgs e) => Core.IntoGroupBelow();
    private void OutOfGroup_Click(object? sender, EventArgs e) => Core.OutOfGroup();
    private void RemoveLayer_Click(object? sender, EventArgs e) => Core.RemoveCurrent();
    private void Visible_Click(object? sender, EventArgs e) { if (Core.Current != null) Core.Current.Visible = !Core.Current.Visible; }

    private void LayerList_SelectedIndexChanged(object? sender, EventArgs e)
    {
        int i = layerList.SelectedIndex;
        if (!updating && i >= 0 && i < rows.Count && rows[i] != Core.Current)
            Core.Select(rows[i]);
    }

    private void NameBox_Leave(object? sender, EventArgs e)
    {
        if (Core.Current != null && !updating)
        {
            Core.Current.Name = nameBox.Text;
            ScheduleRefresh();
        }
    }

    private void Opacity_Scroll(object? sender, EventArgs e) { if (Core.Current != null && !updating) Core.Current.Opacity = opacityTrack.Value / 100.0; }

    private void Blend_SelectedIndexChanged(object? sender, EventArgs e)
    {
        if (Core?.Current != null && !updating)
        {
            Core.Current.BlendMode = (BlendMode)blendCombo.SelectedIndex;
            ScheduleRefresh();
        }
    }

    private void Scope_SelectedIndexChanged(object? sender, EventArgs e) { if (Core?.Current != null && !updating) Core.Current.BlendScope = (BlendScope)scopeCombo.SelectedIndex; }
    private void AddMask_Click(object? sender, EventArgs e) => Core.AddMask(Core.Current);

    private void RemoveMask_Click(object? sender, EventArgs e)
    {
        Core.Current?.ClearMask();
        ScheduleRefresh();
    }

    private void MaskOn_CheckedChanged(object? sender, EventArgs e) { if (Core?.Current != null && !updating) Core.Current.MaskEnabled = maskOnCheck.Checked; }
    private void MaskInverted_CheckedChanged(object? sender, EventArgs e) { if (Core?.Current != null && !updating) Core.Current.MaskInverted = maskInvertedCheck.Checked; }

    // the position, scale, angle and mirror editors all end here
    private void Transform_Changed(object? sender, EventArgs e)
    {
        var l = Core?.Current;
        if (l == null || updating || l.IsGroup)
            return;
        var t = l.Transform;
        t.X = (double)xEdit.Value;
        t.Y = (double)yEdit.Value;
        t.ScaleX = t.ScaleY = (double)scaleEdit.Value / 100.0;
        t.Angle = (double)angleEdit.Value;
        t.FlipHorizontal = flipHCheck.Checked;
        t.FlipVertical = flipVCheck.Checked;
    }

    private void ResetTransform_Click(object? sender, EventArgs e)
    {
        Core.Current?.Transform.Reset();
        ScheduleRefresh();
    }

    private void Effects_Click(object? sender, EventArgs e)
    {
        if (Core.Current != null)
            new EffectsForm(Core, Core.Current).Show(this);
    }

    private void LayerStyle_Click(object? sender, EventArgs e)
    {
        if (!Core.StyleBegin())
            return;
        using var dlg = new WinFormsStyleDialog(new StyleModel(Core.StyleValue, Core.SetStyleValue, Core.StyleLoadPattern, Core.StyleEntriesForDialog, Core.StyleAddMore, Core.StyleRemoveMore));
        if (dlg.ShowDialog(this) == DialogResult.OK)
            Core.StyleCommit();
        else
            Core.StyleCancel();
    }

    private void New_Click(object? sender, EventArgs e) => Core.NewDocument(1920, 1080);

    private void OpenImage_Click(object? sender, EventArgs e)
    {
        var f = PickFile("Open image (PSD/TIFF with layers)");
        if (f != null)
            Core.OpenImage(f);
    }

    private void OpenLmb_Click(object? sender, EventArgs e)
    {
        var f = PickFile("Open document");
        if (f != null)
            Core.OpenLmb(f);
    }

    private void SaveLmb_Click(object? sender, EventArgs e)
    {
        var f = SaveFile("Save document", "picture.lmb");
        if (f != null)
            Core.SaveLmb(f);
    }

    private void Export_Click(object? sender, EventArgs e)
    {
        var f = SaveFile("Export", "picture.png");
        if (f != null)
            Core.ExportPicture(f);
    }

    private void ExportLayer_Click(object? sender, EventArgs e)
    {
        var l = Core.Current;
        var f = l == null ? null : SaveFile("Export layer", l.Name + ".png");
        if (l == null || f == null)
            return;
        try
        {
            l.Save(f);
        }
        catch (IOException ex)
        {
            statusLabel.Text = ex.Message;
        }
    }

    private void Quit_Click(object? sender, EventArgs e) => Close();
    private void Undo_Click(object? sender, EventArgs e) => Core.Undo();
    private void Grow_Click(object? sender, EventArgs e) => Box.Document.SetSize(Box.Document.Size.Width + 100, Box.Document.Size.Height + 100);
    private void TurnRight_Click(object? sender, EventArgs e) => Box.Document.Turn(1);
    private void TurnLeft_Click(object? sender, EventArgs e) => Box.Document.Turn(-1);
    private void AutomaticSize_Click(object? sender, EventArgs e) => Box.Document.Reset();
    private void Fit_Click(object? sender, EventArgs e) => Box.Zoom.ZoomFit();
    private void Original_Click(object? sender, EventArgs e) => Box.Zoom.ZoomOriginal();
    private void PixelGrid_CheckedChanged(object? sender, EventArgs e) => Box.Editing.PixelGrid = pixelGridMenuItem.Checked;
    private void Minimap_CheckedChanged(object? sender, EventArgs e) => Box.Minimap.Visible = minimapMenuItem.Checked;
    private void Nearest_CheckedChanged(object? sender, EventArgs e) => Box.Zoom.Interpolation = nearestMenuItem.Checked ? Interpolation.Nearest : Interpolation.Auto;
    private void TogglePanels_Click(object? sender, EventArgs e) => Box.Docks.ToggleAll();
}
