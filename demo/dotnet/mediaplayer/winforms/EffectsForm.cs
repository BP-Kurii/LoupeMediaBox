// The effects dialog: one slider per layer effect (the rows are made from EffectList, the rest
// is laid out in EffectsForm.Designer.cs). The values go to every file of the player.

using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class EffectsForm : Form
{
    public static readonly (string Label, string Name, double Min, double Max, double Def)[] EffectList =
    {
        ("Brightness", nameof(Adjustments.Brightness), -1, 1, 0), ("Contrast", nameof(Adjustments.Contrast), 0, 3, 1),
        ("Gamma", nameof(Adjustments.Gamma), 0.2, 3, 1), ("Saturation", nameof(Adjustments.Saturation), 0, 3, 1),
        ("Hue", nameof(Adjustments.Hue), -180, 180, 0), ("Shadows", nameof(Adjustments.Shadows), 0, 1, 0),
        ("Highlights", nameof(Adjustments.Highlights), 0, 1, 0), ("Sharpen", nameof(Adjustments.Sharpen), 0, 3, 0),
        ("Denoise (spatial)", nameof(Adjustments.DenoiseLumaSpatial), 0, 10, 0),
        ("Denoise (over time)", nameof(Adjustments.DenoiseLumaTemporal), 0, 10, 0),
        ("Anti-flicker (frames)", nameof(Adjustments.AntiFlicker), 0, 50, 0), ("Deblock", nameof(Adjustments.Deblock), 0, 1, 0),
        ("Deband", nameof(Adjustments.Deband), 0, 1, 0), ("Deblur (paused)", nameof(Adjustments.Deblur), 0, 1, 0),
    };

    private readonly PlayerForm? player;
    private readonly Dictionary<string, TrackBar> bars = new();

    public EffectsForm()
    {
        InitializeComponent();
    }

    public EffectsForm(PlayerForm player) : this()
    {
        this.player = player;
        table.SuspendLayout();
        table.Controls.Remove(resetButton); // (it goes after the rows)
        foreach (var (label, name, min, max, def) in EffectList)
        {
            table.Controls.Add(new Label { Text = label, AutoSize = true, Anchor = AnchorStyles.Left });
            var bar = new TrackBar { Minimum = 0, Maximum = 1000, TickStyle = TickStyle.None, Width = 260 };
            bar.Value = ToBar(player.Effects.GetValueOrDefault(name, def), min, max);
            bar.Scroll += (_, _) => player.SetEffect(name, min + (max - min) * bar.Value / 1000.0);
            table.Controls.Add(bar);
            bars[name] = bar;
        }
        table.Controls.Add(resetButton);
        table.ResumeLayout();
    }

    private static int ToBar(double v, double min, double max) => Math.Clamp((int)Math.Round((v - min) / (max - min) * 1000), 0, 1000);

    /// <summary>Sets one effect like its slider would.</summary>
    public void SetValue(string name, double value)
    {
        var (_, _, min, max, _) = EffectList.First(x => x.Name == name);
        bars[name].Value = ToBar(value, min, max);
        player?.SetEffect(name, min + (max - min) * bars[name].Value / 1000.0);
    }

    private void Reset_Click(object? sender, EventArgs e)
    {
        foreach (var (_, name, _, _, def) in EffectList)
            SetValue(name, def);
    }
}
