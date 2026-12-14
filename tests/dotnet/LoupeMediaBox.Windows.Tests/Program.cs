// Tests of the WPF and WinForms controls on Windows: two-way data binding of the designer
// properties (a view model sets the box; changes made in the box reach the view model).
using System;
using System.ComponentModel;
using System.Windows.Data;
using System.Windows.Threading;
using Forms = System.Windows.Forms;

namespace Lmb.WindowsTests;

sealed class ViewModel : INotifyPropertyChanged
{
    private double volume = 100;
    private bool showMinimap;
    public int Writes;
    public event PropertyChangedEventHandler? PropertyChanged;
    public double Volume { get => volume; set { ++Writes; if (volume != value) { volume = value; PropertyChanged?.Invoke(this, new(nameof(Volume))); } } }
    public bool ShowMinimap { get => showMinimap; set { ++Writes; if (showMinimap != value) { showMinimap = value; PropertyChanged?.Invoke(this, new(nameof(ShowMinimap))); } } }
}

static class Program
{
    static int failed, checks;
    static void Check(bool ok, string what, [System.Runtime.CompilerServices.CallerLineNumber] int line = 0)
    {
        ++checks;
        if (!ok)
        {
            ++failed;
            Console.WriteLine($"    FAILED line {line}: {what}");
        }
    }

    static void Run(string name, Action test)
    {
        int before = failed;
        try
        {
            test();
        }
        catch (Exception ex)
        {
            ++failed;
            Console.WriteLine($"    {ex.GetType().Name}: {ex.Message}");
        }
        Console.WriteLine($"[{(failed == before ? " OK " : "FAIL")}] {name}");
    }

    // the same steps for both toolkits: box = the control's box, pump = run the UI loop
    static void BindingSteps(LoupeMediaBox box, ViewModel vm, Action pump, Func<double> controlVolume)
    {
        pump();
        Check(box.ControlPanel.Volume == 100 && !box.Minimap.Visible, "the starting values");
        vm.Volume = 30;
        vm.ShowMinimap = true;
        pump();
        Check(box.ControlPanel.Volume == 30 && box.Minimap.Visible, $"view model -> box ({box.ControlPanel.Volume}, {box.Minimap.Visible})");
        box.ControlPanel.Volume = 70; // (as the control panel's slider, a hotkey or the API do)
        box.Minimap.Visible = false;
        pump();
        Check(vm.Volume == 70 && !vm.ShowMinimap, $"box -> view model ({vm.Volume}, {vm.ShowMinimap})");
        Check(controlVolume() == 70, "the control's property");
        vm.Volume = 150;
        pump();
        Check(box.ControlPanel.Volume == 100 && vm.Volume == 100, $"clamped by the box ({box.ControlPanel.Volume}, {vm.Volume})");
        vm.Volume = 20;
        pump();
        Check(box.ControlPanel.Volume == 20, "still bound");
        int writes = vm.Writes;
        box.ControlPanel.Muted = true; // (another property: nothing written into the bound ones)
        pump();
        Check(vm.Writes == writes, $"no extra writes ({vm.Writes - writes})");
    }

    [STAThread]
    static int Main()
    {
        Environment.SetEnvironmentVariable("LMB_AUDIO", "none");
        Environment.SetEnvironmentVariable("LMB_HWDEC", "off");
        Run("wpf: two-way binding of the designer properties", () =>
        {
            var c = new Lmb.Wpf.LoupeMediaBoxControl();
            var vm = new ViewModel();
            BindingOperations.SetBinding(c, Lmb.Wpf.LoupeMediaBoxControl.VolumeProperty,
                new Binding(nameof(ViewModel.Volume)) { Source = vm, Mode = BindingMode.TwoWay });
            BindingOperations.SetBinding(c, Lmb.Wpf.LoupeMediaBoxControl.MinimapVisibleProperty,
                new Binding(nameof(ViewModel.ShowMinimap)) { Source = vm, Mode = BindingMode.TwoWay });
            BindingSteps(c.Box, vm, () => Dispatcher.CurrentDispatcher.Invoke(() => { }, DispatcherPriority.ContextIdle),
                         () => c.Volume);
            c.Dispose();
        });
        Run("winforms: two-way binding of the designer properties (DataBindings)", () =>
        {
            using var form = new Forms.Form { ShowInTaskbar = false, StartPosition = Forms.FormStartPosition.Manual, Left = -2000 };
            var c = new Lmb.WinForms.LoupeMediaBoxControl { Dock = Forms.DockStyle.Fill };
            form.Controls.Add(c);
            form.Show();
            var vm = new ViewModel();
            c.DataBindings.Add(nameof(c.Volume), vm, nameof(ViewModel.Volume), false, Forms.DataSourceUpdateMode.OnPropertyChanged);
            c.DataBindings.Add(nameof(c.MinimapVisible), vm, nameof(ViewModel.ShowMinimap), false, Forms.DataSourceUpdateMode.OnPropertyChanged);
            BindingSteps(c.Box, vm, () => { for (int i = 0; i < 3; ++i) Forms.Application.DoEvents(); }, () => c.Volume);
            form.Close();
        });
        Console.WriteLine($"\n{checks} check(s), {failed} failed");
        return failed == 0 ? 0 : 1;
    }
}
