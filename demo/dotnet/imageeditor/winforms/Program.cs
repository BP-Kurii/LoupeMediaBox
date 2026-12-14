// LoupeMediaBox demo: an image editor like GIMP/Photoshop, in C# with Windows Forms.
//
// The window is EditorForm (EditorForm.cs, laid out in EditorForm.Designer.cs; open it in
// Visual Studio's designer), EffectsForm the layer effects dialog.
//
//   lmb_demo_imageeditor_winforms.exe [images...]
//   lmb_demo_imageeditor_winforms.exe --selftest out-dir

namespace Lmb.Demo.ImageEditor;

static class Program
{
    [STAThread]
    static int Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        var editor = new EditorForm();
        if (args.Length == 2 && args[0] == "--selftest")
            return SelfTest(editor, args[1]);
        editor.Shown += (_, _) =>
        {
            if (args.Length == 0)
                editor.Core.NewDocument(1600, 1000);
            else if (editor.Core.OpenImage(args[0]))
                foreach (var a in args.Skip(1))
                    editor.Core.ImportLayer(a);
        };
        Application.Run(editor);
        return 0;
    }

    // Check on Windows: the shared editor test, then the UI must come to rest (no refresh loop)
    // and the effects dialog must reach the layer.
    static int SelfTest(EditorForm editor, string outDir)
    {
        editor.CreateControl();
        void Pump() => Application.DoEvents();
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
            using var fx = new EffectsForm(editor.Core, layer);
            fx.CreateControl();
            fx.SetValue(nameof(Adjustments.Contrast), 1.5);
            if (Math.Abs(layer.Adjustments.Contrast - 1.5) > 0.01)
            {
                Console.WriteLine("FAILED: the effects dialog doesn't reach the layer");
                rc = 1;
            }
        }
        return rc;
    }
}
