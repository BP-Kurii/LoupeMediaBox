// An own control panel of WPF controls (laid out in OwnPanel.xaml); it drives
// Box.ControlPanel like the built-in one.

using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class OwnPanel : UserControl
{
    private readonly LoupeMediaBox? box;
    private bool updating = true; // (the XAML values arrive while the panel is being made)

    public OwnPanel()
    {
        InitializeComponent();
        updating = false;
    }

    public OwnPanel(LoupeMediaBox box) : this()
    {
        this.box = box;
        UpdateFromBox();
    }

    /// <summary>The box's state into the controls.</summary>
    public void UpdateFromBox()
    {
        if (box == null)
            return;
        var cp = box.ControlPanel;
        updating = true;
        playButton.Content = cp.IsPlaying ? "Pause" : "Play";
        double d = cp.Duration;
        timeSlider.Value = d > 0 ? cp.CurrentTime / d * 10000 : 0;
        timeLabel.Text = $"{PlayerWindow.FormatTime(cp.CurrentTime)} / {PlayerWindow.FormatTime(d)}";
        repeatCheck.IsChecked = cp.Repeat;
        volumeSlider.Value = cp.Volume;
        volumeSlider.Visibility = cp.HasAudio ? Visibility.Visible : Visibility.Collapsed;
        updating = false;
    }

    // ---- event handlers (wired in the XAML) ---------------------------------------------------
    private void Play_Click(object sender, RoutedEventArgs e) => box?.ControlPanel.TogglePlay();
    private void Stop_Click(object sender, RoutedEventArgs e) => box?.ControlPanel.Stop();
    private void PrevFrame_Click(object sender, RoutedEventArgs e) => box?.ControlPanel.PrevFrame();
    private void NextFrame_Click(object sender, RoutedEventArgs e) => box?.ControlPanel.NextFrame();
    private void Mute_Click(object sender, RoutedEventArgs e) { if (box != null) box.ControlPanel.Muted = !box.ControlPanel.Muted; }
    private void Fullscreen_Click(object sender, RoutedEventArgs e) { if (box != null) box.Fullscreen = !box.Fullscreen; }
    private void Repeat_Click(object sender, RoutedEventArgs e) { if (box != null) box.ControlPanel.Repeat = repeatCheck.IsChecked == true; }

    private void Speed_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!updating && box != null && speedBox.SelectedItem is ComboBoxItem { Tag: string s })
            box.ControlPanel.Speed = double.Parse(s, CultureInfo.InvariantCulture);
    }

    private void Volume_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!updating && box != null)
            box.ControlPanel.Volume = e.NewValue;
    }

    private void Time_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!updating && box != null)
            box.ControlPanel.CurrentTime = e.NewValue / 10000.0 * box.ControlPanel.Duration;
    }
}
