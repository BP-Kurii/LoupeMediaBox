// The layer effects dialog: one slider per effect of EditorCore.Effects (made in code, the
// window itself is EffectsWindow.xaml).

using System.Windows;
using System.Windows.Controls;
using Lmb;

namespace Lmb.Demo.ImageEditor;

public partial class EffectsWindow : Window
{
    private readonly Dictionary<string, Slider> sliders = new();

    public EffectsWindow()
    {
        InitializeComponent();
    }

    public EffectsWindow(EditorCore core, Layer layer) : this()
    {
        Title = "Effects: " + layer.Name;
        foreach (var (label, prop, min, max) in EditorCore.Effects)
        {
            table.Children.Add(new TextBlock { Text = label });
            var s = new Slider { Minimum = min, Maximum = max, Width = 280, Value = (double)typeof(Adjustments).GetProperty(prop)!.GetValue(layer.Adjustments)! };
            s.ValueChanged += (_, e) => core.SetEffect(prop, e.NewValue);
            table.Children.Add(s);
            sliders[prop] = s;
        }
    }

    /// <summary>Sets one effect like its slider would.</summary>
    public void SetValue(string name, double value) => sliders[name].Value = value;
}
