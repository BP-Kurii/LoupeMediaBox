// The parts of a box (.NET): Zoom, ControlPanel, Markers, Minimap, Document, Editing,
// Overlays, Hotkeys, Docks, Sync. Each is a thin wrapper over the C API.

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using Lmb.Interop;

namespace Lmb;

/// <summary>box.Zoom: the view (widget = image * Factor + Offset) and how the mouse changes it.</summary>
public sealed unsafe class Zoom
{
    private readonly LoupeMediaBox box;
    internal Zoom(LoupeMediaBox box) => this.box = box;
    private double D(int p) => Native.lmb_zoom_get_double(box.H, p);
    private void D(int p, double v) => Native.lmb_zoom_set_double(box.H, p, v);
    private int I(int p) => Native.lmb_zoom_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_zoom_set_int(box.H, p, v);
    /// <summary>1.0 = 100 %; setting it zooms around the viewport center.</summary>
    public double Factor { get => D(Native.LMB_ZOOM_FACTOR); set => D(Native.LMB_ZOOM_FACTOR, value); }
    public double OffsetX { get => D(Native.LMB_ZOOM_OFFSET_X); set => D(Native.LMB_ZOOM_OFFSET_X, value); }
    public double OffsetY { get => D(Native.LMB_ZOOM_OFFSET_Y); set => D(Native.LMB_ZOOM_OFFSET_Y, value); }
    public double MinFactor { get => D(Native.LMB_ZOOM_MIN_FACTOR); set => D(Native.LMB_ZOOM_MIN_FACTOR, value); }
    public double MaxFactor { get => D(Native.LMB_ZOOM_MAX_FACTOR); set => D(Native.LMB_ZOOM_MAX_FACTOR, value); }
    public double Step { get => D(Native.LMB_ZOOM_STEP); set => D(Native.LMB_ZOOM_STEP, value); }
    public bool ZoomLocked { get => I(Native.LMB_ZOOM_ZOOM_LOCKED) != 0; set => I(Native.LMB_ZOOM_ZOOM_LOCKED, value ? 1 : 0); }
    public bool PanLocked { get => I(Native.LMB_ZOOM_PAN_LOCKED) != 0; set => I(Native.LMB_ZOOM_PAN_LOCKED, value ? 1 : 0); }
    public PanAxis PanAxis { get => (PanAxis)I(Native.LMB_ZOOM_PAN_AXIS); set => I(Native.LMB_ZOOM_PAN_AXIS, (int)value); }
    /// <summary>How far the image may be moved out of the view (every view change), default None.</summary>
    public PanLimit PanLimit { get => (PanLimit)I(Native.LMB_ZOOM_PAN_LIMIT); set => I(Native.LMB_ZOOM_PAN_LIMIT, (int)value); }
    /// <summary>PanLimit.Visible: device pixels of the image that stay in view, default 32.</summary>
    public double PanLimitMargin { get => D(Native.LMB_ZOOM_PAN_LIMIT_MARGIN); set => D(Native.LMB_ZOOM_PAN_LIMIT_MARGIN, value); }
    public Modifiers WheelModifiers { get => (Modifiers)I(Native.LMB_ZOOM_WHEEL_MODIFIERS); set => I(Native.LMB_ZOOM_WHEEL_MODIFIERS, (int)value); }
    public Modifiers PanModifiers { get => (Modifiers)I(Native.LMB_ZOOM_PAN_MODIFIERS); set => I(Native.LMB_ZOOM_PAN_MODIFIERS, (int)value); }
    public MouseButton PanButton { get => (MouseButton)I(Native.LMB_ZOOM_PAN_BUTTON); set => I(Native.LMB_ZOOM_PAN_BUTTON, (int)value); }
    /// <summary>Nearest stays pixel-exact (pixel editors); Auto smooths above 100 % while EnhancedUpscaling.</summary>
    public Interpolation Interpolation { get => (Interpolation)I(Native.LMB_ZOOM_INTERPOLATION); set => I(Native.LMB_ZOOM_INTERPOLATION, (int)value); }
    public bool FitOnLoad { get => I(Native.LMB_ZOOM_FIT_ON_LOAD) != 0; set => I(Native.LMB_ZOOM_FIT_ON_LOAD, value ? 1 : 0); }
    /// <summary>Stay fitted (after Fit/Fill) when the viewport, free area or content size changes.</summary>
    /// <summary>Below 100 % (not with nearest interpolation): how image layers are reduced.</summary>
    public DownscaleFilter DownscaleFilter { get => (DownscaleFilter)I(Native.LMB_ZOOM_DOWNSCALE_FILTER); set => I(Native.LMB_ZOOM_DOWNSCALE_FILTER, (int)value); }
    public bool AutoFit { get => I(Native.LMB_ZOOM_AUTO_FIT) != 0; set => I(Native.LMB_ZOOM_AUTO_FIT, value ? 1 : 0); }
    public bool EnhancedUpscaling { get => I(Native.LMB_ZOOM_ENHANCED_UPSCALING) != 0; set => I(Native.LMB_ZOOM_ENHANCED_UPSCALING, value ? 1 : 0); }
    public bool ZoomModeActive => I(Native.LMB_ZOOM_ZOOM_MODE) != 0;
    public bool PanModeActive => I(Native.LMB_ZOOM_PAN_MODE) != 0;
    public void EnterZoomMode() => I(Native.LMB_ZOOM_ZOOM_MODE, 1);
    public void ExitZoomMode() => I(Native.LMB_ZOOM_ZOOM_MODE, 0);
    public void EnterPanMode() => I(Native.LMB_ZOOM_PAN_MODE, 1);
    public void ExitPanMode() => I(Native.LMB_ZOOM_PAN_MODE, 0);
    public void ZoomIn() => Native.lmb_zoom_do(box.H, Native.LMB_ZOOM_IN);
    public void ZoomOut() => Native.lmb_zoom_do(box.H, Native.LMB_ZOOM_OUT);
    public void ZoomOriginal() => Native.lmb_zoom_do(box.H, Native.LMB_ZOOM_ORIGINAL);
    public void ZoomFit() => Native.lmb_zoom_do(box.H, Native.LMB_ZOOM_FIT);
    public void ZoomFill() => Native.lmb_zoom_do(box.H, Native.LMB_ZOOM_FILL);
    public void ZoomTo(double factor) => Native.lmb_zoom_zoom_to(box.H, factor);
    public void ZoomAt(PointF widget, double factor) => Native.lmb_zoom_zoom_at(box.H, widget.X, widget.Y, factor);
    public void PanBy(double dx, double dy) => Native.lmb_zoom_pan_by(box.H, dx, dy);
    public void CenterOn(PointF image) => Native.lmb_zoom_center_on(box.H, image.X, image.Y);
    public PointF WidgetToImage(PointF p) { double x, y; Native.lmb_zoom_widget_to_image(box.H, p.X, p.Y, &x, &y); return new PointF(x, y); }
    public PointF ImageToWidget(PointF p) { double x, y; Native.lmb_zoom_image_to_widget(box.H, p.X, p.Y, &x, &y); return new PointF(x, y); }
    public RectF VisibleImageRect { get { double x, y, w, h; Native.lmb_zoom_visible_image_rect(box.H, &x, &y, &w, &h); return new RectF(x, y, w, h); } }
}

