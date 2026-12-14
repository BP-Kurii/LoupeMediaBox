// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C# with WPF.
//
// The window is MaskPaintWindow (MaskPaintWindow.xaml, open it in Visual Studio's XAML
// designer; code in MaskPaintWindow.xaml.cs); the painting logic is ../MaskCore.cs, shared
// with the Avalonia and WinForms versions.
//
//   lmb_demo_maskpaint_wpf.exe [image [mask.png]]
//   lmb_demo_maskpaint_wpf.exe --selftest out-dir     (window off screen)

using System.Windows;
using System.Windows.Threading;

namespace Lmb.Demo.MaskPaint;

public partial class App : Application
{
    private void App_Startup(object sender, StartupEventArgs e)
    {
        string[] args = e.Args;
        var w = new MaskPaintWindow();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            w.Left = -10000;
            w.Top = -10000;
            w.ShowInTaskbar = false;
            w.Show();
            Environment.ExitCode = w.Core.SelfTest(args[1], () =>
            {
                var frame = new DispatcherFrame();
                Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background, () => frame.Continue = false);
                Dispatcher.PushFrame(frame);
            });
            w.Close();
            Shutdown(Environment.ExitCode);
            return;
        }
        w.Loaded += (_, _) =>
        {
            if (args.Length > 0 && w.Core.OpenImage(args[0]) && args.Length > 1)
                w.Core.LoadMask(args[1]);
        };
        MainWindow = w;
        w.Show();
    }
}
