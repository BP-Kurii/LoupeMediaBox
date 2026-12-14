// LoupeMediaBoxControl for Avalonia (Windows and Linux): a Panel that shows the core's
// frames and forwards input to it.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Presenters;
using Avalonia.Input;
using Avalonia.Input.TextInput;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using AKey = Avalonia.Input.Key;
using APointerEventArgs = Avalonia.Input.PointerEventArgs;
using LmbKey = Lmb.Key;

namespace Lmb.Avalonia;

/// <summary>The LoupeMediaBox as an Avalonia control: Windows and Linux. The core runs
/// in device pixels (Bounds x RenderScaling). Dock contents are children of this panel.</summary>
public partial class LoupeMediaBoxControl : Panel, IDisposable
{
    static LoupeMediaBoxControl()
    {
        RegisterDesignerProperties();
        RegisterContentProperties();
    }
    static partial void RegisterDesignerProperties(); // DesignerProperties.g.cs
    private static global::Avalonia.Media.Color FromLmb(Lmb.Color c) => global::Avalonia.Media.Color.FromArgb(c.A, c.R, c.G, c.B);
    private static Lmb.Color ToLmb(global::Avalonia.Media.Color c) => new(c.R, c.G, c.B, c.A);

    // two-way binding: a value the box changed itself goes into the property without
    // replacing a binding (SetCurrentValue) and without being written back to the box
    private bool syncingFromBox;
    private readonly PropertyRefresh bindingRefresh;
    private void SyncFromBox<T>(StyledProperty<T> property, T value)
    {
        if (!Equals(GetValue(property), value))
            SetCurrentValue(property, value);
    }

    private WriteableBitmap? bitmap;
    private readonly DispatcherTimer tickTimer;
    private bool renderQueued;
    private double scale = 1.0;
    private readonly Control?[] dockContent = new Control?[4];
    private readonly FrameSurface surface;

    // the frame is drawn by this child (Panel.Render is sealed); docks come above it
    private sealed class FrameSurface : Control
    {
        private readonly LoupeMediaBoxControl owner;
        public FrameSurface(LoupeMediaBoxControl owner) => this.owner = owner;
        public override void Render(DrawingContext ctx) => owner.RenderFrame(ctx);
    }

    public LoupeMediaBox Box { get; } = new();
    public Zoom Zoom => Box.Zoom;
    public Layers Layers => Box.Layers;
    public ControlPanel ControlPanel => Box.ControlPanel;
    public Markers Markers => Box.Markers;
    public Document Document => Box.Document;
    public Editing Editing => Box.Editing;
    public Overlays Overlays => Box.Overlays;
    public Hotkeys Hotkeys => Box.Hotkeys;
    public Docks Docks => Box.Docks;
    public Minimap Minimap => Box.Minimap;

    public LoupeMediaBoxControl()
    {
        Focusable = true;
        ClipToBounds = true;
        Background = Brushes.Transparent; // (hit testing over the whole area)
        surface = new FrameSurface(this) { IsHitTestVisible = false };
        Children.Add(surface);
        InitContent();
        PointerMoved += (_, e) =>
        {
            var (x, y) = Core(e);
            Box.ProcessMouseMove(x, y, ToModifiers(e.KeyModifiers));
        };
        PointerExited += (_, _) => Box.ProcessMouseLeave();
        tickTimer = new DispatcherTimer(DispatcherPriority.Render) { Interval = TimeSpan.FromMilliseconds(10) };
        tickTimer.Tick += (_, _) =>
        {
            Box.Tick();
            if (!Box.NeedsTick)
                tickTimer.Stop();
        };
        Box.UpdateRequest += (_, _) => QueueRender();
        Box.TickRequest += (_, _) =>
        {
            if (!tickTimer.IsEnabled)
                tickTimer.Start();
        };
        Box.CursorChange += (_, e) => Cursor = ToCursor(e.Value);
        Box.FullscreenChange += (_, e) => ApplyFullscreen(e.Value);
        Box.FullscreenMenuRequest += (_, _) => ToggleFullscreenMenu();
        Box.DockGeometryChange += (_, _) => InvalidateArrange();
        Box.DockVisibilityChange += (_, _) => InvalidateArrange();
        bindingRefresh = new PropertyRefresh(Box, a => { Dispatcher.UIThread.Post(a, DispatcherPriority.Background); return true; },
                                RefreshDesignerProperties);
        imeClient = new ImeClient(this);
        // the input method only while the host's text tool types (Editing.TextInput), its windows at the caret
        AddHandler(TextInputMethodClientRequestedEvent, (_, e) => { if (Box.Editing.TextInput) e.Client = imeClient; });
    }

