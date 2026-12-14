// An own control panel of WinForms controls (laid out in OwnPanel.Designer.cs); it drives
// Box.ControlPanel like the built-in one.

using System.Globalization;
using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class OwnPanel : UserControl
{
    private readonly LoupeMediaBox? box;
    private bool updating;

    public OwnPanel()
    {
        InitializeComponent();
    }

    public OwnPanel(LoupeMediaBox box) : this()
    {
        this.box = box;
        updating = true;
        speedBox.SelectedIndex = speedBox.Items.IndexOf("1x");
        updating = false;
        UpdateFromBox();
    }

    /// <summary>The box's state into the controls.</summary>
    public void UpdateFromBox()
    {
        if (box == null)
            return;
        var cp = box.ControlPanel;
        updating = true;
        playButton.Text = cp.IsPlaying ? "Pause" : "Play";
        double d = cp.Duration;
        timeTrack.Value = d > 0 ? Math.Clamp((int)(cp.CurrentTime / d * 10000), 0, 10000) : 0;
        timeLabel.Text = $"{PlayerForm.FormatTime(cp.CurrentTime)} / {PlayerForm.FormatTime(d)}";
        repeatCheck.Checked = cp.Repeat;
        volumeTrack.Value = Math.Clamp((int)cp.Volume, 0, 100);
        volumeTrack.Visible = cp.HasAudio;
        updating = false;
    }

    // ---- event handlers (wired in the designer) ----------------------------------------------
    private void Play_Click(object? sender, EventArgs e) => box?.ControlPanel.TogglePlay();
    private void Stop_Click(object? sender, EventArgs e) => box?.ControlPanel.Stop();
    private void PrevFrame_Click(object? sender, EventArgs e) => box?.ControlPanel.PrevFrame();
    private void NextFrame_Click(object? sender, EventArgs e) => box?.ControlPanel.NextFrame();
    private void Mute_Click(object? sender, EventArgs e) { if (box != null) box.ControlPanel.Muted = !box.ControlPanel.Muted; }
    private void Fullscreen_Click(object? sender, EventArgs e) { if (box != null) box.Fullscreen = !box.Fullscreen; }

    private void TimeTrack_Scroll(object? sender, EventArgs e)
    {
        if (!updating && box != null)
            box.ControlPanel.CurrentTime = timeTrack.Value / 10000.0 * box.ControlPanel.Duration;
    }

    private void Speed_SelectedIndexChanged(object? sender, EventArgs e)
    {
        if (!updating && box != null && speedBox.SelectedItem is string s)
            box.ControlPanel.Speed = double.Parse(s.TrimEnd('x'), CultureInfo.InvariantCulture);
    }

    private void Repeat_CheckedChanged(object? sender, EventArgs e)
    {
        if (!updating && box != null)
            box.ControlPanel.Repeat = repeatCheck.Checked;
    }

    private void VolumeTrack_Scroll(object? sender, EventArgs e)
    {
        if (!updating && box != null)
            box.ControlPanel.Volume = volumeTrack.Value;
    }
}
