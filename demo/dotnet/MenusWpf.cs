// WPF demos: a core's commands (DemoAction) into menus by their menu name, with input
// bindings on the window (a focused TextBox handles Delete / Ctrl+C itself first).

using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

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
                string key = a.Shortcut.Replace("Del", "Delete");
                item.InputGestureText = a.Shortcut;
                window.InputBindings.Add(new KeyBinding(new RunCommand(run), (KeyGesture)new KeyGestureConverter().ConvertFromInvariantString(key)!));
            }
            if (a.Checked is { } isChecked)
            {
                item.IsCheckable = true;
                menu.SubmenuOpened += (_, _) => item.IsChecked = isChecked();
            }
            menu.Items.Add(item);
        }
    }

    private sealed class RunCommand(Action run) : ICommand
    {
        public event EventHandler? CanExecuteChanged { add { } remove { } }
        public bool CanExecute(object? parameter) => true;
        public void Execute(object? parameter) => run();
    }
}
