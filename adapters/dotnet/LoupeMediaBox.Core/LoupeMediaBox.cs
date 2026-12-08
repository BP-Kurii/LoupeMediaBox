// LoupeMediaBox (.NET): owns a native box, dispatches the C API's events to .NET events,
// and gives the parts (Zoom, Layers, ControlPanel, ...) as properties.

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Lmb.Interop;

namespace Lmb;

public sealed class LayerEventArgs : EventArgs
{
    public LayerEventArgs(Layer layer, int index) => (Layer, Index) = (layer, index);
    public Layer Layer { get; }
    public int Index { get; } // position within the layer's own stack
}
public sealed class BeforeLayerEventArgs : CancelableEventArgs
{
    public BeforeLayerEventArgs(Layer layer, int index, int other) => (Layer, Index, Other) = (layer, index, other);
    public Layer Layer { get; }
    public int Index { get; }
    /// <summary>Reorder: the new position; visibility: 1 = becomes visible.</summary>
    public int Other { get; }
}
public sealed class MediaEventArgs : CancelableEventArgs
{
    public MediaEventArgs(Layer layer, string text) => (Layer, Text) = (layer, text);
    public Layer Layer { get; }
    /// <summary>Error: the message; BeforeMediaLoad: the path ("" from memory).</summary>
    public string Text { get; }
}
public sealed class PointerEventArgs : EventArgs
{
    public PointerEventArgs(PointF widget, PointF image, bool inside, Modifiers m) => (Widget, Image, InsideImage, Modifiers) = (widget, image, inside, m);
    public PointF Widget { get; }
    public PointF Image { get; }
    public bool InsideImage { get; }
    public Modifiers Modifiers { get; }
}
public sealed class TimeSkipEventArgs : CancelableEventArgs
{
    public TimeSkipEventArgs(double from, double to) => (From, To) = (from, to);
    public double From { get; }
    public double To { get; }
}
public sealed class MarkerEventArgs : CancelableEventArgs
{
    public MarkerEventArgs(int index, double x, double y) => (Index, X, Y) = (index, x, y);
    public int Index { get; }
    public double X { get; }
    public double Y { get; }
}
public sealed class DockEventArgs : CancelableEventArgs
{
    public DockEventArgs(DockSide side, bool shown) => (Side, Shown) = (side, shown);
    public DockSide Side { get; }
    public bool Shown { get; }
}
/// <summary>Editing events (box.Editing) and double clicks.</summary>
public sealed class EditEventArgs : EventArgs
{
    public EditEventArgs(PointF image, PointF widget, MouseButton button, Modifiers m) =>
        (Image, Widget, Button, Modifiers) = (image, widget, button, m);
    public PointF Image { get; }   // sub-pixel image (document) coordinates
    public int X => (int)Math.Floor(Image.X); // the pixel under it
    public int Y => (int)Math.Floor(Image.Y);
    public PointF Widget { get; }
    public MouseButton Button { get; }
    public Modifiers Modifiers { get; }
}
public sealed class PixelsChangeEventArgs : EventArgs
{
    public PixelsChangeEventArgs(Layer layer, RectI changed) => (Layer, Changed) = (layer, changed);
    public Layer Layer { get; }
    public RectI Changed { get; }
}

/// <summary>A message the adapter shows on top of the view.</summary>
public readonly record struct StatusMessage(string Text);

/// <summary>The LoupeMediaBox core (toolkit-neutral): layers, view, playback, events.
/// UI adapters (WPF, WinForms, Avalonia) own one and forward input and rendering.
/// Single-threaded like the core: use it from the UI thread.</summary>
public sealed unsafe partial class LoupeMediaBox : IDisposable
{
    internal IntPtr Handle { get; private set; }
    private GCHandle self;
    private readonly Native.EventCallback callback;
    private readonly Dictionary<IntPtr, Layer> layerObjects = new();

    public Zoom Zoom { get; }
    public Layers Layers { get; }
    public ControlPanel ControlPanel { get; }
    public Markers Markers { get; }
    public Document Document { get; }
    public Editing Editing { get; }
    public Overlays Overlays { get; }
    public Hotkeys Hotkeys { get; }
    public Docks Docks { get; }
    public Minimap Minimap { get; }
    public Sync Sync { get; }