/// <summary>box.Document: the canvas the layers are shown and saved on, and the .lmb file.</summary>
public sealed unsafe class Document
{
    private readonly LoupeMediaBox box;
    internal Document(LoupeMediaBox box) => this.box = box;
    public SizeI Size { get { int w, h; Native.lmb_document_get_size(box.H, &w, &h); return new SizeI(w, h); } }
    /// <summary>Setting fixes the document (the other side stays when it has one).</summary>
    public int Width { get => Size.Width; set => Native.lmb_document_set_width(box.H, value); }
    public int Height { get => Size.Height; set => Native.lmb_document_set_height(box.H, value); }
    public void SetSize(int width, int height) { Native.lmb_document_set_width(box.H, width); Native.lmb_document_set_height(box.H, height); }
    public bool IsDefined => !Size.IsEmpty;
    public bool IsAutomatic => Native.lmb_document_is_automatic(box.H) != 0;
    public void Reset() => Native.lmb_document_reset(box.H);
    /// <summary>The layer styles' global light: degrees, default 120.</summary>
    public double GlobalLightAngle
    {
        get { double a, alt; Native.lmb_document_get_global_light(box.H, &a, &alt); return a; }
        set { double a, alt; Native.lmb_document_get_global_light(box.H, &a, &alt); Native.lmb_document_set_global_light(box.H, value, alt); }
    }
    public double GlobalLightAltitude
    {
        get { double a, alt; Native.lmb_document_get_global_light(box.H, &a, &alt); return alt; }
        set { double a, alt; Native.lmb_document_get_global_light(box.H, &a, &alt); Native.lmb_document_set_global_light(box.H, a, value); }
    }
    /// <summary>The working space, default sRGB; null sets sRGB. Only matrix/TRC RGB profiles.</summary>
    public ColorProfile ColorProfile
    {
        get => ColorProfile.FromGetter((b, n) => Native.lmb_document_get_color_profile(box.H, (byte*)b, n)) ?? ColorProfile.Srgb;
        set
        {
            if (ColorProfile.Set(value, (p, n) => Native.lmb_document_set_color_profile(box.H, (byte*)p, n)) == 0)
                throw new ArgumentException("this profile can't be a working space (only matrix/TRC RGB profiles)");
        }
    }
    /// <summary>The whole picture (document, layers, markers) clockwise.</summary>
    public void Turn(int quarterTurns) => Native.lmb_document_turn(box.H, quarterTurns);
    public int Channels { get => Native.lmb_document_get_channels(box.H); set => Native.lmb_document_set_channels(box.H, value); }
    public string Name { get => Strings.Read((p, n) => Native.lmb_document_get_name(box.H, (byte*)p, n)); set => Native.lmb_document_set_name(box.H, value ?? ""); }
    public int Revision => Native.lmb_document_revision(box.H);

    /// <summary>Saves the work as a .lmb file. Throws IOException on failure.</summary>
    public void Save(string path, bool layerImages = true, bool preview = true, int pngCompression = 0)
    {
        Span<byte> err = stackalloc byte[1024];
        fixed (byte* e = err)
            if (Native.lmb_document_save(box.H, path, layerImages ? 1 : 0, preview ? 1 : 0, pngCompression, e, err.Length) != 0)
                throw new IOException(Strings.Error(err));
    }

    /// <summary>Opens a .lmb file; returns the warnings (missing sources shown from their saved pictures).</summary>
    public IReadOnlyList<string> Load(string path)
    {
        byte[] err = new byte[1024], warn = new byte[65536];
        int r;
        fixed (byte* e = err)
        fixed (byte* w = warn)
            r = Native.lmb_document_load(box.H, path, e, err.Length, w, warn.Length);
        if (r != 0)
            throw new IOException(Strings.Error(err));
        string text = Strings.Error(warn);
        return text.Length == 0 ? Array.Empty<string>() : text.Split('\n', StringSplitOptions.RemoveEmptyEntries);
    }

    /// <summary>Builds the box from a description: the .lmb manifest's JSON without pictures, as the
    /// designers write it. "layers" replaces the layers, "document" the document; other settings
    /// change only when they are there. Sources are relative to <paramref name="baseDirectory"/>
    /// (null or empty: the current directory) or absolute. Returns the warnings (missing sources);
    /// throws FormatException for JSON that is no description.</summary>
    public IReadOnlyList<string> LoadDescription(string json, string? baseDirectory = null)
    {
        byte[] err = new byte[1024], warn = new byte[65536];
        int r;
        fixed (byte* e = err)
        fixed (byte* w = warn)
            r = Native.lmb_document_load_description(box.H, json, baseDirectory ?? "", e, err.Length, w, warn.Length);
        if (r != 0)
            throw new FormatException(Strings.Error(err));
        string text = Strings.Error(warn);
        return text.Length == 0 ? Array.Empty<string>() : text.Split('\n', StringSplitOptions.RemoveEmptyEntries);
    }

