// LoupeMediaBox demo: a media player like VLC, in C# with Windows Forms.
//
// The window is PlayerForm (PlayerForm.cs, its layout in PlayerForm.Designer.cs: open it in
// Visual Studio's Forms designer); OwnPanel is an own control panel of WinForms controls,
// EffectsForm the effects dialog. Everything goes through the public API (control.Box).
//
//   lmb_demo_mediaplayer_winforms.exe [files...]
//   lmb_demo_mediaplayer_winforms.exe --selftest file     (hidden window)

using Lmb;

namespace Lmb.Demo.MediaPlayer;

static class Program
{
    [STAThread]
    static int Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        if (args.Length == 2 && args[0] == "--selftest")
            return SelfTest(args[1]);
        var player = new PlayerForm();
        player.Shown += (_, _) => player.AddFiles(args, true);
        Application.Run(player);
        return 0;
    }

    // Check on Windows: plays the file, uses the panels, ranges, speed and effects (hidden window).
    static int SelfTest(string file)
    {
        if (Library.FfmpegVersion == "")
        {
            Console.WriteLine("SKIPPED: no FFmpeg, the test video can't play");
            return 77;
        }
        int failures = 0;
        void Check(bool ok, string what)
        {
            if (ok) return;
            Console.WriteLine($"FAILED: {what}");
            ++failures;
        }
        void Wait(int ms)
        {
            var end = DateTime.UtcNow.AddMilliseconds(ms);
            while (DateTime.UtcNow < end)
            {
                Application.DoEvents();
                Thread.Sleep(5);
            }
        }
        using var p = new PlayerForm();
        p.CreateControl();
        var box = p.Box;
        var cp = box.ControlPanel;
        p.AddFiles(new[] { file, file }, true);
        Check(box.Layers.Count == 1 && box.Layers[0].IsMedia, "the file loads as media");
        Wait(300);
        double d = cp.Duration;
        Check(d > 0, "duration known");
        cp.Pause();
        cp.CurrentTime = 0.3 * d;
        Wait(100);
        cp.MarkTimeRangeStart();
        cp.CurrentTime = 0.6 * d;
        Wait(100);
        cp.MarkTimeRangeEnd();
        Check(cp.SelectedTimeRange == 0, "a time range was made and selected");
        cp.Speed = 2.0;
        p.SetOwnPanel(true);
        Wait(100);
        Check(p.Panel != null, "the own panel was made");
        p.SetOwnPanel(false);
        p.SetEffect(nameof(Adjustments.Brightness), 0.1);
        p.SetEffect(nameof(Adjustments.Shadows), 0.3);
        Check(Math.Abs(box.Layers[0].Adjustments.Brightness - 0.1) < 1e-9, "effects reach the layer");
        cp.ClearTimeRanges();
        cp.CurrentTime = 0;
        cp.Play();
        Wait(300);
        int before = p.Current;
        p.PlaylistStep(+1, false);
        Check(box.Layers.Count == 1 && p.Current == (before + 1) % 2, "the next playlist entry plays");
        Check(Math.Abs(box.Layers[0].Adjustments.Shadows - 0.3) < 1e-9, "effects stay for the next entry");
        // a second file as a layer that starts later: the timeline gets longer by that
        cp.Pause();
        double alone = cp.Duration;
        p.AddLayers(new[] { file });
        Check(box.Layers.Count == 2 && p.LayerList.Items.Count == 2 && p.LayerList.SelectedIndex == 0, "added as the top layer");
        p.DelayEdit.Text = "0.5";
        Check(Math.Abs(box.Layers[1].Delay - 0.5) < 1e-9, "the delay edit reaches the layer");
        Check(Math.Abs(cp.Duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end");
        p.OpacityEdit.Value = 50;
        Check(Math.Abs(box.Layers[1].Opacity - 0.5) < 1e-9, "the opacity reaches the layer");
        p.RemoveSelectedLayer();
        Check(box.Layers.Count == 1 && Math.Abs(cp.Duration - alone) < 0.05, "removed again");
        // the effects dialog (made by the designer) changes the layer
        using (var fx = new EffectsForm(p))
        {
            fx.CreateControl();
            fx.SetValue(nameof(Adjustments.Contrast), 1.5);
        }
        Check(Math.Abs(box.Layers[0].Adjustments.Contrast - 1.5) < 0.01, "the effects dialog reaches the layer");
        Console.WriteLine(failures == 0 ? "media player self test: OK" : $"media player self test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }
}