    public LoupeMediaBox()
    {
        if (Native.lmb_c_api_version() != Library.ExpectedCApiVersion)
            throw new InvalidOperationException($"LoupeMediaBox C API version {Native.lmb_c_api_version()}, this binding expects {Library.ExpectedCApiVersion}");
        Handle = Native.lmb_box_create();
        if (Handle == IntPtr.Zero)
            throw new OutOfMemoryException("lmb_box_create failed");
        self = GCHandle.Alloc(this, GCHandleType.Weak);
        callback = OnNativeEvent;
        Native.lmb_box_set_event_callback(Handle, Marshal.GetFunctionPointerForDelegate(callback), GCHandle.ToIntPtr(self));
        Zoom = new Zoom(this);
        Layers = new Layers(this, null);
        ControlPanel = new ControlPanel(this);
        Markers = new Markers(this);
        Document = new Document(this);
        Editing = new Editing(this);
        Overlays = new Overlays(this);
        Hotkeys = new Hotkeys(this);
        Docks = new Docks(this);
        Minimap = new Minimap(this);
        Sync = new Sync(this);
    }

    ~LoupeMediaBox() => Destroy();

    public void Dispose()
    {
        Destroy();
        GC.SuppressFinalize(this);
    }

    private void Destroy()
    {
        if (Handle == IntPtr.Zero)
            return;
        Native.lmb_box_set_event_callback(Handle, IntPtr.Zero, IntPtr.Zero);
        Native.lmb_box_destroy(Handle);
        Handle = IntPtr.Zero;
        foreach (Layer l in layerObjects.Values)
            l.Invalidate();
        layerObjects.Clear();
        if (self.IsAllocated)
            self.Free();
    }

    internal IntPtr H => Handle != IntPtr.Zero ? Handle : throw new ObjectDisposedException(nameof(LoupeMediaBox));

    /// <summary>The one managed object for a native layer handle.</summary>
    internal Layer? LayerFor(IntPtr h)
    {
        if (h == IntPtr.Zero)
            return null;
        if (!layerObjects.TryGetValue(h, out Layer? l))
            layerObjects[h] = l = new Layer(this, h);
        return l;
    }