    /// <summary>The box as a description (JSON; sources relative to <paramref name="baseDirectory"/> where possible).</summary>
    public string Description(string? baseDirectory = null) =>
        Strings.Read((p, n) => Native.lmb_document_description(box.H, baseDirectory ?? "", (byte*)p, n));
}

/// <summary>A playback time range on the timeline (seconds); null = the timeline start / end.</summary>
public readonly record struct TimeRange(double? Start, double? End);

/// <summary>box.ControlPanel: playback (one timeline for all media layers) and the built-in panel.</summary>
public sealed class ControlPanel
{
    private readonly LoupeMediaBox box;
    internal ControlPanel(LoupeMediaBox box) => this.box = box;
    private double D(int p) => Native.lmb_playback_get_double(box.H, p);
    private void D(int p, double v) => Native.lmb_playback_set_double(box.H, p, v);
    private int I(int p) => Native.lmb_playback_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_playback_set_int(box.H, p, v);
    private bool B(int p) => I(p) != 0;
    private void B(int p, bool v) => I(p, v ? 1 : 0);

    public void Play() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_PLAY);
    public void Pause() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_PAUSE);
    public void TogglePlay() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_TOGGLE_PLAY);
    public void Stop() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_STOP);
    public void NextFrame() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_NEXT_FRAME);
    public void PrevFrame() => Native.lmb_playback_do(box.H, Native.LMB_PLAYBACK_PREV_FRAME);
    public bool IsPlaying => B(Native.LMB_PLAYBACK_PLAYING);
    public double Duration => D(Native.LMB_PLAYBACK_DURATION);
    public double CurrentTime { get => D(Native.LMB_PLAYBACK_CURRENT_TIME); set => D(Native.LMB_PLAYBACK_CURRENT_TIME, value); }
    public double Volume { get => D(Native.LMB_PLAYBACK_VOLUME); set => D(Native.LMB_PLAYBACK_VOLUME, value); }
    public double Speed { get => D(Native.LMB_PLAYBACK_SPEED); set => D(Native.LMB_PLAYBACK_SPEED, value); }
    public bool Muted { get => B(Native.LMB_PLAYBACK_MUTED); set => B(Native.LMB_PLAYBACK_MUTED, value); }
    public bool Repeat { get => B(Native.LMB_PLAYBACK_REPEAT); set => B(Native.LMB_PLAYBACK_REPEAT, value); }
    public bool AutoPlay { get => B(Native.LMB_PLAYBACK_AUTO_PLAY); set => B(Native.LMB_PLAYBACK_AUTO_PLAY, value); }
    public bool StillEnhancement { get => B(Native.LMB_PLAYBACK_STILL_ENHANCEMENT); set => B(Native.LMB_PLAYBACK_STILL_ENHANCEMENT, value); }
    public int StillEnhancementRadius { get => I(Native.LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS); set => I(Native.LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS, value); }
    public bool IsStillEnhancing => B(Native.LMB_PLAYBACK_STILL_ENHANCING);
    public bool HasAudio => B(Native.LMB_PLAYBACK_HAS_AUDIO);

    // ---- time ranges ----
    public bool TimeRangesEnabled { get => B(Native.LMB_PLAYBACK_TIME_RANGES_ENABLED); set => B(Native.LMB_PLAYBACK_TIME_RANGES_ENABLED, value); }
    public int AddTimeRange(double? start, double? end) => Native.lmb_playback_add_time_range(box.H, start ?? double.NaN, end ?? double.NaN);
    public bool RemoveTimeRange(int index) => Native.lmb_playback_remove_time_range(box.H, index) != 0;
    public void ClearTimeRanges() => Native.lmb_playback_clear_time_ranges(box.H);
    public int TimeRangeCount => Native.lmb_playback_time_range_count(box.H);
    public unsafe TimeRange GetTimeRange(int index)
    {
        double s, e;
        if (Native.lmb_playback_get_time_range(box.H, index, &s, &e) != 0)
            throw new ArgumentOutOfRangeException(nameof(index));
        return new TimeRange(double.IsNaN(s) ? null : s, double.IsNaN(e) ? null : e);
    }
    public void SetTimeRange(int index, TimeRange r)
    {
        if (Native.lmb_playback_set_time_range(box.H, index, r.Start ?? double.NaN, r.End ?? double.NaN) != 0)
            throw new ArgumentOutOfRangeException(nameof(index));
    }
    public int SelectedTimeRange { get => I(Native.LMB_PLAYBACK_SELECTED_TIME_RANGE); set => I(Native.LMB_PLAYBACK_SELECTED_TIME_RANGE, value); }
    public bool PlaySelectedTimeRangeOnly { get => B(Native.LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY); set => B(Native.LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY, value); }
    public int MarkTimeRangeStart() => Native.lmb_playback_mark_time_range_start(box.H);
    /// <summary>The host's still for StillEnhanceEventArgs.Id (any thread, later): replaces the shown frame.</summary>
    public unsafe bool ProvideStill(ulong id, Image still)
    {
        fixed (byte* p = still.Data)
            return Native.lmb_playback_provide_still(box.H, id, p, still.Width, still.Height, still.Stride, 0) == 1;
    }
    /// <summary>After cancelling BeforeStillEnhance: the built-in enhancement runs on this picture.</summary>
    public unsafe bool ProvideStillInput(ulong id, Image input)
    {
        fixed (byte* p = input.Data)
            return Native.lmb_playback_provide_still(box.H, id, p, input.Width, input.Height, input.Stride, 1) == 1;
    }
    public int MarkTimeRangeEnd() => Native.lmb_playback_mark_time_range_end(box.H);
    public bool SelectNextTimeRange() => Native.lmb_playback_select_next_time_range(box.H) != 0;
    public bool SelectPrevTimeRange() => Native.lmb_playback_select_prev_time_range(box.H) != 0;
    public bool RemoveSelectedTimeRange() => Native.lmb_playback_remove_selected_time_range(box.H) != 0;

    // ---- the built-in panel ----
    public bool Enabled { get => B(Native.LMB_PLAYBACK_PANEL_ENABLED); set => B(Native.LMB_PLAYBACK_PANEL_ENABLED, value); }
    public double Opacity { get => D(Native.LMB_PLAYBACK_PANEL_OPACITY); set => D(Native.LMB_PLAYBACK_PANEL_OPACITY, value); }
    public bool AutoHide { get => B(Native.LMB_PLAYBACK_PANEL_AUTO_HIDE); set => B(Native.LMB_PLAYBACK_PANEL_AUTO_HIDE, value); }
    public double AutoHideDelay { get => D(Native.LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY); set => D(Native.LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY, value); }
    public bool IsShown => B(Native.LMB_PLAYBACK_PANEL_SHOWN);
    public bool AllowSeek { get => B(Native.LMB_PLAYBACK_ALLOW_SEEK); set => B(Native.LMB_PLAYBACK_ALLOW_SEEK, value); }
    public bool AllowFrameStep { get => B(Native.LMB_PLAYBACK_ALLOW_FRAME_STEP); set => B(Native.LMB_PLAYBACK_ALLOW_FRAME_STEP, value); }
    public bool AllowSpeedChange { get => B(Native.LMB_PLAYBACK_ALLOW_SPEED_CHANGE); set => B(Native.LMB_PLAYBACK_ALLOW_SPEED_CHANGE, value); }
    public bool AllowVolumeChange { get => B(Native.LMB_PLAYBACK_ALLOW_VOLUME_CHANGE); set => B(Native.LMB_PLAYBACK_ALLOW_VOLUME_CHANGE, value); }
    public bool AllowRepeatChange { get => B(Native.LMB_PLAYBACK_ALLOW_REPEAT_CHANGE); set => B(Native.LMB_PLAYBACK_ALLOW_REPEAT_CHANGE, value); }
    public bool AllowTimeRangeEdit { get => B(Native.LMB_PLAYBACK_ALLOW_TIME_RANGE_EDIT); set => B(Native.LMB_PLAYBACK_ALLOW_TIME_RANGE_EDIT, value); }
    public bool HoverPreview { get => B(Native.LMB_PLAYBACK_HOVER_PREVIEW); set => B(Native.LMB_PLAYBACK_HOVER_PREVIEW, value); }
    public bool HoverPreviewExact { get => B(Native.LMB_PLAYBACK_HOVER_PREVIEW_EXACT); set => B(Native.LMB_PLAYBACK_HOVER_PREVIEW_EXACT, value); }
    public double HoverPreviewWidth { get => D(Native.LMB_PLAYBACK_HOVER_PREVIEW_WIDTH); set => D(Native.LMB_PLAYBACK_HOVER_PREVIEW_WIDTH, value); }
}

