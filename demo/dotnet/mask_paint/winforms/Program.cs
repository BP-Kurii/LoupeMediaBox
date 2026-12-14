// LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in C# with Windows Forms.
//
// The window is MaskPaintForm (MaskPaintForm.cs, its layout in MaskPaintForm.Designer.cs: open
// it in Visual Studio's Forms designer); the painting logic is ../MaskCore.cs, shared with the
// Avalonia and WPF versions.
//
//   lmb_demo_maskpaint_winforms.exe [image [mask.png]]
//   lmb_demo_maskpaint_winforms.exe --selftest out-dir

namespace Lmb.Demo.MaskPaint;

static class Program
{
    [STAThread]
    static int Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        var w = new MaskPaintForm();
        if (args.Length == 2 && args[0] == "--selftest")
        {
            w.CreateControl();
            return w.Core.SelfTest(args[1], Application.DoEvents);
        }
        w.Shown += (_, _) =>
        {
            if (args.Length > 0 && w.Core.OpenImage(args[0]) && args.Length > 1)
                w.Core.LoadMask(args[1]);
        };
        Application.Run(w);
        return 0;
    }
}
