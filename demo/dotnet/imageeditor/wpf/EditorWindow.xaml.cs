// The image editor window: tools on the left and the layers panel on the right live in the
// box's dock areas (pinned; Tab hides both): layers and groups, styles, masks, transforms,
// effects, the document, .lmb open/save, export, and brush / eraser / mask painting with undo
// (../EditorCore.cs). The controls are laid out in EditorWindow.xaml.

using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Lmb;

namespace Lmb.Demo.ImageEditor;

public partial class EditorWindow : Window
{
    public readonly EditorCore Core;
    private readonly List<Layer> rows = new();
    private readonly Dictionary<Tool, RadioButton> toolButtons;
    private bool updating, refreshPending;
    public int RefreshCount;

    public LoupeMediaBox Box => View.Box;

    public EditorWindow()
    {
        InitializeComponent();
        Core = new EditorCore(View.Box, ScheduleRefresh, m => status.Text = m);
        toolButtons = new()
        {
            [Tool.Hand] = handRadio, [Tool.Move] = moveRadio, [Tool.Brush] = brushRadio, [Tool.Eraser] = eraserRadio,
            [Tool.MaskHide] = maskHideRadio, [Tool.MaskReveal] = maskRevealRadio, [Tool.SelectRect] = selectRectRadio,
            [Tool.SelectEllipse] = selectEllipseRadio, [Tool.SelectLasso] = selectLassoRadio, [Tool.SelectWand] = selectWandRadio,
            [Tool.Text] = textRadio,
        };
        foreach (var n in Enum.GetNames<BlendMode>())
            blendCombo.Items.Add(n);

        // the two panels live in the box's dock areas (pinned at the edges, Tab hides them)
        root.Children.Remove(toolPanel);
        View.SetDockWidget(DockSide.Left, toolPanel);
        Box.Docks.Left.Mode = DockMode.Pinned;
        Box.Docks.Left.Size = 150;
        root.Children.Remove(layersPanel);
        View.SetDockWidget(DockSide.Right, layersPanel);
        Box.Docks.Right.Mode = DockMode.Pinned;
        Box.Docks.Right.Size = 360;

        Bind("Ctrl+N", () => Core.NewDocument(1920, 1080));
        Bind("Ctrl+O", () => OpenImage_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+S", () => SaveLmb_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+I", () => OpenLayer_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+E", () => Export_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+Z", Core.Undo);
        Bind("Ctrl+D0", Box.Zoom.ZoomFit);
        Bind("Ctrl+D1", Box.Zoom.ZoomOriginal);
        // copy, paste, the selection, the text tool, fullscreen with the panels at the edges, ...
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu, ["Text"] = textMenu, ["View"] = viewMenu });
        RefreshAll();
    }

    private void Bind(string gesture, Action run) =>
        InputBindings.Add(new KeyBinding(new Relay(run), (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(gesture)!));

    private void ScheduleRefresh()
    {
        if (Core is null || refreshPending) // (the core's constructor reports a change before it is assigned; the constructor refreshes at its end)
            return;
        refreshPending = true;
        Dispatcher.BeginInvoke(RefreshAll);
    }

    private void RefreshAll()
    {
        refreshPending = false;
        ++RefreshCount;
        updating = true;
        foreach (var (tool, b) in toolButtons)
            b.IsChecked = tool == Core.Tool;
        rows.Clear();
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
        var c = Core.Current;
        props.IsEnabled = c != null;
        if (c != null)
        {
            var inv = CultureInfo.InvariantCulture;
            nameBox.Text = c.Name;
            opacitySlider.Value = c.Opacity * 100;
            blendCombo.SelectedIndex = (int)c.BlendMode;
            scopeCombo.SelectedIndex = (int)c.BlendScope;
            maskOnCheck.IsChecked = c.MaskEnabled;
            maskInvertedCheck.IsChecked = c.MaskInverted;
            xEdit.Text = c.Transform.X.ToString("0.#", inv);
            yEdit.Text = c.Transform.Y.ToString("0.#", inv);
            scaleEdit.Text = (c.Transform.ScaleX * 100).ToString("0.#", inv);
            angleEdit.Text = c.Transform.Angle.ToString("0.#", inv);
            flipHCheck.IsChecked = c.Transform.FlipHorizontal;
            flipVCheck.IsChecked = c.Transform.FlipVertical;
        }
        updating = false;
    }

    private static double Num(TextBox t, double fallback) =>
        double.TryParse(t.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var v) ? v : fallback;

    private void ApplyTransform()
    {
        var l = Core?.Current;
        if (l == null || updating || l.IsGroup)
            return;
        var t = l.Transform;
        t.X = Num(xEdit, t.X);
        t.Y = Num(yEdit, t.Y);
        t.ScaleX = t.ScaleY = Math.Max(0.01, Num(scaleEdit, t.ScaleX * 100)) / 100.0;
        t.Angle = Num(angleEdit, t.Angle);
        t.FlipHorizontal = flipHCheck.IsChecked == true;
        t.FlipVertical = flipVCheck.IsChecked == true;
    }

    private string? PickFile(string title)
    {
        var dlg = new Microsoft.Win32.OpenFileDialog { Title = title };
        return dlg.ShowDialog(this) == true ? dlg.FileName : null;
    }

    private string? SaveFile(string title, string suggested)
    {
        var dlg = new Microsoft.Win32.SaveFileDialog { Title = title, FileName = suggested };
        return dlg.ShowDialog(this) == true ? dlg.FileName : null;
    }

    // ---- event handlers (wired in the XAML) ---------------------------------------------------
    // (the sliders and combo boxes report their XAML values while the window is being made: no core yet)
    private void ToolRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (updating || Core == null)
            return;
        foreach (var (tool, b) in toolButtons)
            if (b == sender)
                Core.SetTool(tool);
    }

    private void Size_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e) { if (Core != null) Box.Editing.BrushRadius = e.NewValue; }
    private void Strength_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e) { if (Core != null) Core.Strength = e.NewValue / 100.0; }

    // the color swatches carry their color in Tag ("r,g,b")
    private void Swatch_Click(object sender, RoutedEventArgs e)
    {
        var c = ((string)((Button)sender).Tag).Split(',').Select(byte.Parse).ToArray();
        Core.Color = (c[0], c[1], c[2], 255);
    }

    private void AddLayer_Click(object sender, RoutedEventArgs e) => Core.AddEmptyLayer();
    private void AddGroup_Click(object sender, RoutedEventArgs e) => Core.AddGroup();

    private void OpenLayer_Click(object sender, RoutedEventArgs e)
    {
        var f = PickFile("Import as layer");
        if (f != null)
            Core.ImportLayer(f);
    }

    private void Up_Click(object sender, RoutedEventArgs e) => Core.MoveCurrent(+1);
    private void Down_Click(object sender, RoutedEventArgs e) => Core.MoveCurrent(-1);
    private void IntoGroup_Click(object sender, RoutedEventArgs e) => Core.IntoGroupBelow();
    private void OutOfGroup_Click(object sender, RoutedEventArgs e) => Core.OutOfGroup();
    private void RemoveLayer_Click(object sender, RoutedEventArgs e) => Core.RemoveCurrent();
    private void Visible_Click(object sender, RoutedEventArgs e) { if (Core.Current != null) Core.Current.Visible = !Core.Current.Visible; }

    private void LayerList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        int i = layerList.SelectedIndex;
        if (!updating && Core != null && i >= 0 && i < rows.Count && rows[i] != Core.Current)
            Core.Select(rows[i]);
    }

    private void NameBox_LostFocus(object sender, RoutedEventArgs e)
    {
        if (Core?.Current != null && !updating)
        {
            Core.Current.Name = nameBox.Text;
            ScheduleRefresh();
        }
    }

    private void Opacity_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e) { if (Core?.Current != null && !updating) Core.Current.Opacity = e.NewValue / 100.0; }

    private void Blend_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Core?.Current != null && !updating && blendCombo.SelectedIndex >= 0)
        {
            Core.Current.BlendMode = (BlendMode)blendCombo.SelectedIndex;
            ScheduleRefresh();
        }
    }

    private void Scope_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (Core?.Current != null && !updating && scopeCombo.SelectedIndex >= 0)
            Core.Current.BlendScope = (BlendScope)scopeCombo.SelectedIndex;
    }

    private void AddMask_Click(object sender, RoutedEventArgs e) => Core.AddMask(Core.Current);

    private void RemoveMask_Click(object sender, RoutedEventArgs e)
    {
        Core.Current?.ClearMask();
        ScheduleRefresh();
    }

    private void MaskOn_Click(object sender, RoutedEventArgs e) { if (Core.Current != null && !updating) Core.Current.MaskEnabled = maskOnCheck.IsChecked == true; }
    private void MaskInverted_Click(object sender, RoutedEventArgs e) { if (Core.Current != null && !updating) Core.Current.MaskInverted = maskInvertedCheck.IsChecked == true; }

    private void TransformEdit_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == System.Windows.Input.Key.Enter)
            ApplyTransform();
    }

    private void Transform_Click(object sender, RoutedEventArgs e) => ApplyTransform();

    private void ResetTransform_Click(object sender, RoutedEventArgs e)
    {
        Core.Current?.Transform.Reset();
        ScheduleRefresh();
    }

    private void Effects_Click(object sender, RoutedEventArgs e)
    {
        if (Core.Current != null)
            new EffectsWindow(Core, Core.Current) { Owner = this }.Show();
    }

    private void LayerStyle_Click(object sender, RoutedEventArgs e)
    {
        if (!Core.StyleBegin())
            return;
        var dlg = new WpfStyleDialog(new StyleModel(Core.StyleValue, Core.SetStyleValue, Core.StyleLoadPattern, Core.StyleEntriesForDialog, Core.StyleAddMore, Core.StyleRemoveMore)) { Owner = this };
        if (dlg.ShowDialog() == true)
            Core.StyleCommit();
        else
            Core.StyleCancel();
    }

    private void New_Click(object sender, RoutedEventArgs e) => Core.NewDocument(1920, 1080);

    private void OpenImage_Click(object sender, RoutedEventArgs e)
    {
        var f = PickFile("Open image (PSD/TIFF with layers)");
        if (f != null)
            Core.OpenImage(f);
    }

    private void OpenLmb_Click(object sender, RoutedEventArgs e)
    {
        var f = PickFile("Open document");
        if (f != null)
            Core.OpenLmb(f);
    }

    private void SaveLmb_Click(object sender, RoutedEventArgs e)
    {
        var f = SaveFile("Save document", "picture.lmb");
        if (f != null)
            Core.SaveLmb(f);
    }

    private void Export_Click(object sender, RoutedEventArgs e)
    {
        var f = SaveFile("Export", "picture.png");
        if (f != null)
            Core.ExportPicture(f);
    }

    private void ExportLayer_Click(object sender, RoutedEventArgs e)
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
            status.Text = ex.Message;
        }
    }

    private void Quit_Click(object sender, RoutedEventArgs e) => Close();
    private void Undo_Click(object sender, RoutedEventArgs e) => Core.Undo();
    private void Grow_Click(object sender, RoutedEventArgs e) => Box.Document.SetSize(Box.Document.Size.Width + 100, Box.Document.Size.Height + 100);
    private void TurnRight_Click(object sender, RoutedEventArgs e) => Box.Document.Turn(1);
    private void TurnLeft_Click(object sender, RoutedEventArgs e) => Box.Document.Turn(-1);
    private void AutomaticSize_Click(object sender, RoutedEventArgs e) => Box.Document.Reset();
    private void Fit_Click(object sender, RoutedEventArgs e) => Box.Zoom.ZoomFit();
    private void Original_Click(object sender, RoutedEventArgs e) => Box.Zoom.ZoomOriginal();
    private void PixelGrid_Click(object sender, RoutedEventArgs e) => Box.Editing.PixelGrid = pixelGridItem.IsChecked;
    private void Minimap_Click(object sender, RoutedEventArgs e) => Box.Minimap.Visible = minimapItem.IsChecked;
    private void Nearest_Click(object sender, RoutedEventArgs e) => Box.Zoom.Interpolation = nearestItem.IsChecked ? Interpolation.Nearest : Interpolation.Auto;
    private void TogglePanels_Click(object sender, RoutedEventArgs e) => Box.Docks.ToggleAll();

    private sealed class Relay(Action run) : ICommand
    {
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => run();
    }
}
