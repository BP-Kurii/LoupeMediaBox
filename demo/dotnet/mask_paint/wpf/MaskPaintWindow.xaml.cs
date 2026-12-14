// The Mask Paint window: a label map over the image (class colors with an opacity), a
// pixel-exact brush with the library's brush cursor, an eraser, a fill by color, undo/redo,
// the mask as a gray PNG. The controls are laid out in MaskPaintWindow.xaml.

using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Lmb;
using WColor = System.Windows.Media.Color;

namespace Lmb.Demo.MaskPaint;

public partial class MaskPaintWindow : Window
{
    public readonly MaskCore Core;
    private readonly Dictionary<MaskTool, RadioButton> tools;
    private bool updating;

    public MaskPaintWindow()
    {
        InitializeComponent();
        Core = new MaskCore(View.Box, RefreshAll, m => status.Text = m);
        View.Box.EditHover += (_, e) => ShowPixel(e.X, e.Y);
        View.Box.EditMove += (_, e) => ShowPixel(e.X, e.Y);

        tools = new()
        {
            [MaskTool.Hand] = handRadio, [MaskTool.Brush] = brushRadio, [MaskTool.Eraser] = eraserRadio, [MaskTool.Fill] = fillRadio,
            [MaskTool.SelectRect] = selectRectRadio, [MaskTool.SelectEllipse] = selectEllipseRadio,
            [MaskTool.SelectLasso] = selectLassoRadio, [MaskTool.SelectWand] = selectWandRadio,
        };
        foreach (var (tool, radio) in tools)
            radio.Checked += (_, _) => { if (!updating) Core.SetTool(tool); };
        for (int i = 0; i < MaskCore.Classes.Length; ++i)
        {
            var c = MaskCore.Classes[i];
            var row = new StackPanel { Orientation = Orientation.Horizontal };
            row.Children.Add(new Border { Width = 14, Height = 14, Margin = new Thickness(0, 0, 6, 0), Background = new SolidColorBrush(WColor.FromArgb(c.A, c.R, c.G, c.B)) });
            row.Children.Add(new TextBlock { Text = $"{i}  {c.Name}" });
            classList.Items.Add(row);
        }
        radiusSlider.Value = Core.Radius;
        toleranceSlider.Value = Core.Tolerance;
        UpdateSliderLabels();

        // the tool panel goes into the box's right dock area
        root.Children.Remove(toolPanel);
        View.SetDockWidget(DockSide.Right, toolPanel);
        View.Box.Docks.Right.Mode = DockMode.Pinned;
        View.Box.Docks.Right.Size = 220;

        Bind("Ctrl+O", () => OpenImage_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+L", () => LoadMask_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+S", () => SaveMask_Click(this, new RoutedEventArgs()));
        Bind("Ctrl+Z", Core.Undo);
        Bind("Ctrl+Y", Core.Redo);
        Bind("Ctrl+D0", View.Box.Zoom.ZoomFit);
        Bind("Ctrl+D1", View.Box.Zoom.ZoomOriginal);
        DemoMenus.Add(this, Core.Actions(), new Dictionary<string, MenuItem> { ["Edit"] = editMenu, ["Select"] = selectMenu }); // (copy, paste, the selection, ...)
        RefreshAll();
    }

    private void Bind(string gesture, Action run) =>
        InputBindings.Add(new KeyBinding(new Relay(run), (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(gesture)!));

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
            r.IsChecked = t == Core.Tool;
        classList.SelectedIndex = Core.ActiveClass;
        updating = false;
    }

    private void UpdateSliderLabels()
    {
        radiusLabel.Text = $"Brush radius (px): {radiusSlider.Value:0}";
        toleranceLabel.Text = $"Fill tolerance: {toleranceSlider.Value:0}";
        opacityLabel.Text = $"Mask opacity %: {opacitySlider.Value:0}";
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
    private void OpenImage_Click(object sender, RoutedEventArgs e) { if (PickFile("Open image") is string f) Core.OpenImage(f); }
    private void LoadMask_Click(object sender, RoutedEventArgs e) { if (PickFile("Load mask") is string f) Core.LoadMask(f); }
    private void SaveMask_Click(object sender, RoutedEventArgs e) { if (SaveFile("Save mask", "mask.png") is string f) Core.SaveMask(f); }
    private void SaveOverlay_Click(object sender, RoutedEventArgs e) { if (SaveFile("Save overlay", "overlay.png") is string f) Core.SaveOverlay(f); }
    private void Quit_Click(object sender, RoutedEventArgs e) => Close();
    private void Undo_Click(object sender, RoutedEventArgs e) => Core.Undo();
    private void Redo_Click(object sender, RoutedEventArgs e) => Core.Redo();
    private void SmallerBrush_Click(object sender, RoutedEventArgs e) => radiusSlider.Value = Math.Max(radiusSlider.Minimum, radiusSlider.Value - 1);
    private void LargerBrush_Click(object sender, RoutedEventArgs e) => radiusSlider.Value = Math.Min(radiusSlider.Maximum, radiusSlider.Value + 1);
    private void Fit_Click(object sender, RoutedEventArgs e) => View.Box.Zoom.ZoomFit();
    private void Original_Click(object sender, RoutedEventArgs e) => View.Box.Zoom.ZoomOriginal();
    private void PixelGrid_Click(object sender, RoutedEventArgs e) => View.Box.Editing.PixelGrid = pixelGridItem.IsChecked;

    private void ClassList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!updating && Core != null && classList.SelectedIndex >= 0)
            Core.ActiveClass = classList.SelectedIndex;
    }

    // (the sliders report their XAML values while the window is being made: no core yet)
    private void Radius_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (Core == null)
            return;
        Core.SetRadius((int)Math.Round(e.NewValue));
        UpdateSliderLabels();
    }

    private void Tolerance_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (Core == null)
            return;
        Core.Tolerance = (int)Math.Round(e.NewValue);
        UpdateSliderLabels();
    }

    private void Opacity_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (Core == null)
            return;
        Core.SetOverlayOpacity(e.NewValue / 100.0);
        UpdateSliderLabels();
    }

    private void ShowMask_Click(object sender, RoutedEventArgs e) => Core.SetOverlayVisible(showMaskCheck.IsChecked == true);

    private sealed class Relay(Action run) : ICommand
    {
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => run();
    }
}