/// <summary>box.Markers: numbered points in image coordinates (disabled by default).</summary>
public sealed unsafe class Markers
{
    private readonly LoupeMediaBox box;
    internal Markers(LoupeMediaBox box) => this.box = box;
    private int I(int p) => Native.lmb_markers_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_markers_set_int(box.H, p, v);
    public bool Enabled { get => I(Native.LMB_MARKERS_ENABLED) != 0; set => I(Native.LMB_MARKERS_ENABLED, value ? 1 : 0); }
    public MarkerStyle Style { get => (MarkerStyle)I(Native.LMB_MARKERS_STYLE); set => I(Native.LMB_MARKERS_STYLE, (int)value); }
    public bool Numbered { get => I(Native.LMB_MARKERS_NUMBERED) != 0; set => I(Native.LMB_MARKERS_NUMBERED, value ? 1 : 0); }
    public MarkerColorMode ColorMode { get => (MarkerColorMode)I(Native.LMB_MARKERS_COLOR_MODE); set => I(Native.LMB_MARKERS_COLOR_MODE, (int)value); }
    public Modifiers Modifiers { get => (Modifiers)I(Native.LMB_MARKERS_MODIFIERS); set => I(Native.LMB_MARKERS_MODIFIERS, (int)value); }
    public double Size { get => Native.lmb_markers_get_double(box.H, Native.LMB_MARKERS_SIZE); set => Native.lmb_markers_set_double(box.H, Native.LMB_MARKERS_SIZE, value); }
    public double LineWidth { get => Native.lmb_markers_get_double(box.H, Native.LMB_MARKERS_LINE_WIDTH); set => Native.lmb_markers_set_double(box.H, Native.LMB_MARKERS_LINE_WIDTH, value); }
    public Color Color { get => Color.FromArgb(Native.lmb_markers_get_color(box.H)); set => Native.lmb_markers_set_color(box.H, value.ToArgb()); }
    public IReadOnlyList<Color> ColorSequence
    {
        get
        {
            int n = Native.lmb_markers_get_color_sequence(box.H, null, 0);
            var argb = new uint[Math.Max(0, n)];
            fixed (uint* p = argb)
                Native.lmb_markers_get_color_sequence(box.H, p, argb.Length);
            return Array.ConvertAll(argb, Color.FromArgb);
        }
        set
        {
            var argb = new uint[value.Count];
            for (int i = 0; i < argb.Length; ++i)
                argb[i] = value[i].ToArgb();
            fixed (uint* p = argb)
                Native.lmb_markers_set_color_sequence(box.H, p, argb.Length);
        }
    }
    public void EnterMarkerMode() => Native.lmb_markers_enter_mode(box.H);
    public void ExitMarkerMode() => Native.lmb_markers_exit_mode(box.H);
    public bool MarkerModeActive => Native.lmb_markers_mode_active(box.H) != 0;
    /// <summary>The new marker's index, -1 when canceled.</summary>
    public int Add(double x, double y) => Native.lmb_markers_add(box.H, x, y);
    public bool Remove(int index) => Native.lmb_markers_remove(box.H, index) == 0;
    public int RemoveNear(double x, double y, double maxDistance = double.PositiveInfinity) => Native.lmb_markers_remove_near(box.H, x, y, maxDistance);
    public int Nearest(double x, double y, double maxDistance = double.PositiveInfinity) => Native.lmb_markers_nearest(box.H, x, y, maxDistance);
    public void RemoveAll() => Native.lmb_markers_remove_all(box.H);
    public int Count => Native.lmb_markers_count(box.H);
    public PointF this[int index]
    {
        get
        {
            double x, y;
            if (Native.lmb_markers_get(box.H, index, &x, &y) != 0)
                throw new ArgumentOutOfRangeException(nameof(index));
            return new PointF(x, y);
        }
    }
    public bool Move(int index, double x, double y) => Native.lmb_markers_move(box.H, index, x, y) == 0;
    public Color ColorOf(int index) => Color.FromArgb(Native.lmb_markers_color_of(box.H, index));
}