    private readonly ImeClient imeClient;

    /// <summary>The input method's view of the box: no preedit (the composed text comes as TextInput),
    /// the caret from Box.Editing.SetTextCursor.</summary>
    private sealed class ImeClient : TextInputMethodClient
    {
        private readonly LoupeMediaBoxControl owner;
        private Rect last;
        public ImeClient(LoupeMediaBoxControl owner) => this.owner = owner;
        public override Visual TextViewVisual => owner;
        public override bool SupportsPreedit => false;
        public override bool SupportsSurroundingText => false;
        public override string SurroundingText => "";
        public override TextSelection Selection { get => new(0, 0); set { } }
        public override Rect CursorRectangle
        {
            get
            {
                if (owner.Box.Editing.TextCursorInWidget is not RectF c)
                    return default;
                double s = owner.scale;
                return new Rect(c.X / s, c.Y / s, c.Width / s, c.Height / s);
            }
        }
        // after a frame: the caret moved (typed, the view changed)
        public void Update()
        {
            Rect r = CursorRectangle;
            if (r == last)
                return;
            last = r;
            RaiseCursorRectangleChanged();
        }
    }

    public void Dispose()
    {
        tickTimer.Stop();
        bindingRefresh.Stop();
        Box.Dispose();
        bitmap?.Dispose();
        GC.SuppressFinalize(this);
    }

