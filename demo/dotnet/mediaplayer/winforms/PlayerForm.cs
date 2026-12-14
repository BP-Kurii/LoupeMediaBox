// The media player window: a playlist (right, drag & drop from Explorer, double click), more
// files at once as layers with a start delay each (below the playlist), the built-in control
// panel or an own one (OwnPanel), time ranges, speed, volume, fullscreen, the enhanced still
// frame and the layer effects (EffectsForm). The controls are laid out in PlayerForm.Designer.cs.

using System.Globalization;
using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class PlayerForm : Form
{
    private readonly List<string> files = new();
    public OwnPanel? Panel;
    public int Current = -1;
    public readonly Dictionary<string, double> Effects = new(); // the effect values applied to every file
    public readonly MediaLayers Layers;
    private bool showing;

    public LoupeMediaBox Box => View.Box;

    public static string FormatTime(double s)
    {
        if (!(s >= 0)) s = 0;
        int total = (int)s;
        return $"{total / 3600}:{total / 60 % 60:00}:{total % 60:00}.{(int)((s - total) * 10)}";
    }

    public PlayerForm()
    {
        InitializeComponent();
        var box = Box;
        box.FullscreenHideCursor = true;
        box.MediaEnd += (_, _) => BeginInvoke(() => PlaylistStep(+1, true));
        box.MediaLoaded += (_, _) => RefreshAll();
        box.MediaError += (_, e) => statusLabel.Text = e.Text;
        box.TimeUpdate += (_, _) => RefreshAll();
        box.Play += (_, _) => RefreshAll();
        box.Pause += (_, _) => RefreshAll();
        Layers = new MediaLayers(box, ApplyEffects);
        ShowLayer();
    }

    // ---- playlist ----
    public void AddFiles(IEnumerable<string> add, bool playFirst)
    {
        int first = files.Count;
        foreach (var f in add)
        {
            files.Add(f);
            playlist.Items.Add(Path.GetFileName(f));
        }
        if (playFirst && files.Count > first)
            PlayItem(first);
    }

    public bool PlayItem(int row)
    {
        if (row < 0 || row >= files.Count)
            return false;
        Current = row;
        playlist.SelectedIndex = row;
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
            if (atEnd && !loopCheck.Checked)
                return;
            next = 0;
        }
        if (next < 0)
            next = files.Count - 1;
        PlayItem(next);
    }

    private void RemoveSelected()
    {
        int r = playlist.SelectedIndex;
        if (r < 0)
            return;
        files.RemoveAt(r);
        playlist.Items.RemoveAt(r);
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
        playlist.Items.Clear();
        Current = -1;
        Box.Layers.Clear();
        RefreshLayers();
    }

    // ---- layers: more files at once, each with a start delay ----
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
        if (showing || Layers == null)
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
        builtinPanelMenuItem.Checked = !own;
        ownPanelMenuItem.Checked = own;
    }

    public void SetEffect(string name, double value)
    {
        Effects[name] = value;
        for (int i = 0; i < Box.Layers.Count; ++i)
            ApplyEffects(Box.Layers[i]);
    }

    private void ApplyEffects(Layer layer)
    {
        foreach (var (name, value) in Effects)
            typeof(Adjustments).GetProperty(name)!.SetValue(layer.Adjustments, value);
    }

    private void RefreshAll()
    {
        Panel?.UpdateFromBox();
        var box = Box;
        if (box.Layers.Count == 0)
            return;
        var l = box.Layers[0];
        var cp = box.ControlPanel;
        statusLabel.Text = $"{l.Size.Width} x {l.Size.Height}   {FormatTime(cp.CurrentTime)} / {FormatTime(cp.Duration)}   {cp.Speed:g}x" +
                           (l.IsHardwareDecoded ? "   GPU" : "") + (l.IsStillEnhanced ? "   enhanced still" : "") +
                           (box.Layers.Count > 1 ? $"   {box.Layers.Count} layers" : "");
    }

    // ---- event handlers (wired in the designer) ----------------------------------------------
    private void PlayerForm_Load(object? sender, EventArgs e) => split.SplitterDistance = Math.Max(100, split.Width - 260);

    private void PlayerForm_DragEnter(object? sender, DragEventArgs e)
    {
        if (e.Data?.GetDataPresent(DataFormats.FileDrop) == true)
            e.Effect = DragDropEffects.Copy;
    }

    private void PlayerForm_DragDrop(object? sender, DragEventArgs e) =>
        AddFiles((string[]?)e.Data?.GetData(DataFormats.FileDrop) ?? Array.Empty<string>(), Box.Layers.Count == 0);

    private void Open_Click(object? sender, EventArgs e)
    {
        var f = PickFiles("Open");
        if (f.Length == 0)
            return;
        ClearPlaylist();
        AddFiles(f, true);
    }

    private void AddToPlaylist_Click(object? sender, EventArgs e) => AddFiles(PickFiles("Add to playlist"), false);
    private void AddLayer_Click(object? sender, EventArgs e) => AddLayers(PickFiles("Add as layer"));

    private void SaveFrame_Click(object? sender, EventArgs e)
    {
        using var dlg = new SaveFileDialog { FileName = "frame.png" };
        if (dlg.ShowDialog(this) != DialogResult.OK)
            return;
        try
        {
            Box.Save(dlg.FileName);
        }
        catch (IOException ex)
        {
            statusLabel.Text = ex.Message;
        }
    }

    private void Quit_Click(object? sender, EventArgs e) => Close();
    private void PlayPause_Click(object? sender, EventArgs e) => Box.ControlPanel.TogglePlay();
    private void Stop_Click(object? sender, EventArgs e) => Box.ControlPanel.Stop();
    private void NextFrame_Click(object? sender, EventArgs e) => Box.ControlPanel.NextFrame();
    private void PrevFrame_Click(object? sender, EventArgs e) => Box.ControlPanel.PrevFrame();
    private void NextInPlaylist_Click(object? sender, EventArgs e) => PlaylistStep(+1, false);
    private void PrevInPlaylist_Click(object? sender, EventArgs e) => PlaylistStep(-1, false);

    // the speed items carry their factor in Tag ("1.5")
    private void Speed_Click(object? sender, EventArgs e)
    {
        if (sender is not ToolStripMenuItem item)
            return;
        foreach (ToolStripItem other in speedMenu.DropDownItems)
            if (other is ToolStripMenuItem m)
                m.Checked = m == item;
        Box.ControlPanel.Speed = double.Parse((string)item.Tag!, CultureInfo.InvariantCulture);
    }

    private void Repeat_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.Repeat = repeatMenuItem.Checked;
    private void AutoPlay_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.AutoPlay = autoPlayMenuItem.Checked;
    private void MarkStart_Click(object? sender, EventArgs e) => Box.ControlPanel.MarkTimeRangeStart();
    private void MarkEnd_Click(object? sender, EventArgs e) => Box.ControlPanel.MarkTimeRangeEnd();
    private void SelectNextRange_Click(object? sender, EventArgs e) => Box.ControlPanel.SelectNextTimeRange();
    private void SelectPrevRange_Click(object? sender, EventArgs e) => Box.ControlPanel.SelectPrevTimeRange();
    private void DeleteRange_Click(object? sender, EventArgs e) => Box.ControlPanel.RemoveSelectedTimeRange();
    private void ClearRanges_Click(object? sender, EventArgs e) => Box.ControlPanel.ClearTimeRanges();
    private void PlaySelectedOnly_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.PlaySelectedTimeRangeOnly = playSelectedOnlyMenuItem.Checked;
    private void RangesEnabled_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.TimeRangesEnabled = rangesEnabledMenuItem.Checked;
    private void Mute_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.Muted = muteMenuItem.Checked;
    private void VolumeUp_Click(object? sender, EventArgs e) => Box.ControlPanel.Volume = Math.Min(100, Box.ControlPanel.Volume + 10);
    private void VolumeDown_Click(object? sender, EventArgs e) => Box.ControlPanel.Volume = Math.Max(0, Box.ControlPanel.Volume - 10);
    private void Still_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.StillEnhancement = stillMenuItem.Checked;
    private void Effects_Click(object? sender, EventArgs e) => new EffectsForm(this).Show(this);

    private void Rotate_Click(object? sender, EventArgs e)
    {
        for (int i = 0; i < Box.Layers.Count; ++i)
            Box.Layers[i].Rotation = (Rotation)(((int)Box.Layers[i].Rotation + 1) % 4);
    }

    private void HardwareOff_Click(object? sender, EventArgs e)
    {
        Box.HardwareDecoding = HardwareDecoding.Off;
        hardwareOffMenuItem.Checked = true;
        hardwareAutoMenuItem.Checked = false;
    }

    private void HardwareAuto_Click(object? sender, EventArgs e)
    {
        Box.HardwareDecoding = HardwareDecoding.Auto;
        hardwareOffMenuItem.Checked = false;
        hardwareAutoMenuItem.Checked = true;
    }

    private void Fullscreen_Click(object? sender, EventArgs e) => Box.Fullscreen = !Box.Fullscreen;
    private void Fit_Click(object? sender, EventArgs e) => Box.Zoom.ZoomFit();
    private void Original_Click(object? sender, EventArgs e) => Box.Zoom.ZoomOriginal();
    private void BuiltinPanel_Click(object? sender, EventArgs e) => SetOwnPanel(false);
    private void OwnPanel_Click(object? sender, EventArgs e) => SetOwnPanel(true);
    private void HoverPreview_CheckedChanged(object? sender, EventArgs e) => Box.ControlPanel.HoverPreview = hoverPreviewMenuItem.Checked;
    private void Minimap_CheckedChanged(object? sender, EventArgs e) => Box.Minimap.Visible = minimapMenuItem.Checked;

    private void Playlist_DoubleClick(object? sender, EventArgs e) => PlayItem(playlist.SelectedIndex);
    private void RemoveFromPlaylist_Click(object? sender, EventArgs e) => RemoveSelected();
    private void ClearPlaylist_Click(object? sender, EventArgs e) => ClearPlaylist();
    private void LayerList_SelectedIndexChanged(object? sender, EventArgs e) => ShowLayer();
    private void RemoveLayer_Click(object? sender, EventArgs e) => RemoveSelectedLayer();

    private void DelayEdit_TextChanged(object? sender, EventArgs e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l && MediaLayers.ParseDelay(DelayEdit.Text, out double d))
        {
            l.Delay = d;
            UpdateLayerItems();
            RefreshAll();
        }
    }

    private void OpacityEdit_ValueChanged(object? sender, EventArgs e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l)
            l.Opacity = OpacityEdit.Value / 100.0;
    }

    private void VisibleCheck_CheckedChanged(object? sender, EventArgs e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l)
        {
            l.Visible = visibleCheck.Checked;
            UpdateLayerItems();
        }
    }
}