/// <summary>box.Editing: hooks for editing hosts (the library has no tools).</summary>
public sealed unsafe class Editing
{
    private readonly LoupeMediaBox box;
    internal Editing(LoupeMediaBox box) => this.box = box;
    private int I(int p) => Native.lmb_editing_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_editing_set_int(box.H, p, v);
    private double D(int p) => Native.lmb_editing_get_double(box.H, p);
    private void D(int p, double v) => Native.lmb_editing_set_double(box.H, p, v);
    /// <summary>The edit button goes to EditPress/Move/Release (image coordinates) instead of panning.</summary>
    public bool Enabled { get => I(Native.LMB_EDITING_ENABLED) != 0; set => I(Native.LMB_EDITING_ENABLED, value ? 1 : 0); }
    public MouseButton Button { get => (MouseButton)I(Native.LMB_EDITING_BUTTON); set => I(Native.LMB_EDITING_BUTTON, (int)value); }
    public bool IsPressed => I(Native.LMB_EDITING_PRESSED) != 0;
    public bool PixelGrid { get => I(Native.LMB_EDITING_PIXEL_GRID) != 0; set => I(Native.LMB_EDITING_PIXEL_GRID, value ? 1 : 0); }
    public double PixelGridMinZoom { get => D(Native.LMB_EDITING_PIXEL_GRID_MIN_ZOOM); set => D(Native.LMB_EDITING_PIXEL_GRID_MIN_ZOOM, value); }
    public Color PixelGridColor { get => Color.FromArgb(Native.lmb_editing_get_grid_color(box.H)); set => Native.lmb_editing_set_grid_color(box.H, value.ToArgb()); }
    public bool BrushCursor { get => I(Native.LMB_EDITING_BRUSH_CURSOR) != 0; set => I(Native.LMB_EDITING_BRUSH_CURSOR, value ? 1 : 0); }
    public double BrushRadius { get => D(Native.LMB_EDITING_BRUSH_RADIUS); set => D(Native.LMB_EDITING_BRUSH_RADIUS, value); }
    public double BrushExactMinZoom { get => D(Native.LMB_EDITING_BRUSH_EXACT_MIN_ZOOM); set => D(Native.LMB_EDITING_BRUSH_EXACT_MIN_ZOOM, value); }
    public bool HidePointer { get => I(Native.LMB_EDITING_HIDE_POINTER) != 0; set => I(Native.LMB_EDITING_HIDE_POINTER, value ? 1 : 0); }
    /// <summary>While on, every key but Tab goes to EditKey (before the hotkeys) and typed text to EditText.</summary>
    public bool TextInput { get => I(Native.LMB_EDITING_TEXT_INPUT) != 0; set => I(Native.LMB_EDITING_TEXT_INPUT, value ? 1 : 0); }
    /// <summary>Your own brush: one byte per pixel (nonzero = covered); null: the disk of BrushRadius.</summary>
    /// <summary>Where the text caret is (image coordinates; an empty rectangle: unknown): the adapters put
    /// the input method's composition and candidate windows there while TextInput is on.</summary>
    public void SetTextCursor(RectF rect) => Native.lmb_editing_set_text_cursor(box.H, rect.X, rect.Y, rect.Width, rect.Height);
    /// <summary>The caret set with SetTextCursor (image coordinates), or null.</summary>
    public RectF? TextCursor => Rect(0);
    /// <summary>The caret in widget device pixels while TextInput is on, or null (adapters read it).</summary>
    public RectF? TextCursorInWidget => Rect(1);
    private RectF? Rect(int which)
    {
        double x, y, w, h;
        int ok = which == 0 ? Native.lmb_editing_get_text_cursor(box.H, &x, &y, &w, &h)
                            : Native.lmb_editing_get_text_cursor_in_widget(box.H, &x, &y, &w, &h);
        return ok != 0 ? new RectF(x, y, w, h) : null;
    }

    public void SetBrushStamp(byte[]? coverage, int width = 0, int height = 0)
    {
        if (coverage == null)
        {
            Native.lmb_editing_set_brush_stamp(box.H, null, 0, 0, 0);
            return;
        }
        fixed (byte* p = coverage)
            Native.lmb_editing_set_brush_stamp(box.H, p, width, height, width);
    }
}

/// <summary>box.Overlays: shapes, texts and pictures the core draws over the image.</summary>
public sealed class Overlays
{
    private readonly LoupeMediaBox box;
    private readonly List<Overlay> items = new();
    private readonly Native.DrawOverlayCallback drawCallback;
    private EventHandler<Painter>? draw;
    internal Overlays(LoupeMediaBox box)
    {
        this.box = box;
        drawCallback = OnDraw;
    }
    public Overlay Add()
    {
        var o = new Overlay(Native.lmb_overlays_add(box.H));
        items.Add(o);
        return o;
    }
    public bool Remove(Overlay overlay)
    {
        if (!items.Remove(overlay))
            return false;
        bool ok = Native.lmb_overlays_remove(box.H, overlay.H) != 0;
        overlay.Invalidate();
        return ok;
    }
    public void Clear()
    {
        Native.lmb_overlays_clear(box.H);
        foreach (Overlay o in items)
            o.Invalidate();
        items.Clear();
    }
    public int Count => Native.lmb_overlays_count(box.H);
    public Overlay this[int index] => items[index];

    /// <summary>Every frame after the overlays (widget device pixels; Zoom.ImageToWidget maps image points).</summary>
    public event EventHandler<Painter>? Draw
    {
        add
        {
            if (draw == null)
                Native.lmb_box_set_draw_overlay_callback(box.H, Marshal.GetFunctionPointerForDelegate(drawCallback), IntPtr.Zero);
            draw += value;
        }
        remove
        {
            draw -= value;
            if (draw == null)
                Native.lmb_box_set_draw_overlay_callback(box.H, IntPtr.Zero, IntPtr.Zero);
        }
    }
    private void OnDraw(IntPtr user, IntPtr painter, int width, int height)
    {
        try
        {
            draw?.Invoke(box, new Painter(painter, owned: false));
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"LoupeMediaBox overlay draw handler: {ex}");
        }
    }
}