    // ---- display -----------------------------------------------------------
    private uint GetColor(int p) => Native.lmb_box_get_color(H, p);
    public Color BackgroundColor { get => Color.FromArgb(GetColor(Native.LMB_BOX_BACKGROUND_COLOR)); set => Native.lmb_box_set_color(H, Native.LMB_BOX_BACKGROUND_COLOR, value.ToArgb()); }
    public Color TransparencyColor { get => Color.FromArgb(GetColor(Native.LMB_BOX_TRANSPARENCY_COLOR)); set => Native.lmb_box_set_color(H, Native.LMB_BOX_TRANSPARENCY_COLOR, value.ToArgb()); }
    public Color CheckerColor1 { get => Color.FromArgb(GetColor(Native.LMB_BOX_CHECKER_COLOR1)); set => Native.lmb_box_set_color(H, Native.LMB_BOX_CHECKER_COLOR1, value.ToArgb()); }
    public Color CheckerColor2 { get => Color.FromArgb(GetColor(Native.LMB_BOX_CHECKER_COLOR2)); set => Native.lmb_box_set_color(H, Native.LMB_BOX_CHECKER_COLOR2, value.ToArgb()); }
    private int GetInt(int p) => Native.lmb_box_get_int(H, p);
    private void SetInt(int p, int v) => Native.lmb_box_set_int(H, p, v);
    public TransparencyBackground TransparencyBackground { get => (TransparencyBackground)GetInt(Native.LMB_BOX_TRANSPARENCY_BACKGROUND); set => SetInt(Native.LMB_BOX_TRANSPARENCY_BACKGROUND, (int)value); }
    public int CheckerSize { get => GetInt(Native.LMB_BOX_CHECKER_SIZE); set => SetInt(Native.LMB_BOX_CHECKER_SIZE, value); }
    public bool ShowMessages { get => GetInt(Native.LMB_BOX_SHOW_MESSAGES) != 0; set => SetInt(Native.LMB_BOX_SHOW_MESSAGES, value ? 1 : 0); }
    public bool Fullscreen { get => GetInt(Native.LMB_BOX_FULLSCREEN) != 0; set => SetInt(Native.LMB_BOX_FULLSCREEN, value ? 1 : 0); }
    public bool AllowFullscreen { get => GetInt(Native.LMB_BOX_ALLOW_FULLSCREEN) != 0; set => SetInt(Native.LMB_BOX_ALLOW_FULLSCREEN, value ? 1 : 0); }
    /// <summary>GPU video decoding, default Off (it takes GPU memory).</summary>
    /// <summary>The monitor's profile (null: an sRGB monitor); only matrix/TRC RGB profiles.</summary>
    public unsafe ColorProfile? DisplayProfile
    {
        get => ColorProfile.FromGetter((b, n) => Native.lmb_box_get_display_profile(H, (byte*)b, n));
        set
        {
            if (ColorProfile.Set(value, (p, n) => Native.lmb_box_set_display_profile(H, (byte*)p, n)) == 0)
                throw new ArgumentException("this profile can't describe a display (only matrix/TRC RGB profiles)");
        }
    }
    public HardwareDecoding HardwareDecoding { get => (HardwareDecoding)GetInt(Native.LMB_BOX_HARDWARE_DECODING); set => SetInt(Native.LMB_BOX_HARDWARE_DECODING, (int)value); }
    public int FullscreenScreen { get => GetInt(Native.LMB_BOX_FULLSCREEN_SCREEN); set => SetInt(Native.LMB_BOX_FULLSCREEN_SCREEN, value); }
    public DoubleClickAction DoubleClickAction { get => (DoubleClickAction)GetInt(Native.LMB_BOX_DOUBLE_CLICK_ACTION); set => SetInt(Native.LMB_BOX_DOUBLE_CLICK_ACTION, (int)value); }
    public bool FullscreenHideCursor { get => GetInt(Native.LMB_BOX_FULLSCREEN_HIDE_CURSOR) != 0; set => SetInt(Native.LMB_BOX_FULLSCREEN_HIDE_CURSOR, value ? 1 : 0); }
    public bool FullscreenMenuOnAlt { get => GetInt(Native.LMB_BOX_FULLSCREEN_MENU_ON_ALT) != 0; set => SetInt(Native.LMB_BOX_FULLSCREEN_MENU_ON_ALT, value ? 1 : 0); }
    /// <summary>After pixel edits only their part of the view is composed again (default true).</summary>
    public bool PartialRendering { get => GetInt(Native.LMB_BOX_PARTIAL_RENDERING) != 0; set => SetInt(Native.LMB_BOX_PARTIAL_RENDERING, value ? 1 : 0); }
    public void EnterFullscreen() => Fullscreen = true;
    public void ExitFullscreen() => Fullscreen = false;
    public void ToggleFullscreen() => Fullscreen = !Fullscreen;

    // ---- the adapter side ----------------------------------------------------
    public void SetViewportSize(int width, int height) => Native.lmb_box_set_viewport_size(H, width, height);
    public SizeI ViewportSize { get { int w, h; Native.lmb_box_get_viewport_size(H, &w, &h); return new SizeI(w, h); } }
    public void SetDevicePixelRatio(double ratio) => Native.lmb_box_set_device_pixel_ratio(H, ratio);
    public double DevicePixelRatio => Native.lmb_box_get_device_pixel_ratio(H);
    /// <summary>The document's size (else the layers' union).</summary>
    public SizeI ContentSize { get { int w, h; Native.lmb_box_get_content_size(H, &w, &h); return new SizeI(w, h); } }

