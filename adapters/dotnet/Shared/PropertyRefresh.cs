using System;

namespace Lmb;

// Two-way data binding of the designer properties. The user changes some of them in the view
// (the control panel's volume and mute, speed, repeat, the minimap hotkey, ...), the host
// changes any of them through Box. After the core's events that come with such a change
// the control compares its properties with the box once per pass of the UI loop and reports
// the ones that differ (WPF/Avalonia: SetCurrentValue, WinForms: PropertyChanged).
internal sealed class PropertyRefresh
{
    private readonly Func<Action, bool> post;
    private readonly Action refresh;
    private bool queued, stopped;

    // post: runs the action later on the UI thread; false when it cannot (no window yet)
    public PropertyRefresh(LoupeMediaBox box, Func<Action, bool> post, Action refresh)
    {
        this.post = post;
        this.refresh = refresh;
        box.UpdateRequest += (_, _) => Queue();
        box.ZoomChange += (_, _) => Queue();
        box.VolumeChange += (_, _) => Queue();
        box.MuteChange += (_, _) => Queue();
        box.SpeedChange += (_, _) => Queue();
        box.RepeatChange += (_, _) => Queue();
        box.MinimapVisibilityChange += (_, _) => Queue();
        box.ControlPanelVisibilityChange += (_, _) => Queue();
        box.DocumentSizeChange += (_, _) => Queue();
        box.FullscreenChange += (_, _) => Queue();
        box.Hotkey += (_, _) => Queue();
    }

    public void Queue()
    {
        if (queued)
            return;
        queued = true;
        if (!post(Run))
            queued = false;
    }

    private void Run()
    {
        queued = false;
        if (!stopped)
            refresh();
    }

    // the control is disposed: a refresh still queued does nothing
    public void Stop() => stopped = true;
}