/// <summary>One item of box.Overlays. Widths, dash lengths and text sizes are logical pixels.</summary>
public sealed unsafe class Overlay
{
    private IntPtr handle;
    internal Overlay(IntPtr handle) => this.handle = handle;
    internal IntPtr H => handle != IntPtr.Zero ? handle : throw new InvalidOperationException("the overlay was removed");
    internal void Invalidate() => handle = IntPtr.Zero;
    private int I(int p) => Native.lmb_overlay_get_int(H, p);
    private void I(int p, int v) => Native.lmb_overlay_set_int(H, p, v);
    private double D(int p) => Native.lmb_overlay_get_double(H, p);
    private void D(int p, double v) => Native.lmb_overlay_set_double(H, p, v);
    private Color C(int p) => Color.FromArgb(Native.lmb_overlay_get_color(H, p));
    private void C(int p, Color v) => Native.lmb_overlay_set_color(H, p, v.ToArgb());
    public bool Visible { get => I(Native.LMB_OVERLAY_VISIBLE) != 0; set => I(Native.LMB_OVERLAY_VISIBLE, value ? 1 : 0); }
    public int Z { get => I(Native.LMB_OVERLAY_Z); set => I(Native.LMB_OVERLAY_Z, value); }
    public OverlaySpace Space { get => (OverlaySpace)I(Native.LMB_OVERLAY_SPACE); set => I(Native.LMB_OVERLAY_SPACE, (int)value); }
    public bool Antialiased { get => I(Native.LMB_OVERLAY_ANTIALIASED) != 0; set => I(Native.LMB_OVERLAY_ANTIALIASED, value ? 1 : 0); }
    public OverlayAlign TextAlign { get => (OverlayAlign)I(Native.LMB_OVERLAY_TEXT_ALIGN); set => I(Native.LMB_OVERLAY_TEXT_ALIGN, (int)value); }
    public bool KeepInView { get => I(Native.LMB_OVERLAY_KEEP_IN_VIEW) != 0; set => I(Native.LMB_OVERLAY_KEEP_IN_VIEW, value ? 1 : 0); }
    public double Opacity { get => D(Native.LMB_OVERLAY_OPACITY); set => D(Native.LMB_OVERLAY_OPACITY, value); }
    public double StrokeWidth { get => D(Native.LMB_OVERLAY_STROKE_WIDTH); set => D(Native.LMB_OVERLAY_STROKE_WIDTH, value); }
    public double DashLength { get => D(Native.LMB_OVERLAY_DASH_LENGTH); set => D(Native.LMB_OVERLAY_DASH_LENGTH, value); }
    public double DashOffset { get => D(Native.LMB_OVERLAY_DASH_OFFSET); set => D(Native.LMB_OVERLAY_DASH_OFFSET, value); }
    /// <summary>Per second: moving dashes ("marching ants").</summary>
    public double DashSpeed { get => D(Native.LMB_OVERLAY_DASH_SPEED); set => D(Native.LMB_OVERLAY_DASH_SPEED, value); }
    /// <summary>Seconds shown, then as long hidden (a text caret: 0.53); 0: steady.</summary>
    public double BlinkInterval { get => D(Native.LMB_OVERLAY_BLINK_INTERVAL); set => D(Native.LMB_OVERLAY_BLINK_INTERVAL, value); }
    public double TextOffsetX { get => D(Native.LMB_OVERLAY_TEXT_OFFSET_X); set => D(Native.LMB_OVERLAY_TEXT_OFFSET_X, value); }
    public double TextOffsetY { get => D(Native.LMB_OVERLAY_TEXT_OFFSET_Y); set => D(Native.LMB_OVERLAY_TEXT_OFFSET_Y, value); }
    public double TextPadding { get => D(Native.LMB_OVERLAY_TEXT_PADDING); set => D(Native.LMB_OVERLAY_TEXT_PADDING, value); }
    /// <summary>Paths: the line; texts: the text.</summary>
    public Color StrokeColor { get => C(Native.LMB_OVERLAY_STROKE_COLOR); set => C(Native.LMB_OVERLAY_STROKE_COLOR, value); }
    /// <summary>Paths: the inside; texts: the chip behind them.</summary>
    public Color FillColor { get => C(Native.LMB_OVERLAY_FILL_COLOR); set => C(Native.LMB_OVERLAY_FILL_COLOR, value); }
    public Color GapColor { get => C(Native.LMB_OVERLAY_GAP_COLOR); set => C(Native.LMB_OVERLAY_GAP_COLOR, value); }

    public void SetPath(VectorPath path)
    {
        double[] flat = path.Flat();
        fixed (double* p = flat)
            Native.lmb_overlay_set_path(H, p, flat.Length);
    }
    public void SetText(string text, PointF anchor, double size = 12) => Native.lmb_overlay_set_text(H, text, anchor.X, anchor.Y, size);
    public void SetImage(Image image, RectF where)
    {
        fixed (byte* p = image.Data)
            Native.lmb_overlay_set_image(H, p, image.Width, image.Height, image.Stride, where.X, where.Y, where.Width, where.Height);
    }
    public void Clear() => Native.lmb_overlay_clear(H);
    /// <summary>A blinking overlay shown at once, from now on (new content does that too).</summary>
    public void RestartBlink() => Native.lmb_overlay_restart_blink(H);
}