    public bool ProcessMousePress(double x, double y, MouseButton b, Modifiers m = Modifiers.None) => Native.lmb_box_mouse_press(H, x, y, (int)b, (int)m) != 0;
    public bool ProcessMouseMove(double x, double y, Modifiers m = Modifiers.None) => Native.lmb_box_mouse_move(H, x, y, (int)m) != 0;
    public bool ProcessMouseRelease(double x, double y, MouseButton b, Modifiers m = Modifiers.None) => Native.lmb_box_mouse_release(H, x, y, (int)b, (int)m) != 0;
    public bool ProcessMouseDoubleClick(double x, double y, MouseButton b, Modifiers m = Modifiers.None) => Native.lmb_box_mouse_double_click(H, x, y, (int)b, (int)m) != 0;
    /// <summary>Wheel delta in notches (+1 = one notch away from the user = zoom in).</summary>
    public bool ProcessWheel(double x, double y, double notches, Modifiers m = Modifiers.None) => Native.lmb_box_wheel(H, x, y, notches, (int)m) != 0;
    public void ProcessMouseLeave() => Native.lmb_box_mouse_leave(H);
    public bool ProcessKeyPress(Key k, Modifiers m = Modifiers.None, bool autoRepeat = false) => Native.lmb_box_key_press(H, (int)k, (int)m, autoRepeat ? 1 : 0) != 0;
    /// <summary>Typed text from the toolkit (input method included): EditText while Editing.TextInput is on.</summary>
    public bool ProcessTextInput(string text) => !string.IsNullOrEmpty(text) && Native.lmb_box_text_input(H, text) != 0;
    public bool ProcessKeyRelease(Key k, Modifiers m = Modifiers.None, bool autoRepeat = false) => Native.lmb_box_key_release(H, (int)k, (int)m, autoRepeat ? 1 : 0) != 0;
    public bool WantsKey(Key k, Modifiers m = Modifiers.None) => Native.lmb_box_wants_key(H, (int)k, (int)m) != 0;
    public void ProcessFocusIn(FocusReason r) => Native.lmb_box_focus_in(H, (int)r);
    public void ProcessFocusOut() => Native.lmb_box_focus_out(H);
    public CursorShape Cursor => (CursorShape)Native.lmb_box_cursor(H);
    public void Tick() => Native.lmb_box_tick(H);
    public bool NeedsTick => Native.lmb_box_needs_tick(H) != 0;
    public void RequestUpdate() => Native.lmb_box_request_update(H);
    public void RequestTick() => Native.lmb_box_request_tick(H);

    public IReadOnlyList<StatusMessage> Messages
    {
        get
        {
            var list = new List<StatusMessage>();
            int n = Native.lmb_box_message_count(H);
            for (int i = 0; i < n; ++i)
                list.Add(new StatusMessage(Strings.Read((p, c) => Native.lmb_box_get_message(H, i, (byte*)p, c))));
            return list;
        }
    }

    /// <summary>Draws the view into a premultiplied BGRA buffer.</summary>
    public bool Render(IntPtr data, int width, int height, int stride) => Native.lmb_box_render(H, (byte*)data, width, height, stride) == 0;
    public bool Render(Span<byte> data, int width, int height, int stride)
    {
        fixed (byte* p = data)
            return Native.lmb_box_render(H, p, width, height, stride) == 0;
    }
    public Image? RenderToImage()
    {
        SizeI v = ViewportSize;
        if (v.IsEmpty)
            return null;
        var img = new Image(v.Width, v.Height);
        return Render(img.Data, v.Width, v.Height, img.Stride) ? img : null;
    }
    /// <summary>The document composed at 100 %.</summary>
    public Image? Composite()
    {
        SizeI s = ContentSize;
        if (s.IsEmpty)
            return null;
        var img = new Image(s.Width, s.Height);
        fixed (byte* p = img.Data)
            return Native.lmb_box_render_composite(H, p, s.Width, s.Height, img.Stride) == 0 ? img : null;
    }

    /// <summary>Saves the composite; the format comes from the extension. Throws IOException on failure.</summary>
    public void Save(string path, bool withAdjustments = true)
    {
        Span<byte> err = stackalloc byte[512];
        fixed (byte* e = err)
            if (Native.lmb_box_save_ex(H, path, withAdjustments ? 1 : 0, e, err.Length) != 0)
                throw new System.IO.IOException(Strings.Error(err));
    }

