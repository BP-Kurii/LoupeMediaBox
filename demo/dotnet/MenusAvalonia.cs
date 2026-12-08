// Avalonia demos: a core's commands (DemoAction) into menus by their menu name, with key
// bindings on the window (a focused TextBox handles its own keys first).

using Avalonia.Controls;
using Avalonia.Input;

namespace Lmb.Demo;

public static class DemoMenus
{
    public static void Add(Window window, IEnumerable<DemoAction> actions, IReadOnlyDictionary<string, MenuItem> menus)
    {
        foreach (var a in actions)
        {
            if (!menus.TryGetValue(a.Menu, out var menu))
                continue;
            if (a.SeparatorBefore)
                menu.Items.Add(new Separator());
            var item = new MenuItem { Header = a.Label };
            var run = a.Run;
            item.Click += (_, _) => run();
            if (a.Shortcut.Length > 0)
            {
                var g = KeyGesture.Parse(a.Shortcut.Replace("Del", "Delete"));
                item.InputGesture = g;
                window.KeyBindings.Add(new KeyBinding { Gesture = g, Command = new RunCommand(run) });
            }
            if (a.Checked is { } isChecked)
            {
                item.ToggleType = MenuItemToggleType.Radio;
                menu.SubmenuOpened += (_, _) => item.IsChecked = isChecked();
            }
            menu.Items.Add(item);
        }
    }

    private sealed class RunCommand(Action run) : System.Windows.Input.ICommand
    {
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => run();
    }
}