    // ---- size, scaling, painting -------------------------------------------------------
    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        SyncViewport();
    }

    protected override void OnSizeChanged(SizeChangedEventArgs e)
    {
        base.OnSizeChanged(e);
        SyncViewport();
    }

    /// <summary>The device pixel ratio and viewport size to the core (also called by the tests).</summary>
    public void SyncViewport()
    {
        scale = TopLevel.GetTopLevel(this)?.RenderScaling ?? 1.0;
        Box.SetDevicePixelRatio(scale);
        Box.SetViewportSize((int)Math.Round(Bounds.Width * scale), (int)Math.Round(Bounds.Height * scale));
        QueueRender();
    }

    private void QueueRender()
    {
        if (renderQueued)
            return;
        renderQueued = true;
        Dispatcher.UIThread.Post(() =>
        {
            renderQueued = false;
            surface.InvalidateVisual();
        }, DispatcherPriority.Render);
    }

    /// <summary>The view as the next frame shows it (premultiplied BGRA, device pixels).</summary>
    public Image? RenderFrame() => Box.RenderToImage();

    private void RenderFrame(DrawingContext ctx)
    {
        SizeI v = Box.ViewportSize;
        if (v.IsEmpty)
            return;
        if (bitmap == null || bitmap.PixelSize.Width != v.Width || bitmap.PixelSize.Height != v.Height)
        {
            bitmap?.Dispose();
            bitmap = new WriteableBitmap(new PixelSize(v.Width, v.Height), new Vector(96 * scale, 96 * scale), PixelFormat.Bgra8888,
                                         AlphaFormat.Premul); // = our pixel format
        }
        using (ILockedFramebuffer fb = bitmap.Lock())
            Box.Render(fb.Address, v.Width, v.Height, fb.RowBytes);
        ctx.DrawImage(bitmap, new Rect(0, 0, Bounds.Width, Bounds.Height));
        DrawMessages(ctx);
        if (IsFocused && Box.Editing.TextInput)
            imeClient.Update();
    }

    // the core's messages, dark rounded boxes in the middle, stacked
    private void DrawMessages(DrawingContext ctx)
    {
        IReadOnlyList<StatusMessage> messages = Box.Messages;
        if (messages.Count == 0)
            return;
        var texts = messages.Select(m => new FormattedText(m.Text, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight,
            Typeface.Default, 13, Brushes.White) { MaxTextWidth = Math.Max(50, Bounds.Width - 40) }).ToList();
        const double pad = 10, gap = 8;
        double total = texts.Sum(t => t.Height + 2 * pad) + gap * (texts.Count - 1);
        double y = (Bounds.Height - total) / 2;
        var back = new SolidColorBrush(global::Avalonia.Media.Color.FromArgb(200, 30, 30, 30));
        foreach (FormattedText t in texts)
        {
            double w = t.WidthIncludingTrailingWhitespace + 2 * pad, h = t.Height + 2 * pad;
            double x = (Bounds.Width - w) / 2;
            ctx.DrawRectangle(back, null, new RoundedRect(new Rect(x, y, w, h), 6));
            ctx.DrawText(t, new Point(x + pad, y + pad));
            y += h + gap;
        }
    }

    private static Cursor ToCursor(CursorShape s) => new(s switch
    {
        CursorShape.OpenHand => StandardCursorType.Hand,
        CursorShape.ClosedHand => StandardCursorType.SizeAll,
        CursorShape.ZoomIn or CursorShape.Crosshair => StandardCursorType.Cross,
        CursorShape.Hidden => StandardCursorType.None,
        _ => StandardCursorType.Arrow,
    });

    // ---- mouse ---------------------------------------------------------------------------
    private (double, double) Core(APointerEventArgs e)
    {
        Point p = e.GetPosition(this);
        return (p.X * scale, p.Y * scale);
    }

    private static Modifiers ToModifiers(KeyModifiers k)
    {
        Modifiers m = Modifiers.None;
        if (k.HasFlag(KeyModifiers.Shift)) m |= Modifiers.Shift;
        if (k.HasFlag(KeyModifiers.Control)) m |= Modifiers.Ctrl;
        if (k.HasFlag(KeyModifiers.Alt)) m |= Modifiers.Alt;
        return m;
    }

    private static Lmb.MouseButton ToButton(PointerUpdateKind k) => k switch
    {
        PointerUpdateKind.LeftButtonPressed or PointerUpdateKind.LeftButtonReleased => Lmb.MouseButton.Left,
        PointerUpdateKind.RightButtonPressed or PointerUpdateKind.RightButtonReleased => Lmb.MouseButton.Right,
        PointerUpdateKind.MiddleButtonPressed or PointerUpdateKind.MiddleButtonReleased => Lmb.MouseButton.Middle,
        PointerUpdateKind.XButton1Pressed or PointerUpdateKind.XButton1Released => Lmb.MouseButton.X1,
        PointerUpdateKind.XButton2Pressed or PointerUpdateKind.XButton2Released => Lmb.MouseButton.X2,
        _ => Lmb.MouseButton.None,
    };

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        Focus(NavigationMethod.Pointer);
        e.Pointer.Capture(this);
        var (x, y) = Core(e);
        Lmb.MouseButton b = ToButton(e.GetCurrentPoint(this).Properties.PointerUpdateKind);
        bool used = e.ClickCount == 2 ? Box.ProcessMouseDoubleClick(x, y, b, ToModifiers(e.KeyModifiers))
                                      : Box.ProcessMousePress(x, y, b, ToModifiers(e.KeyModifiers));
        if (used)
            e.Handled = true; // (a used right click: no context menu)
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        var (x, y) = Core(e);
        if (Box.ProcessMouseRelease(x, y, ToButton(e.GetCurrentPoint(this).Properties.PointerUpdateKind), ToModifiers(e.KeyModifiers)))
            e.Handled = true;
        e.Pointer.Capture(null);
    }

    protected override void OnPointerWheelChanged(PointerWheelEventArgs e)
    {
        base.OnPointerWheelChanged(e);
        var (x, y) = Core(e);
        if (Box.ProcessWheel(x, y, e.Delta.Y, ToModifiers(e.KeyModifiers)))
            e.Handled = true;
    }

    // ---- keyboard and focus ------------------------------------------------------------------
    internal static LmbKey ToKey(AKey k)
    {
        if (k >= AKey.A && k <= AKey.Z)
            return (LmbKey)('A' + (k - AKey.A));
        if (k >= AKey.D0 && k <= AKey.D9)
            return (LmbKey)('0' + (k - AKey.D0));
        if (k >= AKey.NumPad0 && k <= AKey.NumPad9)
            return (LmbKey)('0' + (k - AKey.NumPad0));
        if (k >= AKey.F1 && k <= AKey.F12)
            return LmbKey.F1 + (k - AKey.F1);
        return k switch
        {
            AKey.Space => LmbKey.Space,
            AKey.Add or AKey.OemPlus => LmbKey.Plus,
            AKey.Subtract or AKey.OemMinus => LmbKey.Minus,
            AKey.OemComma => LmbKey.Comma,
            AKey.Decimal or AKey.OemPeriod => LmbKey.Period,
            AKey.Escape => LmbKey.Escape,
            AKey.Tab => LmbKey.Tab,
            AKey.Back => LmbKey.Backspace,
            AKey.Enter => LmbKey.Enter,
            AKey.Insert => LmbKey.Insert,
            AKey.Delete => LmbKey.Delete,
            AKey.Pause => LmbKey.Pause,
            AKey.Home => LmbKey.Home,
            AKey.End => LmbKey.End,
            AKey.Left => LmbKey.Left,
            AKey.Up => LmbKey.Up,
            AKey.Right => LmbKey.Right,
            AKey.Down => LmbKey.Down,
            AKey.PageUp => LmbKey.PageUp,
            AKey.PageDown => LmbKey.PageDown,
            AKey.LeftAlt => LmbKey.Alt, // (the right one is AltGr on many layouts)
            AKey.MediaPlayPause => LmbKey.MediaPlayPause,
            AKey.MediaStop => LmbKey.MediaStop,
            AKey.MediaNextTrack => LmbKey.MediaNext,
            AKey.MediaPreviousTrack => LmbKey.MediaPrevious,
            AKey.VolumeUp => LmbKey.VolumeUp,
            AKey.VolumeDown => LmbKey.VolumeDown,
            AKey.VolumeMute => LmbKey.VolumeMute,
            _ => LmbKey.Unknown,
        };
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        LmbKey k = ToKey(e.Key);
        if (k != LmbKey.Unknown && Box.ProcessKeyPress(k, ToModifiers(e.KeyModifiers)))
            e.Handled = true; // (Tab returning false: Avalonia moves the focus on)
        base.OnKeyDown(e);
    }

    // Editing.TextInput: typed characters (input method included)
    protected override void OnTextInput(TextInputEventArgs e)
    {
        if (!string.IsNullOrEmpty(e.Text) && Box.ProcessTextInput(e.Text))
            e.Handled = true;
        base.OnTextInput(e);
    }

    protected override void OnKeyUp(KeyEventArgs e)
    {
        LmbKey k = ToKey(e.Key);
        if (k != LmbKey.Unknown && Box.ProcessKeyRelease(k, ToModifiers(e.KeyModifiers)))
            e.Handled = true;
        base.OnKeyUp(e);
    }

    protected override void OnGotFocus(GotFocusEventArgs e)
    {
        base.OnGotFocus(e);
        if (e.Source != this)
            return;
        FocusReason reason = e.NavigationMethod switch
        {
            NavigationMethod.Tab => e.KeyModifiers.HasFlag(KeyModifiers.Shift) ? FocusReason.Backtab : FocusReason.Tab,
            NavigationMethod.Pointer => FocusReason.Mouse,
            _ => FocusReason.Other,
        };
        Box.ProcessFocusIn(reason);
    }

    protected override void OnLostFocus(global::Avalonia.Interactivity.RoutedEventArgs e)
    {
        base.OnLostFocus(e);
        if (e.Source == this)
            Box.ProcessFocusOut();
    }

    // ---- dock areas: controls at the edges -------------------------------------------
    public void SetDockWidget(DockSide side, Control? content)
    {
        int i = (int)side;
        if (dockContent[i] == content)
            return;
        if (dockContent[i] is Control old)
        {
            old.PointerEntered -= DockHover;
            old.PointerExited -= DockHover;
            old.GotFocus -= DockFocus;
            old.LostFocus -= DockFocus;
            Children.Remove(old);
        }
        dockContent[i] = content;
        if (content != null)
        {
            Children.Add(content);
            content.PointerEntered += DockHover;
            content.PointerExited += DockHover;
            content.GotFocus += DockFocus;
            content.LostFocus += DockFocus;
        }
        Box.Docks[side].Enabled = content != null;
        InvalidateArrange();
    }

    public Control? DockWidget(DockSide side) => dockContent[(int)side];

    public void SetCustomControlPanel(Control? panel)
    {
        Box.Docks.Bottom.Role = DockRole.ControlPanel;
        if (panel != null && !double.IsNaN(panel.Height))
            Box.Docks.Bottom.Size = panel.Height;
        SetDockWidget(DockSide.Bottom, panel);
    }

    private int SideOf(object? sender) => Array.IndexOf(dockContent, sender as Control);
    private void DockHover(object? sender, APointerEventArgs e)
    {
        int i = SideOf(sender);
        if (i >= 0)
            Box.Docks[(DockSide)i].SetHover(((Control)sender!).IsPointerOver);
    }
    private void DockFocus(object? sender, global::Avalonia.Interactivity.RoutedEventArgs e)
    {
        int i = SideOf(sender);
        if (i >= 0)
            Box.Docks[(DockSide)i].SetFocus(((Control)sender!).IsKeyboardFocusWithin);
    }

    protected override Size MeasureOverride(Size available)
    {
        foreach (Control c in Children)
            c.Measure(available);
        surface.Measure(available);
        return new Size(double.IsInfinity(available.Width) ? 0 : available.Width, double.IsInfinity(available.Height) ? 0 : available.Height);
    }

    protected override Size ArrangeOverride(Size final)
    {
        surface.Arrange(new Rect(final));
        for (int i = 0; i < 4; ++i)
        {
            if (dockContent[i] is not Control c)
                continue;
            RectF g = Box.Docks[(DockSide)i].Geometry; // device pixels; empty: hidden
            c.IsVisible = !g.IsEmpty;
            c.Arrange(g.IsEmpty ? new Rect() : new Rect(g.X / scale, g.Y / scale, g.Width / scale, g.Height / scale));
        }
        return final;
    }

    // ---- fullscreen: the control moves into a fullscreen window and back -------------------------
    private Window? fsWindow;
    private DockPanel? fsRoot;
    private Control? fsParent;
    private int fsIndex = -1;
    private Window? fsHost;
    private Menu? fsMenu;
    private Panel? fsMenuParent;
    private int fsMenuIndex = -1;

    /// <summary>The window showing the box while fullscreen (tests), else null.</summary>
    public Window? FullscreenWindow => fsWindow;

    private void ApplyFullscreen(bool on)
    {
        if (on && fsWindow == null)
        {
            fsHost = TopLevel.GetTopLevel(this) as Window;
            fsParent = Parent as Control;
            switch (fsParent)
            {
                case Panel p: fsIndex = p.Children.IndexOf(this); p.Children.Remove(this); break;
                case Decorator d: d.Child = null; break;
                case ContentControl cc: cc.Content = null; break;
                case ContentPresenter cp: cp.Content = null; break;
                default: fsParent = null; break;
            }
            fsRoot = new DockPanel { LastChildFill = true, Background = Brushes.Black };
            fsRoot.Children.Add(this);
            fsWindow = new Window { SystemDecorations = SystemDecorations.None, Content = fsRoot, ShowInTaskbar = false, Topmost = true };
            Screens? screens = fsHost?.Screens;
            int i = Box.FullscreenScreen;
            if (screens != null && i >= 0 && i < screens.All.Count)
                fsWindow.Position = screens.All[i].Bounds.Position; // (the monitor; FullScreen fills it)
            else if (fsHost != null)
                fsWindow.Position = fsHost.Position;
            fsWindow.Closed += (_, _) => { if (Box.Fullscreen) Box.ExitFullscreen(); };
            fsWindow.WindowState = WindowState.FullScreen;
            if (fsHost != null)
                fsWindow.Show(fsHost);
            else
                fsWindow.Show();
            Focus();
        }
        else if (!on && fsWindow != null)
        {
            HideFullscreenMenu();
            Window w = fsWindow;
            fsWindow = null;
            fsRoot!.Children.Remove(this);
            switch (fsParent)
            {
                case Panel p: p.Children.Insert(Math.Clamp(fsIndex, 0, p.Children.Count), this); break;
                case Decorator d: d.Child = this; break;
                case ContentControl cc: cc.Content = this; break;
                case ContentPresenter cp: cp.Content = this; break;
            }
            w.Close();
            fsRoot = null;
            Focus();
        }
    }

    /// <summary>The host's menu over the fullscreen box (tests), else null.</summary>
    public Menu? FullscreenMenu => fsMenu;

    // Alt tapped in fullscreen: the host window's Menu moves over the box (and back)
    private void ToggleFullscreenMenu()
    {
        if (fsMenu != null)
        {
            HideFullscreenMenu();
            return;
        }
        if (fsWindow == null || fsHost == null || fsRoot == null)
            return;
        Menu? menu = fsHost.GetVisualDescendants().OfType<Menu>().FirstOrDefault()
                     ?? (fsHost.Content as Control)?.GetLogicalDescendantsOfType<Menu>().FirstOrDefault();
        if (menu?.Parent is not Panel parent)
            return;
        fsMenuParent = parent;
        fsMenuIndex = parent.Children.IndexOf(menu);
        parent.Children.Remove(menu);
        fsMenu = menu;
        DockPanel.SetDock(menu, global::Avalonia.Controls.Dock.Top);
        fsRoot.Children.Insert(0, menu);
        menu.AddHandler(MenuItem.ClickEvent, OnFullscreenMenuClick);
    }

    private void OnFullscreenMenuClick(object? sender, global::Avalonia.Interactivity.RoutedEventArgs e) => Dispatcher.UIThread.Post(HideFullscreenMenu);

    private void HideFullscreenMenu()
    {
        if (fsMenu == null)
            return;
        Menu menu = fsMenu;
        fsMenu = null;
        menu.RemoveHandler(MenuItem.ClickEvent, OnFullscreenMenuClick);
        fsRoot?.Children.Remove(menu);
        fsMenuParent?.Children.Insert(Math.Clamp(fsMenuIndex, 0, fsMenuParent.Children.Count), menu);
        Focus();
    }
}

internal static class LogicalExtensions
{
    public static IEnumerable<T> GetLogicalDescendantsOfType<T>(this Control root) where T : class
    {
        foreach (var child in global::Avalonia.LogicalTree.LogicalExtensions.GetLogicalDescendants(root))
            if (child is T t)
                yield return t;
    }
}
