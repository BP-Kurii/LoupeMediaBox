// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C# with WPF.
//
// The window is EditorWindow (EditorWindow.xaml, open it in Visual Studio's XAML designer;
// code in EditorWindow.xaml.cs), EffectsWindow the layer effects dialog. The editing logic is
// shared with the Avalonia and WinForms versions (../EditorCore.cs).
//
//   lmb_demo_imageeditor_wpf.exe [images...]
//   lmb_demo_imageeditor_wpf.exe --selftest out-dir     (window off screen)

using System.Windows;
using System.Windows.Threading;
using Lmb;

namespace Lmb.Demo.ImageEditor;

public partial class App : Application
{
    private void App_Startup(object sender, StartupEventArgs e)
    {
        string[] args = e.Args;
        var editor = new EditorWindow();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            Environment.ExitCode = SelfTest(editor, args[1]);
            Shutdown(Environment.ExitCode);
            return;
        }
        editor.Loaded += (_, _) =>
        {
            if (args.Length == 0)
                editor.Core.NewDocument(1600, 1000);
            else if (editor.Core.OpenImage(args[0]))
                foreach (var a in args.Skip(1))
                    editor.Core.ImportLayer(a);
        };
        MainWindow = editor;
        editor.Show();
    }

    // Check on Windows: the shared editor test, then the UI must come to rest (no refresh loop)
    // and the effects dialog must reach the layer (window off screen).
    static int SelfTest(EditorWindow editor, string outDir)
    {
        editor.Left = -10000;
        editor.Top = -10000;
        editor.ShowInTaskbar = false;
        editor.Show();
        void Pump()
        {
            var frame = new DispatcherFrame();
            Dispatcher.CurrentDispatcher.BeginInvoke(DispatcherPriority.Background, () => frame.Continue = false);
            Dispatcher.PushFrame(frame);
        }
        int rc = editor.Core.SelfTest(outDir, Pump);
        int before = editor.RefreshCount;
        for (int i = 0; i < 20; ++i)
            Pump();
        if (editor.RefreshCount - before > 1)
        {
            Console.WriteLine("FAILED: the UI keeps refreshing");
            rc = 1;
        }
        var layer = editor.Core.Current;
        if (layer != null && !layer.IsGroup)
        {
            var fx = new EffectsWindow(editor.Core, layer) { Left = -10000, Top = -10000, ShowInTaskbar = false };
            fx.Show();
            fx.SetValue(nameof(Adjustments.Contrast), 1.5);
            fx.Close();
            if (Math.Abs(layer.Adjustments.Contrast - 1.5) > 0.01)
            {
                Console.WriteLine("FAILED: the effects dialog doesn't reach the layer");
                rc = 1;
            }
        }
        editor.Close();
        return rc;
    }
}