    /// <summary>The timeline as an animated GIF (end -1: to the end; frameRate 0: automatic; loops 0: forever, -1: once).</summary>
    public void SaveAnimation(string path, double start = 0, double end = -1, double frameRate = 0, int loops = 0, int colors = 256,
                              bool dither = true)
    {
        Span<byte> err = stackalloc byte[512];
        fixed (byte* e = err)
            if (Native.lmb_box_save_animation(H, path, start, end, frameRate, loops, colors, dither ? 1 : 0, e, err.Length) != 0)
                throw new System.IO.IOException(Strings.Error(err));
    }

    // ---- events (the C++ names without "on") ----------------------------------
    public event EventHandler? UpdateRequest;
    public event EventHandler? TickRequest;
    public event EventHandler<ValueEventArgs<double>>? ZoomChange;
    public event EventHandler<ValueEventArgs<PointF>>? Pan;
    public event EventHandler<ValueEventArgs<CursorShape>>? CursorChange;
    public event EventHandler<PointerEventArgs>? MouseMove;
    public event EventHandler<LayerEventArgs>? LayerAdd;
    public event EventHandler<LayerEventArgs>? LayerRemove;
    public event EventHandler<LayerEventArgs>? LayerReorder;
    public event EventHandler<LayerEventArgs>? LayerVisibilityChange;
    public event EventHandler<LayerEventArgs>? LayerStyleChange;
    public event EventHandler<LayerEventArgs>? LayerAdjustmentChange;
    public event EventHandler<LayerEventArgs>? LayerRotationChange;
    public event EventHandler<LayerEventArgs>? LayerTransformChange;
    public event EventHandler<PixelsChangeEventArgs>? LayerPixelsChange;
    public event EventHandler<LayerEventArgs>? MediaLoaded;
    public event EventHandler<MediaEventArgs>? MediaError;
    public event EventHandler<LayerEventArgs>? StillEnhanced;
    public event EventHandler<StillEnhanceEventArgs>? BeforeStillEnhance;
    public event EventHandler<StillEnhanceEventArgs>? StillEnhance;
    public event EventHandler<CancelableValueEventArgs<double>>? BeforeZoomChange;
    public event EventHandler<CancelableValueEventArgs<PointF>>? BeforePan;
    public event EventHandler<BeforeLayerEventArgs>? BeforeLayerRemove;
    public event EventHandler<BeforeLayerEventArgs>? BeforeLayerReorder;
    public event EventHandler<BeforeLayerEventArgs>? BeforeLayerVisibilityChange;
    public event EventHandler<MediaEventArgs>? BeforeMediaLoad;
    public event EventHandler? Play;
    public event EventHandler? Pause;
    public event EventHandler<CancelableEventArgs>? BeforePlay;
    public event EventHandler<CancelableEventArgs>? BeforePause;
    public event EventHandler<TimeSkipEventArgs>? TimeSkip;
    public event EventHandler<TimeSkipEventArgs>? BeforeTimeSkip;
    public event EventHandler<ValueEventArgs<int>>? FrameSkip;
    public event EventHandler<CancelableValueEventArgs<int>>? BeforeFrameSkip;
    public event EventHandler<ValueEventArgs<double>>? TimeUpdate;
    public event EventHandler? MediaEnd;
    public event EventHandler? Repeat;
    public event EventHandler<ValueEventArgs<double>>? DurationChange;
    public event EventHandler<ValueEventArgs<double>>? VolumeChange;
    public event EventHandler<ValueEventArgs<bool>>? MuteChange;
    public event EventHandler<ValueEventArgs<double>>? SpeedChange;
    public event EventHandler<ValueEventArgs<bool>>? RepeatChange;
    public event EventHandler<ValueEventArgs<int>>? TimeRangeEnter;
    public event EventHandler<ValueEventArgs<int>>? TimeRangeLeave;
    public event EventHandler? TimeRangesChange;
    public event EventHandler<ValueEventArgs<int>>? TimeRangeSelect;
    public event EventHandler<ValueEventArgs<bool>>? StillEnhancingChange;
    public event EventHandler<ValueEventArgs<bool>>? FullscreenChange;
    public event EventHandler<CancelableValueEventArgs<bool>>? BeforeFullscreenChange;
    public event EventHandler<ValueEventArgs<int>>? FullscreenScreenChange;
    public event EventHandler? FullscreenMenuRequest;
    public event EventHandler<ValueEventArgs<bool>>? ControlPanelVisibilityChange;
    public event EventHandler<MarkerEventArgs>? MarkerAdd;
    public event EventHandler<MarkerEventArgs>? MarkerRemove;
    public event EventHandler<MarkerEventArgs>? MarkerMove;
    public event EventHandler<MarkerEventArgs>? BeforeMarkerAdd;
    public event EventHandler<MarkerEventArgs>? BeforeMarkerRemove;
    public event EventHandler<MarkerEventArgs>? BeforeMarkerMove;
    public event EventHandler<ValueEventArgs<bool>>? MinimapVisibilityChange;
    public event EventHandler<ValueEventArgs<HotkeyAction>>? Hotkey;
    public event EventHandler<CancelableValueEventArgs<HotkeyAction>>? BeforeHotkey;
    public event EventHandler<ValueEventArgs<DockSide>>? DockGeometryChange;
    public event EventHandler<DockEventArgs>? DockVisibilityChange;
    public event EventHandler<DockEventArgs>? BeforeDockShow;
    public event EventHandler<ValueEventArgs<SizeI>>? DocumentSizeChange;
    public event EventHandler<EditEventArgs>? EditPress;
    public event EventHandler<EditEventArgs>? EditMove;
    public event EventHandler<EditEventArgs>? EditRelease;
    public event EventHandler<EditEventArgs>? EditHover;
    public event EventHandler? EditLeave;
    public event EventHandler<EditEventArgs>? DoubleClick;
    public event EventHandler<EditKeyEventArgs>? EditKey;           // Editing.TextInput: a key went down (also repeats)
    public event EventHandler<ValueEventArgs<string>>? EditText; // Editing.TextInput: typed characters

