// The image editor's "Layer Style" dialog for WPF: the effects on the left (a check = on),
// the chosen effect's settings on the right; every change goes straight to the layer.

using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;

namespace Lmb.Demo;

public sealed class WpfStyleDialog : Window
{
    private readonly StyleModel model;
    private readonly ListBox list = new() { Width = 200 };
    private readonly StackPanel page = new() { Margin = new Thickness(8) };
    private readonly List<Action> refreshers = new();
    private List<StyleEntry> entries = new();
    private int shown = -1;
    private bool updating;

    public WpfStyleDialog(StyleModel model)
    {
        this.model = model;
        Title = "Layer Style";
        Width = 680;
        Height = 560;
        list.SelectionChanged += (_, _) => Show(list.SelectedIndex);
        var ok = new Button { Content = "OK", IsDefault = true, Width = 80, Margin = new Thickness(0, 0, 6, 0) };
        ok.Click += (_, _) => DialogResult = true;
        var cancel = new Button { Content = "Cancel", IsCancel = true, Width = 80 };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(8) };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        var root = new DockPanel();
        DockPanel.SetDock(buttons, System.Windows.Controls.Dock.Bottom);
        root.Children.Add(buttons);
        DockPanel.SetDock(list, System.Windows.Controls.Dock.Left);
        root.Children.Add(list);
        root.Children.Add(new ScrollViewer { Content = page });
        Content = root;
        FillList();
        list.SelectedIndex = 0;
    }

    private void FillList()
    {
        int sel = list.SelectedIndex;
        entries = model.Entries;
        list.ItemsSource = entries.Select(e => (e.Prefix.Length == 0 ? "" : model.IsOn(e) ? "☑ " : "☐ ") + e.Label).ToList();
        list.SelectedIndex = sel;
    }

    public void Show(int index)
    {
        if (index < 0 || index >= entries.Count)
            return;
        if (list.SelectedIndex != index) // (the list shows which; its change comes back here)
        {
            list.SelectedIndex = index;
            return;
        }
        page.Children.Clear();
        refreshers.Clear();
        shown = index;
        var entry = entries[index];
        if (entry.CanAdd) // more of this kind
        {
            var more = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 0, 0, 6) };
            var add = new Button { Content = "Add another", Padding = new Thickness(8, 2, 8, 2) };
            add.Click += (_, _) => More(true);
            more.Children.Add(add);
            if (entry.CanRemove)
            {
                var remove = new Button { Content = "Remove", Padding = new Thickness(8, 2, 8, 2), Margin = new Thickness(6, 0, 0, 0) };
                remove.Click += (_, _) => More(false);
                more.Children.Add(remove);
            }
            page.Children.Add(more);
        }
        foreach (var f in entry.Section["fields"]!.AsArray().Select(x => (JsonObject)x!))
        {
            string path = StyleModel.PathOf(entry, f), type = (string)f["type"]!;
            FrameworkElement editor;
            switch (type)
            {
                case "bool":
                {
                    var c = new CheckBox();
                    c.Click += (_, _) => Set(path, c.IsChecked == true);
                    refreshers.Add(() => c.IsChecked = model.Get(path)?.GetValue<bool>() == true);
                    editor = c;
                    break;
                }
                case "number":
                {
                    var t = new TextBox { Width = 140 };
                    t.LostFocus += (_, _) =>
                    {
                        if (StyleModel.ParseNumber(t.Text, f, out double v))
                            Set(path, v);
                        else
                            Refresh();
                    };
                    refreshers.Add(() => t.Text = StyleModel.Number(model.Get(path)?.GetValue<double>() ?? 0));
                    editor = t;
                    break;
                }
                case "color":
                {
                    // a swatch that opens the color picker, plus the value as text
                    var swatch = new Border { Width = 28, Height = 18, BorderThickness = new Thickness(1), BorderBrush = System.Windows.Media.Brushes.Gray };
                    var pick = new Button { Content = swatch, Padding = new Thickness(2), Margin = new Thickness(0, 0, 4, 0) };
                    var t = new TextBox { Width = 110, VerticalContentAlignment = VerticalAlignment.Center };
                    pick.Click += (_, _) =>
                    {
                        var picker = new WpfColorWindow((string?)model.Get(path)) { Owner = this };
                        if (picker.ShowDialog() == true)
                            Set(path, picker.Value);
                    };
                    t.LostFocus += (_, _) => { if (StyleModel.ValidColor(t.Text)) Set(path, t.Text); else Refresh(); };
                    refreshers.Add(() =>
                    {
                        t.Text = (string?)model.Get(path);
                        swatch.Background = WpfColorWindow.Brush(StyleModel.Rgba(t.Text));
                    });
                    var both = new StackPanel { Orientation = Orientation.Horizontal };
                    both.Children.Add(pick);
                    both.Children.Add(t);
                    editor = both;
                    break;
                }
                default:
                {
                    var (names, values) = model.Presets(f);
                    var cb = new ComboBox { ItemsSource = names, Width = 200 };
                    cb.SelectionChanged += (_, _) => { if (cb.SelectedIndex >= 0 && !updating) Choose(path, values[cb.SelectedIndex]); };
                    refreshers.Add(() => cb.SelectedIndex = StyleModel.IndexOf(values, model.Get(path)));
                    editor = cb;
                    break;
                }
            }
            var row = new DockPanel { Margin = new Thickness(0, 2, 0, 2) };
            var label = new TextBlock { Text = (string)f["label"]!, Width = 190, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(label, System.Windows.Controls.Dock.Left);
            row.Children.Add(label);
            editor.HorizontalAlignment = HorizontalAlignment.Left;
            row.Children.Add(editor);
            page.Children.Add(row);
        }
        Refresh();
    }

    /// <summary>"Add another" (true) / "Remove" for the shown entry; the list follows.</summary>
    public bool More(bool add)
    {
        if (shown < 0)
            return false;
        int row = model.More(entries[shown], add, shown);
        if (row < 0)
            return false;
        FillList();
        Show(row);
        return true;
    }

    // a combo entry: its value, or (pattern fields) a picture from a file
    private void Choose(string path, JsonNode? value)
    {
        if (ReferenceEquals(value, StyleModel.LoadImage))
        {
            var dlg = new Microsoft.Win32.OpenFileDialog { Title = "Pattern", Filter = $"Images|{StyleModel.ImageFiles}|All files|*.*" };
            if (dlg.ShowDialog(this) == true)
                model.LoadPattern(path, dlg.FileName);
            Dispatcher.BeginInvoke(new Action(Refresh));
        }
        else if (ReferenceEquals(value, StyleModel.OwnImage))
            Dispatcher.BeginInvoke(new Action(Refresh));
        else
            Set(path, value?.DeepClone());
    }

    private void Set(string path, JsonNode? value)
    {
        if (updating)
            return;
        model.Set(path, value);
        Refresh();
        if (path.EndsWith(".enabled"))
            FillList();
    }

    private void Refresh()
    {
        updating = true;
        foreach (var r in refreshers)
            r();
        updating = false;
    }
}

