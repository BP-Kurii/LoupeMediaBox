// The effects dialog: one slider per layer effect (the rows are made from EffectList, the rest
// is laid out in EffectsWindow.xaml). The values go to every file of the player.

using System.Windows;
using System.Windows.Controls;
using Lmb;

namespace Lmb.Demo.MediaPlayer;

public partial class EffectsWindow : Window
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

    private readonly Dictionary<string, Slider> sliders = new();

    public EffectsWindow()
    {
        InitializeComponent();
    }

    public EffectsWindow(PlayerWindow player) : this()
    {
        Owner = player;
        foreach (var (label, name, min, max, def) in EffectList)
        {
            table.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var text = new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 8, 0) };
            var s = new Slider { Minimum = min, Maximum = max, Value = player.Effects.GetValueOrDefault(name, def), Width = 260, Margin = new Thickness(0, 2, 0, 2) };
            s.ValueChanged += (_, e) => player.SetEffect(name, e.NewValue);
            Grid.SetRow(text, table.RowDefinitions.Count - 1);
            Grid.SetRow(s, table.RowDefinitions.Count - 1);
            Grid.SetColumn(s, 1);
            table.Children.Add(text);
            table.Children.Add(s);
            sliders[name] = s;
        }
    }

    /// <summary>Sets one effect like its slider would.</summary>
    public void SetValue(string name, double value) => sliders[name].Value = value;

    private void Reset_Click(object sender, RoutedEventArgs e)
    {
        foreach (var (_, name, _, _, def) in EffectList)
            SetValue(name, def);
    }
}