    private static void OnNativeEvent(IntPtr user, Native.Event* e)
    {
        if (GCHandle.FromIntPtr(user).Target is not LoupeMediaBox box)
            return;
        try
        {
            box.Dispatch(e);
        }
        catch (Exception ex) // never across the native boundary
        {
            Console.Error.WriteLine($"LoupeMediaBox event handler: {ex}");
        }
    }

    private void Dispatch(Native.Event* e)
    {
        Layer? layer = LayerFor(e->layer);
        LayerEventArgs L() => new(layer!, e->layer_index);
        bool Cancel(CancelableEventArgs a) { if (a.Cancel) e->cancel = 1; return a.Cancel; }
        EditEventArgs Edit() => new(new PointF(e->image_x, e->image_y), new PointF(e->x, e->y), (MouseButton)e->flag, (Modifiers)e->modifiers);
        switch (e->type)
        {
            case Native.LMB_EVENT_UPDATE_REQUEST: UpdateRequest?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_TICK_REQUEST: TickRequest?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_ZOOM_CHANGE: ZoomChange?.Invoke(this, new(e->value)); break;
            case Native.LMB_EVENT_PAN: Pan?.Invoke(this, new(new PointF(e->x, e->y))); break;
            case Native.LMB_EVENT_CURSOR_CHANGE: CursorChange?.Invoke(this, new((CursorShape)e->flag)); break;
            case Native.LMB_EVENT_MOUSE_MOVE:
                MouseMove?.Invoke(this, new PointerEventArgs(new PointF(e->x, e->y), new PointF(e->image_x, e->image_y), e->flag != 0, (Modifiers)e->modifiers));
                break;
            case Native.LMB_EVENT_LAYER_ADD: LayerAdd?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_REMOVE:
                LayerRemove?.Invoke(this, L());
                if (layer != null) // (fired right before the removal: the handle dies)
                {
                    layerObjects.Remove(e->layer);
                    layer.Invalidate();
                }
                break;
            case Native.LMB_EVENT_LAYER_REORDER: LayerReorder?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_VISIBILITY_CHANGE: LayerVisibilityChange?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_STYLE_CHANGE: LayerStyleChange?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_ADJUSTMENT_CHANGE: LayerAdjustmentChange?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_ROTATION_CHANGE: LayerRotationChange?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_TRANSFORM_CHANGE: LayerTransformChange?.Invoke(this, L()); break;
            case Native.LMB_EVENT_LAYER_PIXELS_CHANGE:
                LayerPixelsChange?.Invoke(this, new PixelsChangeEventArgs(layer!, new RectI((int)e->x, (int)e->y, (int)e->image_x, (int)e->image_y)));
                break;
            case Native.LMB_EVENT_MEDIA_LOADED: MediaLoaded?.Invoke(this, L()); break;
            case Native.LMB_EVENT_MEDIA_ERROR: MediaError?.Invoke(this, new MediaEventArgs(layer!, Strings.FromPointer(e->message))); break;
            case Native.LMB_EVENT_STILL_ENHANCED: StillEnhanced?.Invoke(this, L()); break;
            case Native.LMB_EVENT_BEFORE_STILL_ENHANCE:
            {
                var a = new StillEnhanceEventArgs(this, layer!, e->flag, false);
                BeforeStillEnhance?.Invoke(this, a);
                e->flag = a.Steps;
                Cancel(a);
                break;
            }
            case Native.LMB_EVENT_STILL_ENHANCE: StillEnhance?.Invoke(this, new StillEnhanceEventArgs(this, layer!, e->flag, true)); break;
            case Native.LMB_EVENT_BEFORE_ZOOM_CHANGE: { var a = new CancelableValueEventArgs<double>(e->value); BeforeZoomChange?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_PAN: { var a = new CancelableValueEventArgs<PointF>(new PointF(e->x, e->y)); BeforePan?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_LAYER_REMOVE: { var a = new BeforeLayerEventArgs(layer!, e->layer_index, 0); BeforeLayerRemove?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_LAYER_REORDER: { var a = new BeforeLayerEventArgs(layer!, e->layer_index, e->flag); BeforeLayerReorder?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_LAYER_VISIBILITY_CHANGE: { var a = new BeforeLayerEventArgs(layer!, e->layer_index, e->flag); BeforeLayerVisibilityChange?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_MEDIA_LOAD: { var a = new MediaEventArgs(layer!, Strings.FromPointer(e->message)); BeforeMediaLoad?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_PLAY: Play?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_PAUSE: Pause?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_BEFORE_PLAY: { var a = new CancelableEventArgs(); BeforePlay?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_PAUSE: { var a = new CancelableEventArgs(); BeforePause?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_TIME_SKIP: TimeSkip?.Invoke(this, new TimeSkipEventArgs(e->x, e->y)); break;
            case Native.LMB_EVENT_BEFORE_TIME_SKIP: { var a = new TimeSkipEventArgs(e->x, e->y); BeforeTimeSkip?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_FRAME_SKIP: FrameSkip?.Invoke(this, new(e->flag)); break;
            case Native.LMB_EVENT_BEFORE_FRAME_SKIP: { var a = new CancelableValueEventArgs<int>(e->flag); BeforeFrameSkip?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_TIME_UPDATE: TimeUpdate?.Invoke(this, new(e->value)); break;
            case Native.LMB_EVENT_MEDIA_END: MediaEnd?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_REPEAT: Repeat?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_DURATION_CHANGE: DurationChange?.Invoke(this, new(e->value)); break;
            case Native.LMB_EVENT_VOLUME_CHANGE: VolumeChange?.Invoke(this, new(e->value)); break;
            case Native.LMB_EVENT_MUTE_CHANGE: MuteChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_SPEED_CHANGE: SpeedChange?.Invoke(this, new(e->value)); break;
            case Native.LMB_EVENT_REPEAT_CHANGE: RepeatChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_TIME_RANGE_ENTER: TimeRangeEnter?.Invoke(this, new(e->flag)); break;
            case Native.LMB_EVENT_TIME_RANGE_LEAVE: TimeRangeLeave?.Invoke(this, new(e->flag)); break;
            case Native.LMB_EVENT_TIME_RANGES_CHANGE: TimeRangesChange?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_TIME_RANGE_SELECT: TimeRangeSelect?.Invoke(this, new(e->flag)); break;
            case Native.LMB_EVENT_STILL_ENHANCING_CHANGE: StillEnhancingChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_FULLSCREEN_CHANGE: FullscreenChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_BEFORE_FULLSCREEN_CHANGE: { var a = new CancelableValueEventArgs<bool>(e->flag != 0); BeforeFullscreenChange?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_FULLSCREEN_SCREEN_CHANGE: FullscreenScreenChange?.Invoke(this, new(e->flag)); break;
            case Native.LMB_EVENT_FULLSCREEN_MENU_REQUEST: FullscreenMenuRequest?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_CONTROL_PANEL_VISIBILITY_CHANGE: ControlPanelVisibilityChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_MARKER_ADD: MarkerAdd?.Invoke(this, new MarkerEventArgs(e->flag, e->image_x, e->image_y)); break;
            case Native.LMB_EVENT_MARKER_REMOVE: MarkerRemove?.Invoke(this, new MarkerEventArgs(e->flag, e->image_x, e->image_y)); break;
            case Native.LMB_EVENT_MARKER_MOVE: MarkerMove?.Invoke(this, new MarkerEventArgs(e->flag, e->image_x, e->image_y)); break;
            case Native.LMB_EVENT_BEFORE_MARKER_ADD: { var a = new MarkerEventArgs(-1, e->image_x, e->image_y); BeforeMarkerAdd?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_MARKER_REMOVE: { var a = new MarkerEventArgs(e->flag, e->image_x, e->image_y); BeforeMarkerRemove?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_BEFORE_MARKER_MOVE: { var a = new MarkerEventArgs(e->flag, e->image_x, e->image_y); BeforeMarkerMove?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_MINIMAP_VISIBILITY_CHANGE: MinimapVisibilityChange?.Invoke(this, new(e->flag != 0)); break;
            case Native.LMB_EVENT_HOTKEY: Hotkey?.Invoke(this, new((HotkeyAction)e->flag)); break;
            case Native.LMB_EVENT_BEFORE_HOTKEY: { var a = new CancelableValueEventArgs<HotkeyAction>((HotkeyAction)e->flag); BeforeHotkey?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_DOCK_GEOMETRY_CHANGE: DockGeometryChange?.Invoke(this, new((DockSide)e->flag)); break;
            case Native.LMB_EVENT_DOCK_VISIBILITY_CHANGE: DockVisibilityChange?.Invoke(this, new DockEventArgs((DockSide)e->flag, e->value != 0)); break;
            case Native.LMB_EVENT_BEFORE_DOCK_SHOW: { var a = new DockEventArgs((DockSide)e->flag, true); BeforeDockShow?.Invoke(this, a); Cancel(a); break; }
            case Native.LMB_EVENT_DOCUMENT_SIZE_CHANGE: DocumentSizeChange?.Invoke(this, new(new SizeI((int)e->x, (int)e->y))); break;
            case Native.LMB_EVENT_EDIT_PRESS: EditPress?.Invoke(this, Edit()); break;
            case Native.LMB_EVENT_EDIT_MOVE: EditMove?.Invoke(this, Edit()); break;
            case Native.LMB_EVENT_EDIT_RELEASE: EditRelease?.Invoke(this, Edit()); break;
            case Native.LMB_EVENT_EDIT_HOVER: EditHover?.Invoke(this, Edit()); break;
            case Native.LMB_EVENT_EDIT_LEAVE: EditLeave?.Invoke(this, EventArgs.Empty); break;
            case Native.LMB_EVENT_DOUBLE_CLICK: DoubleClick?.Invoke(this, Edit()); break;
            case Native.LMB_EVENT_EDIT_KEY: EditKey?.Invoke(this, new EditKeyEventArgs((Key)e->flag, (Modifiers)e->modifiers, e->value != 0)); break;
            case Native.LMB_EVENT_EDIT_TEXT: EditText?.Invoke(this, new(Strings.FromPointer(e->message))); break;
        }
    }
}
