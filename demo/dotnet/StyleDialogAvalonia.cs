// The image editor's "Layer Style" dialog for Avalonia: the effects on the left (a check = on),
// the chosen effect's settings on the right; every change goes straight to the layer.

using System.Text.Json.Nodes;
using Avalonia.Controls;
using Avalonia.Layout;

namespace Lmb.Demo;

public sealed class AvaloniaStyleDialog : Window
{
    private readonly StyleModel model;
    private readonly ListBox list = new() { Width = 200 };
    private readonly StackPanel page = new() { Margin = new global::Avalonia.Thickness(8) };
    private readonly List<Action> refreshers = new();
    private List<StyleEntry> entries = new();
    private int shown = -1;
    private bool updating;

    public AvaloniaStyleDialog(StyleModel model)
    {
        this.model = model;
        Title = "Layer Style";
        Width = 680;
        Height = 560;
        list.SelectionChanged += (_, _) => Show(list.SelectedIndex);
        var ok = new Button { Content = "OK", IsDefault = true };
        ok.Click += (_, _) => Close(true);
        var cancel = new Button { Content = "Cancel", IsCancel = true };
        cancel.Click += (_, _) => Close(false);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Spacing = 6, Margin = new global::Avalonia.Thickness(8) };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        var root = new DockPanel();
        DockPanel.SetDock(buttons, global::Avalonia.Controls.Dock.Bottom);
        root.Children.Add(buttons);
        DockPanel.SetDock(list, global::Avalonia.Controls.Dock.Left);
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