/// <summary>Anti-aliased drawing onto a BGRA frame (lmb/painter.h): Overlays.Draw hands one out.</summary>
public sealed unsafe class Painter : IDisposable
{
    private IntPtr handle;
    private readonly bool owned;
    internal Painter(IntPtr handle, bool owned) => (this.handle, this.owned) = (handle, owned);
    /// <summary>A painter on your own premultiplied BGRA buffer (keep it pinned while drawing).</summary>
    public Painter(IntPtr data, int width, int height, int stride, double alpha = 1, double originX = 0, double originY = 0)
        : this(Native.lmb_painter_create((byte*)data, width, height, stride, alpha, originX, originY), true) { }
    private IntPtr H => handle != IntPtr.Zero ? handle : throw new ObjectDisposedException(nameof(Painter));
    public void Fill(VectorPath path, Color c) { double[] f = path.Flat(); fixed (double* p = f) Native.lmb_painter_fill_path(H, p, f.Length, c.ToArgb()); }
    public void FillGradient(VectorPath path, Color top, Color bottom, double y0, double y1)
    { double[] f = path.Flat(); fixed (double* p = f) Native.lmb_painter_fill_gradient_path(H, p, f.Length, top.ToArgb(), bottom.ToArgb(), y0, y1); }
    public void Stroke(VectorPath path, double width, Color c, bool roundCaps = true)
    { double[] f = path.Flat(); fixed (double* p = f) Native.lmb_painter_stroke_path(H, p, f.Length, width, c.ToArgb(), roundCaps ? 1 : 0); }
    public void FillRoundedRect(double x, double y, double w, double h, double radius, Color c) => Native.lmb_painter_fill_rounded_rect(H, x, y, w, h, radius, c.ToArgb());
    public double Text(string text, double x, double baseline, double size, Color c) => Native.lmb_painter_text(H, text, x, baseline, size, c.ToArgb());
    public static double TextWidth(string text, double size) => Native.lmb_painter_text_width(text, size);
    public void StrokeText(string text, double x, double baseline, double size, double width, Color c) => Native.lmb_painter_stroke_text(H, text, x, baseline, size, width, c.ToArgb());
    public void Dispose()
    {
        if (owned && handle != IntPtr.Zero)
            Native.lmb_painter_destroy(handle);
        handle = IntPtr.Zero;
    }
}

/// <summary>box.Hotkeys: bindable actions.</summary>
public sealed unsafe class Hotkeys
{
    private readonly LoupeMediaBox box;
    internal Hotkeys(LoupeMediaBox box) => this.box = box;
    public bool Enabled { get => Native.lmb_hotkeys_get_int(box.H, Native.LMB_HOTKEYS_ENABLED) != 0; set => Native.lmb_hotkeys_set_int(box.H, Native.LMB_HOTKEYS_ENABLED, value ? 1 : 0); }
    public bool WindowWide { get => Native.lmb_hotkeys_get_int(box.H, Native.LMB_HOTKEYS_WINDOW_WIDE) != 0; set => Native.lmb_hotkeys_set_int(box.H, Native.LMB_HOTKEYS_WINDOW_WIDE, value ? 1 : 0); }
    public double PanStep { get => Native.lmb_hotkeys_get_double(box.H, Native.LMB_HOTKEYS_PAN_STEP); set => Native.lmb_hotkeys_set_double(box.H, Native.LMB_HOTKEYS_PAN_STEP, value); }
    public double SeekStep { get => Native.lmb_hotkeys_get_double(box.H, Native.LMB_HOTKEYS_SEEK_STEP); set => Native.lmb_hotkeys_set_double(box.H, Native.LMB_HOTKEYS_SEEK_STEP, value); }
    public double VolumeStep { get => Native.lmb_hotkeys_get_double(box.H, Native.LMB_HOTKEYS_VOLUME_STEP); set => Native.lmb_hotkeys_set_double(box.H, Native.LMB_HOTKEYS_VOLUME_STEP, value); }
    /// <summary>The key combinations bound to an action.</summary>
    public IReadOnlyList<KeyCombo> this[HotkeyAction action]
    {
        get
        {
            int n = Native.lmb_hotkeys_get(box.H, (int)action, null, null, 0);
            var keys = new int[Math.Max(0, n)];
            var mods = new int[keys.Length];
            fixed (int* k = keys)
            fixed (int* m = mods)
                Native.lmb_hotkeys_get(box.H, (int)action, k, m, keys.Length);
            var list = new List<KeyCombo>();
            for (int i = 0; i < keys.Length; ++i)
                list.Add(new KeyCombo((Key)keys[i], (Modifiers)mods[i]));
            return list;
        }
        set
        {
            var keys = new int[value.Count];
            var mods = new int[value.Count];
            for (int i = 0; i < keys.Length; ++i)
                (keys[i], mods[i]) = ((int)value[i].Key, (int)value[i].Modifiers);
            fixed (int* k = keys)
            fixed (int* m = mods)
                Native.lmb_hotkeys_set(box.H, (int)action, k, m, keys.Length);
        }
    }
    /// <summary>The action a combination triggers, null if none.</summary>
    public HotkeyAction? ActionFor(Key key, Modifiers m = Modifiers.None)
    {
        int a = Native.lmb_hotkeys_action_for(box.H, (int)key, (int)m);
        return a < 0 ? null : (HotkeyAction)a;
    }
    public void ResetToDefaults() => Native.lmb_hotkeys_reset(box.H);
    public void Clear() => Native.lmb_hotkeys_clear(box.H);
    public bool Trigger(HotkeyAction action) => Native.lmb_hotkeys_trigger(box.H, (int)action) != 0;
    public int ConflictCount => Native.lmb_hotkeys_conflict_count(box.H);
}

/// <summary>box.Docks: host tool areas at the edges.</summary>
public sealed unsafe class Docks
{
    private readonly LoupeMediaBox box;
    internal Docks(LoupeMediaBox box)
    {
        this.box = box;
        Left = new Dock(box, DockSide.Left);
        Top = new Dock(box, DockSide.Top);
        Right = new Dock(box, DockSide.Right);
        Bottom = new Dock(box, DockSide.Bottom);
    }
    public Dock Left { get; }
    public Dock Top { get; }
    public Dock Right { get; }
    public Dock Bottom { get; }
    public Dock this[DockSide side] => side switch { DockSide.Left => Left, DockSide.Top => Top, DockSide.Right => Right, _ => Bottom };
    public void HideAll() => Native.lmb_docks_hide_all(box.H);
    public bool AllHidden { get => Native.lmb_docks_get_all_hidden(box.H) != 0; set => Native.lmb_docks_set_all_hidden(box.H, value ? 1 : 0); }
    public void ToggleAll() => Native.lmb_docks_toggle_all(box.H);
    /// <summary>The viewport minus the pinned areas.</summary>
    public RectF FreeArea { get { double x, y, w, h; Native.lmb_docks_free_area(box.H, &x, &y, &w, &h); return new RectF(x, y, w, h); } }
}

