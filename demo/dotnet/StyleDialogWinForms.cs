// The image editor's "Layer Style" dialog for WinForms: the effects on the left (a check = on),
// the chosen effect's settings on the right; every change goes straight to the layer.

using System.Text.Json.Nodes;
using System.Windows.Forms;

namespace Lmb.Demo;

public sealed class WinFormsStyleDialog : Form
{
    private readonly StyleModel model;
    private readonly CheckedListBox list = new() { Dock = DockStyle.Left, Width = 200, CheckOnClick = false };
    private readonly TableLayoutPanel page = new() { Dock = DockStyle.Fill, AutoScroll = true, ColumnCount = 2, Padding = new Padding(8) };
    private readonly List<Action> refreshers = new();
    private List<StyleEntry> entries = new();
    private int shown = -1;
    private bool updating;

    public WinFormsStyleDialog(StyleModel model)
    {
        this.model = model;
        Text = "Layer Style";
        Width = 700;
        Height = 600;
        var ok = new Button { Text = "OK", DialogResult = DialogResult.OK };
        var cancel = new Button { Text = "Cancel", DialogResult = DialogResult.Cancel };
        AcceptButton = ok;
        CancelButton = cancel;
        var buttons = new FlowLayoutPanel { Dock = DockStyle.Bottom, FlowDirection = FlowDirection.RightToLeft, Height = 40 };
        buttons.Controls.Add(cancel);
        buttons.Controls.Add(ok);
        Controls.Add(page);
        Controls.Add(list);
        Controls.Add(buttons);
        FillList();
        list.SelectedIndexChanged += (_, _) => Show(list.SelectedIndex);
        list.ItemCheck += (_, e) =>
        {
            var entry = entries[e.Index];
            if (!updating && entry.Prefix.Length > 0)
                BeginInvoke(() => Set(entry.Prefix + ".enabled", e.NewValue == CheckState.Checked));
        };
        list.SelectedIndex = 0;
    }

    private void FillList()
    {
        updating = true;
        entries = model.Entries;
        list.Items.Clear();
        foreach (var e in entries)
            list.Items.Add(e.Label, model.IsOn(e));
        updating = false;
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
        list.SelectedIndex = row;
        return true;
    }

    public void Show(int index)
    {
        if (index < 0 || index >= entries.Count)
            return;
        page.SuspendLayout();
        page.Controls.Clear();
        page.RowStyles.Clear();
        refreshers.Clear();
        shown = index;
        var entry = entries[index];
        if (entry.CanAdd) // more of this kind
        {
            var add = new Button { Text = "Add another", AutoSize = true };
            add.Click += (_, _) => BeginInvoke(() => More(true));
            page.Controls.Add(add);
            if (entry.CanRemove)
            {
                var remove = new Button { Text = "Remove", AutoSize = true };
                remove.Click += (_, _) => BeginInvoke(() => More(false));
                page.Controls.Add(remove);
            }
            else
                page.Controls.Add(new Label());
        }
        foreach (var f in entry.Section["fields"]!.AsArray().Select(x => (JsonObject)x!))
        {
            string path = StyleModel.PathOf(entry, f), type = (string)f["type"]!;
            Control editor;
            switch (type)
            {
                case "bool":
                {
                    var c = new CheckBox { AutoSize = true };
                    c.CheckedChanged += (_, _) => Set(path, c.Checked);
                    refreshers.Add(() => c.Checked = model.Get(path)?.GetValue<bool>() == true);
                    editor = c;
                    break;
                }
                case "number":
                {
                    var n = new NumericUpDown { Minimum = (decimal)(double)f["min"]!, Maximum = (decimal)(double)f["max"]!, Increment = (decimal)(double)f["step"]!,
                                                DecimalPlaces = (double)f["step"]! < 0.1 ? 2 : (double)f["step"]! < 1 ? 1 : 0, Width = 120 };
                    n.ValueChanged += (_, _) => Set(path, (double)n.Value);
                    refreshers.Add(() => n.Value = Math.Clamp((decimal)(model.Get(path)?.GetValue<double>() ?? 0), n.Minimum, n.Maximum));
                    editor = n;
                    break;
                }
                case "color":
                {
                    var b = new Button { Width = 120 };
                    b.Click += (_, _) =>
                    {
                        string hex = (string?)model.Get(path) ?? "#000000ff";
                        using var dlg = new ColorDialog { FullOpen = true, Color = System.Drawing.ColorTranslator.FromHtml(hex[..7]) };
                        if (dlg.ShowDialog(this) == DialogResult.OK)
                            Set(path, $"#{dlg.Color.R:x2}{dlg.Color.G:x2}{dlg.Color.B:x2}{hex[7..9]}");
                    };
                    refreshers.Add(() =>
                    {
                        string hex = (string?)model.Get(path) ?? "#000000ff";
                        b.Text = hex;
                        b.BackColor = System.Drawing.ColorTranslator.FromHtml(hex[..7]);
                    });
                    editor = b;
                    break;
                }
                default:
                {
                    var (names, values) = model.Presets(f);
                    var cb = new ComboBox { DropDownStyle = ComboBoxStyle.DropDownList, Width = 200 };
                    cb.Items.AddRange(names.ToArray<object>());
                    cb.SelectedIndexChanged += (_, _) => { if (cb.SelectedIndex >= 0 && !updating) Choose(path, values[cb.SelectedIndex]); };
                    refreshers.Add(() => cb.SelectedIndex = StyleModel.IndexOf(values, model.Get(path)));
                    editor = cb;
                    break;
                }
            }
            page.Controls.Add(new Label { Text = (string)f["label"]!, AutoSize = true, Anchor = AnchorStyles.Left });
            page.Controls.Add(editor);
        }
        Refresh2();
        page.ResumeLayout();
    }

    // a combo entry: its value, or (pattern fields) a picture from a file
    private void Choose(string path, JsonNode? value)
    {
        if (ReferenceEquals(value, StyleModel.LoadImage))
        {
            using var dlg = new OpenFileDialog { Title = "Pattern", Filter = $"Images|{StyleModel.ImageFiles}|All files|*.*" };
            if (dlg.ShowDialog(this) == DialogResult.OK)
                model.LoadPattern(path, dlg.FileName);
            BeginInvoke(new Action(Refresh2));
        }
        else if (ReferenceEquals(value, StyleModel.OwnImage))
            BeginInvoke(new Action(Refresh2));
        else
            Set(path, value?.DeepClone());
    }

    private void Set(string path, JsonNode? value)
    {
        if (updating)
            return;
        model.Set(path, value);
        Refresh2();
        if (path.EndsWith(".enabled"))
        {
            updating = true;
            for (int i = 0; i < entries.Count; ++i)
                list.SetItemChecked(i, model.IsOn(entries[i]));
            updating = false;
        }
    }

    private void Refresh2()
    {
        updating = true;
        foreach (var r in refreshers)
            r();
        updating = false;
    }
}