    /// <summary>The settings of section `index` (also for self tests).</summary>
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
            var more = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Margin = new global::Avalonia.Thickness(0, 0, 0, 6) };
            var add = new Button { Content = "Add another" };
            add.Click += (_, _) => More(true);
            more.Children.Add(add);
            if (entry.CanRemove)
            {
                var remove = new Button { Content = "Remove" };
                remove.Click += (_, _) => More(false);
                more.Children.Add(remove);
            }
            page.Children.Add(more);
        }
        foreach (var f in entry.Section["fields"]!.AsArray().Select(x => (JsonObject)x!))
        {
            string path = StyleModel.PathOf(entry, f), type = (string)f["type"]!;
            Control editor;
            switch (type)
            {
                case "bool":
                {
                    var c = new CheckBox { Tag = (string)f["key"]! };
                    c.IsCheckedChanged += (_, _) => Set(path, c.IsChecked == true);
                    refreshers.Add(() => c.IsChecked = model.Get(path)?.GetValue<bool>() == true);
                    editor = c;
                    break;
                }
                case "number":
                {
                    var n = new NumericUpDown { Minimum = (decimal)(double)f["min"]!, Maximum = (decimal)(double)f["max"]!, Increment = (decimal)(double)f["step"]!, Width = 140 };
                    n.ValueChanged += (_, _) => { if (n.Value is decimal d) Set(path, (double)d); };
                    refreshers.Add(() => n.Value = (decimal)(model.Get(path)?.GetValue<double>() ?? 0));
                    editor = n;
                    break;
                }
                case "color":
                {
                    // a swatch that opens the color picker, plus the value as text
                    var swatch = new Border { Width = 28, Height = 22, BorderThickness = new global::Avalonia.Thickness(1),
                                              BorderBrush = global::Avalonia.Media.Brushes.Gray };
                    var pick = new Button { Content = swatch, Padding = new global::Avalonia.Thickness(2) };
                    var t = new TextBox { Width = 110, Watermark = "#rrggbbaa" };
                    pick.Click += async (_, _) =>
                    {
                        var picker = new AvaloniaColorWindow((string?)model.Get(path));
                        if (await picker.ShowDialog<bool>(this))
                            Set(path, picker.Value);
                    };
                    t.LostFocus += (_, _) => { if (StyleModel.ValidColor(t.Text ?? "")) Set(path, t.Text); else Refresh(); };
                    refreshers.Add(() =>
                    {
                        t.Text = (string?)model.Get(path);
                        swatch.Background = AvaloniaColorWindow.Brush(StyleModel.Rgba(t.Text));
                    });
                    var both = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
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
            var row = new DockPanel { Margin = new global::Avalonia.Thickness(0, 2) };
            var label = new TextBlock { Text = (string)f["label"]!, Width = 190, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(label, global::Avalonia.Controls.Dock.Left);
            row.Children.Add(label);
            row.Children.Add(editor);
            page.Children.Add(row);
        }
        Refresh();
    }

    /// <summary>"Add another" (true) / "Remove" for the shown entry (also for self tests); the list follows.</summary>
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
    public int EntryCount => entries.Count;
    public string ShownLabel => shown >= 0 ? entries[shown].Label : "";

    /// <summary>Switches a checkbox of the shown section (self tests).</summary>
    public bool Toggle(string key)
    {
        foreach (var row in page.Children.OfType<DockPanel>())
            foreach (var c in row.Children.OfType<CheckBox>())
                if ((string?)c.Tag == key)
                {
                    c.IsChecked = c.IsChecked != true;
                    return true;
                }
        return false;
    }

    // a combo entry: its value, or (pattern fields) a picture from a file
    private async void Choose(string path, JsonNode? value)
    {
        if (ReferenceEquals(value, StyleModel.LoadImage))
        {
            var files = await StorageProvider.OpenFilePickerAsync(new global::Avalonia.Platform.Storage.FilePickerOpenOptions
            {
                Title = "Pattern",
                FileTypeFilter = new[] { new global::Avalonia.Platform.Storage.FilePickerFileType("Images") { Patterns = StyleModel.ImageFiles.Split(';') } },
            });
            if (files.Count > 0 && global::Avalonia.Platform.Storage.StorageProviderExtensions.TryGetLocalPath(files[0]) is string file)
                model.LoadPattern(path, file);
            Refresh();
        }
        else if (ReferenceEquals(value, StyleModel.OwnImage))
            Refresh();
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
public sealed class AvaloniaColorWindow : Window
{
    private readonly Slider[] sliders = new Slider[4];
    private readonly Border preview = new() { Height = 40, Margin = new global::Avalonia.Thickness(0, 0, 0, 6) };

    public AvaloniaColorWindow(string? hex)
    {
        Title = "Color";
        Width = 340;
        Height = 270;
        Value = StyleModel.Hex(StyleModel.Rgba(hex));
        var rgba = StyleModel.Rgba(hex);
        var panel = new StackPanel { Margin = new global::Avalonia.Thickness(10), Spacing = 2 };
        panel.Children.Add(preview);
        string[] names = { "Red", "Green", "Blue", "Alpha" };
        for (int i = 0; i < 4; ++i)
        {
            var s = sliders[i] = new Slider { Minimum = 0, Maximum = 255, Value = rgba[i], Width = 240 };
            s.PropertyChanged += (_, e) => { if (e.Property == Slider.ValueProperty) Update(); };
            var row = new DockPanel();
            var label = new TextBlock { Text = names[i], Width = 60, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(label, global::Avalonia.Controls.Dock.Left);
            row.Children.Add(label);
            row.Children.Add(s);
            panel.Children.Add(row);
        }
        var ok = new Button { Content = "OK", IsDefault = true };
        ok.Click += (_, _) => Close(true);
        var cancel = new Button { Content = "Cancel", IsCancel = true };
        cancel.Click += (_, _) => Close(false);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Spacing = 6 };
        buttons.Children.Add(ok);
        buttons.Children.Add(cancel);
        panel.Children.Add(buttons);
        Content = panel;
        Update();
    }

    /// <summary>The chosen color, "#rrggbbaa".</summary>
    public string Value { get; private set; }

    internal static global::Avalonia.Media.IBrush Brush(byte[] c) =>
        new global::Avalonia.Media.SolidColorBrush(global::Avalonia.Media.Color.FromArgb(c[3], c[0], c[1], c[2]));

    private void Update()
    {
        if (sliders.Any(s => s == null))
            return;
        var c = sliders.Select(s => (byte)Math.Round(s.Value)).ToArray();
        Value = StyleModel.Hex(c);
        preview.Background = Brush(c);
    }
}
