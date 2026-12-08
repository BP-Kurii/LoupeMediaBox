// WinForms demos: a core's commands (DemoAction) into menus by their menu name. The
// shortcuts are shown, but handled in the form's KeyDown (KeyPreview) and only while no text
// box has the focus (nor while `typing`, e.g. a text layer): ShortcutKeys would take Delete / Ctrl+C away from a TextBox.

using System.Windows.Forms;

namespace Lmb.Demo;

public static class DemoMenus
{
    public static void Add(Form form, IEnumerable<DemoAction> actions, IReadOnlyDictionary<string, ToolStripMenuItem> menus, Func<bool>? typing = null)
    {
        var keys = new Dictionary<Keys, Action>();
        foreach (var a in actions)
        {
            if (!menus.TryGetValue(a.Menu, out var menu))
                continue;
            if (a.SeparatorBefore)
                menu.DropDownItems.Add(new ToolStripSeparator());
            var item = new ToolStripMenuItem(a.Label);
            var run = a.Run;
            item.Click += (_, _) => run();
            if (a.Shortcut.Length > 0)
            {
                item.ShortcutKeyDisplayString = a.Shortcut;
                keys[Parse(a.Shortcut)] = run;
            }
            if (a.Checked is { } isChecked)
                menu.DropDownOpening += (_, _) => item.Checked = isChecked();
            menu.DropDownItems.Add(item);
        }
        form.KeyPreview = true;
        form.KeyDown += (_, e) =>
        {
            if (Typing(form.ActiveControl) || typing?.Invoke() == true || !keys.TryGetValue(e.KeyData, out var run))
                return;
            run();
            e.Handled = e.SuppressKeyPress = true;
        };
    }

    private static bool Typing(Control? c)
    {
        while (c is ContainerControl cc && cc.ActiveControl != null)
            c = cc.ActiveControl;
        return c is TextBoxBase or NumericUpDown or ComboBox;
    }

    public static Keys Parse(string s) // "Ctrl+Shift+A", "Del", "Shift+F5"
    {
        Keys k = Keys.None;
        foreach (var p in s.Split('+'))
            k |= p switch
            {
                "Ctrl" => Keys.Control,
                "Shift" => Keys.Shift,
                "Alt" => Keys.Alt,
                "Del" => Keys.Delete,
                _ => Enum.Parse<Keys>(p, true),
            };
        return k;
    }
}