/// <summary>A small color picker: red, green, blue and alpha sliders with a preview.</summary>
public sealed class WpfColorWindow : Window
{
    private readonly Slider[] sliders = new Slider[4];
    private readonly Border preview = new() { Height = 40, Margin = new Thickness(0, 0, 0, 6) };

    public WpfColorWindow(string? hex)
    {
        Title = "Color";
        Width = 340;
        SizeToContent = SizeToContent.Height;
        ResizeMode = ResizeMode.NoResize;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        var rgba = StyleModel.Rgba(hex);
        Value = StyleModel.Hex(rgba);
        var panel = new StackPanel { Margin = new Thickness(10) };
        panel.Children.Add(preview);
        string[] names = { "Red", "Green", "Blue", "Alpha" };
        for (int i = 0; i < 4; ++i)
        {
            var s = sliders[i] = new Slider { Minimum = 0, Maximum = 255, Value = rgba[i], Width = 240, Margin = new Thickness(0, 2, 0, 2) };
            s.ValueChanged += (_, _) => Update();
            var row = new DockPanel();
            var label = new TextBlock { Text = names[i], Width = 60, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(label, System.Windows.Controls.Dock.Left);
            row.Children.Add(label);
            row.Children.Add(s);
            panel.Children.Add(row);
        }
        var ok = new Button { Content = "OK", IsDefault = true, Width = 80, Margin = new Thickness(0, 6, 6, 0) };
        ok.Click += (_, _) => DialogResult = true;
        var cancel = new Button { Content = "Cancel", IsCancel = true, Width = 80, Margin = new Thickness(0, 6, 0, 0) };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        panel.Children.Add(buttons);
        Content = panel;
        Update();
    }

    /// <summary>The chosen color, "#rrggbbaa".</summary>
    public string Value { get; private set; }

    internal static System.Windows.Media.Brush Brush(byte[] c) =>
        new System.Windows.Media.SolidColorBrush(System.Windows.Media.Color.FromArgb(c[3], c[0], c[1], c[2]));

    private void Update()
    {
        if (sliders.Any(s => s == null))
            return;
        var c = sliders.Select(s => (byte)Math.Round(s.Value)).ToArray();
        Value = StyleModel.Hex(c);
        preview.Background = Brush(c);
    }
}
