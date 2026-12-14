// The media player window: a playlist (right, drag & drop from Explorer, double click), more
// files at once as layers with a start delay each (below the playlist), the built-in control
// panel or an own one (OwnPanel), time ranges, speed, volume, fullscreen, the enhanced still
// frame and the layer effects (EffectsWindow). The controls are laid out in PlayerWindow.xaml.

using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class PlayerWindow : Window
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

    public PlayerWindow()
    {
        InitializeComponent();
        var box = Box;
        box.FullscreenHideCursor = true;
        box.MediaEnd += (_, _) => Dispatcher.BeginInvoke(() => PlaylistStep(+1, true));
        box.MediaLoaded += (_, _) => RefreshAll();
        box.MediaError += (_, e) => status.Text = e.Text;
        box.TimeUpdate += (_, _) => RefreshAll();
        box.Play += (_, _) => RefreshAll();
        box.Pause += (_, _) => RefreshAll();
        Layers = new MediaLayers(box, ApplyEffects);
        var cp = box.ControlPanel;
        Bind("Ctrl+O", () => Open_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+L", () => AddLayers(PickFiles("Add as layer")));
        Bind("Ctrl+S", () => SaveFrame_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+PageDown", () => PlaylistStep(+1, false));
        Bind("Ctrl+PageUp", () => PlaylistStep(-1, false));
        Bind("Ctrl+Up", () => cp.Volume = Math.Min(100, cp.Volume + 10));
        Bind("Ctrl+Down", () => cp.Volume = Math.Max(0, cp.Volume - 10));
        Bind("Ctrl+E", () => new EffectsWindow(this).Show());
        Bind("Ctrl+R", () => Rotate_Click(this, new RoutedEventArgs()));
        Bind("F11", () => box.Fullscreen = !box.Fullscreen);
        Bind("Ctrl+D0", box.Zoom.ZoomFit);
        Bind("Ctrl+D1", box.Zoom.ZoomOriginal);
        ShowLayer();
    }

    private void Bind(string gesture, Action run) =>
        InputBindings.Add(new KeyBinding(new Relay(run), (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(gesture)!));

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
        Title = $"{Path.GetFileName(files[row])} - LoupeMediaBox Media Player";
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
            if (atEnd && loopCheck.IsChecked != true)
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
        if (showing || Layers == null)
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
        builtinPanelItem.IsChecked = !own;
        ownPanelItem.IsChecked = own;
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
        status.Text = $"{l.Size.Width} x {l.Size.Height}   {FormatTime(cp.CurrentTime)} / {FormatTime(cp.Duration)}   {cp.Speed:g}x" +
                      (l.IsHardwareDecoded ? "   GPU" : "") + (l.IsStillEnhanced ? "   enhanced still" : "") +
                      (box.Layers.Count > 1 ? $"   {box.Layers.Count} layers" : "");
    }

    // ---- event handlers (wired in the XAML) ---------------------------------------------------
    private void Window_Drop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] dropped)
            AddFiles(dropped, Box.Layers.Count == 0);
    }

    private void Open_Click(object sender, RoutedEventArgs e)
    {
        var f = PickFiles("Open");
        if (f.Length == 0)
            return;
        ClearPlaylist();
        AddFiles(f, true);
    }

    private void AddToPlaylist_Click(object sender, RoutedEventArgs e) => AddFiles(PickFiles("Add to playlist"), false);
    private void AddLayer_Click(object sender, RoutedEventArgs e) => AddLayers(PickFiles("Add as layer"));

    private void SaveFrame_Click(object sender, RoutedEventArgs e)
    {
        var dlg = new Microsoft.Win32.SaveFileDialog { FileName = "frame.png" };
        if (dlg.ShowDialog(this) != true)
            return;
        try
        {
            Box.Save(dlg.FileName);
        }
        catch (IOException ex)
        {
            status.Text = ex.Message;
        }
    }

    private void Quit_Click(object sender, RoutedEventArgs e) => Close();
    private void PlayPause_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.TogglePlay();
    private void Stop_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.Stop();
    private void NextFrame_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.NextFrame();
    private void PrevFrame_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.PrevFrame();
    private void NextInPlaylist_Click(object sender, RoutedEventArgs e) => PlaylistStep(+1, false);
    private void PrevInPlaylist_Click(object sender, RoutedEventArgs e) => PlaylistStep(-1, false);

    // the speed items carry their factor in Tag ("1.5")
    private void Speed_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuItem item)
            return;
        foreach (var other in speedMenu.Items.OfType<MenuItem>())
            other.IsChecked = other == item;
        Box.ControlPanel.Speed = double.Parse((string)item.Tag, CultureInfo.InvariantCulture);
    }

    private void Repeat_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.Repeat = repeatItem.IsChecked;
    private void AutoPlay_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.AutoPlay = autoPlayItem.IsChecked;
    private void MarkStart_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.MarkTimeRangeStart();
    private void MarkEnd_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.MarkTimeRangeEnd();
    private void SelectNextRange_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.SelectNextTimeRange();
    private void SelectPrevRange_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.SelectPrevTimeRange();
    private void DeleteRange_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.RemoveSelectedTimeRange();
    private void ClearRanges_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.ClearTimeRanges();
    private void PlaySelectedOnly_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.PlaySelectedTimeRangeOnly = playSelectedOnlyItem.IsChecked;
    private void RangesEnabled_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.TimeRangesEnabled = rangesEnabledItem.IsChecked;
    private void Mute_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.Muted = muteItem.IsChecked;
    private void VolumeUp_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.Volume = Math.Min(100, Box.ControlPanel.Volume + 10);
    private void VolumeDown_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.Volume = Math.Max(0, Box.ControlPanel.Volume - 10);
    private void Still_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.StillEnhancement = stillItem.IsChecked;
    private void Effects_Click(object sender, RoutedEventArgs e) => new EffectsWindow(this).Show();

    private void Rotate_Click(object sender, RoutedEventArgs e)
    {
        for (int i = 0; i < Box.Layers.Count; ++i)
            Box.Layers[i].Rotation = (Rotation)(((int)Box.Layers[i].Rotation + 1) % 4);
    }

    private void HardwareOff_Click(object sender, RoutedEventArgs e)
    {
        Box.HardwareDecoding = HardwareDecoding.Off;
        hardwareOffItem.IsChecked = true;
        hardwareAutoItem.IsChecked = false;
    }

    private void HardwareAuto_Click(object sender, RoutedEventArgs e)
    {
        Box.HardwareDecoding = HardwareDecoding.Auto;
        hardwareOffItem.IsChecked = false;
        hardwareAutoItem.IsChecked = true;
    }

    private void Fullscreen_Click(object sender, RoutedEventArgs e) => Box.Fullscreen = !Box.Fullscreen;
    private void Fit_Click(object sender, RoutedEventArgs e) => Box.Zoom.ZoomFit();
    private void Original_Click(object sender, RoutedEventArgs e) => Box.Zoom.ZoomOriginal();
    private void BuiltinPanel_Click(object sender, RoutedEventArgs e) => SetOwnPanel(false);
    private void OwnPanel_Click(object sender, RoutedEventArgs e) => SetOwnPanel(true);
    private void HoverPreview_Click(object sender, RoutedEventArgs e) => Box.ControlPanel.HoverPreview = hoverPreviewItem.IsChecked;
    private void Minimap_Click(object sender, RoutedEventArgs e) => Box.Minimap.Visible = minimapItem.IsChecked;

    private void Playlist_MouseDoubleClick(object sender, MouseButtonEventArgs e) => PlayItem(playlist.SelectedIndex);
    private void RemoveFromPlaylist_Click(object sender, RoutedEventArgs e) => RemoveSelected();
    private void ClearPlaylist_Click(object sender, RoutedEventArgs e) => ClearPlaylist();
    private void LayerList_SelectionChanged(object sender, SelectionChangedEventArgs e) => ShowLayer();
    private void RemoveLayer_Click(object sender, RoutedEventArgs e) => RemoveSelectedLayer();

    // (the editors report their XAML values while the window is being made: no layers yet)
    private void DelayEdit_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l && MediaLayers.ParseDelay(DelayEdit.Text, out double d))
        {
            l.Delay = d;
            UpdateLayerItems();
            RefreshAll();
        }
    }

    private void OpacityEdit_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l)
            l.Opacity = e.NewValue / 100.0;
    }

    private void VisibleCheck_Changed(object sender, RoutedEventArgs e)
    {
        if (!showing && Layers?.At(LayerList.SelectedIndex) is Layer l)
        {
            l.Visible = visibleCheck.IsChecked == true;
            UpdateLayerItems();
        }
    }

    private sealed class Relay(Action run) : ICommand
    {
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => run();
    }
}