public sealed unsafe class Dock
{
    private readonly LoupeMediaBox box;
    internal Dock(LoupeMediaBox box, DockSide side) => (this.box, Side) = (box, side);
    public DockSide Side { get; }
    private int I(int p) => Native.lmb_dock_get_int(box.H, (int)Side, p);
    private void I(int p, int v) => Native.lmb_dock_set_int(box.H, (int)Side, p, v);
    private double D(int p) => Native.lmb_dock_get_double(box.H, (int)Side, p);
    private void D(int p, double v) => Native.lmb_dock_set_double(box.H, (int)Side, p, v);
    public bool Enabled { get => I(Native.LMB_DOCK_ENABLED) != 0; set => I(Native.LMB_DOCK_ENABLED, value ? 1 : 0); }
    public DockMode Mode { get => (DockMode)I(Native.LMB_DOCK_MODE); set => I(Native.LMB_DOCK_MODE, (int)value); }
    public DockRole Role { get => (DockRole)I(Native.LMB_DOCK_ROLE); set => I(Native.LMB_DOCK_ROLE, (int)value); }
    public double Size { get => D(Native.LMB_DOCK_SIZE); set => D(Native.LMB_DOCK_SIZE, value); }
    public double RevealZone { get => D(Native.LMB_DOCK_REVEAL_ZONE); set => D(Native.LMB_DOCK_REVEAL_ZONE, value); }
    public double HideDelay { get => D(Native.LMB_DOCK_HIDE_DELAY); set => D(Native.LMB_DOCK_HIDE_DELAY, value); }
    public double SlideTime { get => D(Native.LMB_DOCK_SLIDE_TIME); set => D(Native.LMB_DOCK_SLIDE_TIME, value); }
    public double Progress => D(Native.LMB_DOCK_PROGRESS);
    public bool IsShown => I(Native.LMB_DOCK_SHOWN) != 0;
    public RectF Geometry { get { double x, y, w, h; Native.lmb_dock_geometry(box.H, (int)Side, &x, &y, &w, &h); return new RectF(x, y, w, h); } }
    public void Show() => Native.lmb_dock_show(box.H, (int)Side);
    public void Hide() => Native.lmb_dock_hide(box.H, (int)Side);
    public void Toggle() => Native.lmb_dock_toggle(box.H, (int)Side);
    /// <summary>Adapters: the pointer / keyboard focus is in the area's native content.</summary>
    public void SetHover(bool inside) => Native.lmb_box_dock_hover(box.H, (int)Side, inside ? 1 : 0);
    public void SetFocus(bool inside) => Native.lmb_box_dock_focus(box.H, (int)Side, inside ? 1 : 0);
}

/// <summary>box.Minimap: an overview in a corner.</summary>
public sealed class Minimap
{
    private readonly LoupeMediaBox box;
    internal Minimap(LoupeMediaBox box) => this.box = box;
    private int I(int p) => Native.lmb_minimap_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_minimap_set_int(box.H, p, v);
    public bool Visible { get => I(Native.LMB_MINIMAP_VISIBLE) != 0; set => I(Native.LMB_MINIMAP_VISIBLE, value ? 1 : 0); }
    public MinimapCorner Corner { get => (MinimapCorner)I(Native.LMB_MINIMAP_CORNER); set => I(Native.LMB_MINIMAP_CORNER, (int)value); }
    public bool ClickToJump { get => I(Native.LMB_MINIMAP_CLICK_TO_JUMP) != 0; set => I(Native.LMB_MINIMAP_CLICK_TO_JUMP, value ? 1 : 0); }
    public bool ZoomSlider { get => I(Native.LMB_MINIMAP_ZOOM_SLIDER) != 0; set => I(Native.LMB_MINIMAP_ZOOM_SLIDER, value ? 1 : 0); }
    public bool AutoHide { get => I(Native.LMB_MINIMAP_AUTO_HIDE) != 0; set => I(Native.LMB_MINIMAP_AUTO_HIDE, value ? 1 : 0); }
    public bool IsShown => I(Native.LMB_MINIMAP_SHOWN) != 0;
    public double Size { get => Native.lmb_minimap_get_double(box.H, Native.LMB_MINIMAP_SIZE); set => Native.lmb_minimap_set_double(box.H, Native.LMB_MINIMAP_SIZE, value); }
    public double Opacity { get => Native.lmb_minimap_get_double(box.H, Native.LMB_MINIMAP_OPACITY); set => Native.lmb_minimap_set_double(box.H, Native.LMB_MINIMAP_OPACITY, value); }
}

/// <summary>box.Sync: what follows the synced boxes.</summary>
public sealed class Sync
{
    private readonly LoupeMediaBox box;
    internal Sync(LoupeMediaBox box) => this.box = box;
    private int I(int p) => Native.lmb_sync_get_int(box.H, p);
    private void I(int p, int v) => Native.lmb_sync_set_int(box.H, p, v);
    public bool Zoom { get => I(Native.LMB_SYNC_ZOOM) != 0; set => I(Native.LMB_SYNC_ZOOM, value ? 1 : 0); }
    public bool Pan { get => I(Native.LMB_SYNC_PAN) != 0; set => I(Native.LMB_SYNC_PAN, value ? 1 : 0); }
    public bool Markers { get => I(Native.LMB_SYNC_MARKERS) != 0; set => I(Native.LMB_SYNC_MARKERS, value ? 1 : 0); }
    public SyncMode Mode { get => (SyncMode)I(Native.LMB_SYNC_MODE); set => I(Native.LMB_SYNC_MODE, (int)value); }
    /// <summary>Zoom, pan and markers follow the other box (both join one group).</summary>
    public void With(LoupeMediaBox other) => Native.lmb_box_sync_with(box.H, other.H);
    public void Unsync() => Native.lmb_box_unsync(box.H);
    public int SyncedCount => Native.lmb_box_synced_count(box.H);
}
