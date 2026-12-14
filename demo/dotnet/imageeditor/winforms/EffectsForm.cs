// The layer effects dialog: one slider per effect of EditorCore.Effects (the rows are made in
// code, the rest is laid out in EffectsForm.Designer.cs).

using Lmb;

namespace Lmb.Demo.ImageEditor;

public partial class EffectsForm : Form
{
    private readonly EditorCore? core;
    private readonly Dictionary<string, TrackBar> bars = new();

    public EffectsForm()
    {
        InitializeComponent();
    }

    public EffectsForm(EditorCore core, Layer layer) : this()
    {
        this.core = core;
        Text = "Effects: " + layer.Name;
        table.SuspendLayout();
        foreach (var (label, prop, min, max) in EditorCore.Effects)
        {
            table.Controls.Add(new Label { Text = label, AutoSize = true, Anchor = AnchorStyles.Left });
            var bar = new TrackBar { Minimum = 0, Maximum = 1000, TickStyle = TickStyle.None, Width = 260 };
            double v = (double)typeof(Adjustments).GetProperty(prop)!.GetValue(layer.Adjustments)!;
            bar.Value = ToBar(v, min, max);
            bar.Scroll += (_, _) => core.SetEffect(prop, min + (max - min) * bar.Value / 1000.0);
            table.Controls.Add(bar);
            bars[prop] = bar;
        }
        table.ResumeLayout();
    }

    private static int ToBar(double v, double min, double max) => Math.Clamp((int)Math.Round((v - min) / (max - min) * 1000), 0, 1000);

    /// <summary>Sets one effect like its slider would.</summary>
    public void SetValue(string name, double value)
    {
        var (_, _, min, max) = EditorCore.Effects.First(x => x.Name == name);
        bars[name].Value = ToBar(value, min, max);
        core?.SetEffect(name, min + (max - min) * bars[name].Value / 1000.0);
    }
}
