// LoupeMediaBoxControl for WPF: a FrameworkElement that shows the core's frames in a
// WriteableBitmap and forwards input to it.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Globalization;
using System.Linq;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using WpfKey = System.Windows.Input.Key;

namespace Lmb.Wpf;

/// <summary>The LoupeMediaBox as a WPF element. The core runs in device pixels:
/// at 100 % one image pixel is one physical pixel. Owns its Box; Dispose (or unloading the
/// window) frees it. In the XAML designer it has no box (no native library there): it draws
/// a placeholder and keeps the designer properties.</summary>
[Description("Shows images, video and audio with zoom, pan, layers and a media player.")]
public partial class LoupeMediaBoxControl : FrameworkElement, IDisposable
{
    private WriteableBitmap? bitmap;
    private readonly DispatcherTimer tickTimer;
    private bool renderQueued;
    private bool rightClickUsed;
    private double scale = 1.0;
    private readonly VisualCollection docks;
    private readonly FrameworkElement?[] dockContent = new FrameworkElement?[4];

    private readonly LoupeMediaBox? box; // null in the designer

    /// <summary>The core. Not available in the XAML designer.</summary>
    [Browsable(false)]
    public LoupeMediaBox Box => box ?? throw new InvalidOperationException("LoupeMediaBox has no box in the designer");
    // the spec's sub-objects directly on the control
    [Browsable(false)] public Zoom Zoom => Box.Zoom;
    [Browsable(false)] public Layers Layers => Box.Layers;
    [Browsable(false)] public ControlPanel ControlPanel => Box.ControlPanel;
    [Browsable(false)] public Markers Markers => Box.Markers;
    [Browsable(false)] public Document Document => Box.Document;
    [Browsable(false)] public Editing Editing => Box.Editing;
    [Browsable(false)] public Overlays Overlays => Box.Overlays;
    [Browsable(false)] public Hotkeys Hotkeys => Box.Hotkeys;
    [Browsable(false)] public Docks Docks => Box.Docks;
    [Browsable(false)] public Minimap Minimap => Box.Minimap;

    // Visual Studio's XAML designer runs in its own processes (WpfSurface, XDesProc); the native
    // library must never be loaded there, even if the design-mode flag isn't set yet.
    private static readonly bool designerProcess =
        System.Diagnostics.Process.GetCurrentProcess().ProcessName is "WpfSurface" or "XDesProc" or "devenv";

    public LoupeMediaBoxControl()
    {
        Focusable = true;
        FocusVisualStyle = null;
        ClipToBounds = true;
        SnapsToDevicePixels = true;
        RenderOptions.SetBitmapScalingMode(this, BitmapScalingMode.NearestNeighbor);
        docks = new VisualCollection(this);
        tickTimer = new DispatcherTimer(DispatcherPriority.Render, Dispatcher) { Interval = TimeSpan.FromMilliseconds(10) };
        LayerDefinitions.Changed += (_, _) => ContentChanged();
        if (designerProcess || DesignerProperties.GetIsInDesignMode(new DependencyObject()))
            return; // (the designer: no box, a placeholder)
        box = new LoupeMediaBox();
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
        bindingRefresh = new PropertyRefresh(Box, a => { Dispatcher.BeginInvoke(DispatcherPriority.DataBind, a); return true; },
                                RefreshDesignerProperties);
        SizeChanged += (_, _) => SyncViewport();
        Loaded += (_, _) => SyncViewport();
    }

    public void Dispose()
    {
        tickTimer.Stop();
        bindingRefresh?.Stop();
        box?.Dispose();
        GC.SuppressFinalize(this);
    }

    // ---- size, DPI, painting -------------------------------------------------------
    private void SyncViewport()
    {
        if (box == null)
            return;
        scale = VisualTreeHelper.GetDpi(this).DpiScaleX;
        Box.SetDevicePixelRatio(scale);
        Box.SetViewportSize((int)Math.Round(ActualWidth * scale), (int)Math.Round(ActualHeight * scale));
        QueueRender();
    }

    protected override void OnDpiChanged(DpiScale oldDpi, DpiScale newDpi)
    {
        base.OnDpiChanged(oldDpi, newDpi);
        SyncViewport();
    }

    private void QueueRender()
    {
        if (renderQueued)
            return;
        renderQueued = true;
        Dispatcher.BeginInvoke(DispatcherPriority.Render, new Action(() =>
        {
            renderQueued = false;
            InvalidateVisual();
        }));
    }

    private readonly ImeWindows ime = new();

    // the IME's windows at the host's caret: the control's device pixels -> the window's client pixels
    private void PlaceIme()
    {
        if (!IsKeyboardFocused || Box.Editing.TextCursorInWidget is not RectF caret || PresentationSource.FromVisual(this) is not HwndSource source)
            return;
        Point origin = PointToScreen(new Point(0, 0)); // (device pixels)
        var p = new POINT { x = (int)Math.Round(origin.X), y = (int)Math.Round(origin.Y) };
        ScreenToClient(source.Handle, ref p);
        ime.Place(source.Handle, new RectF(caret.X + p.x, caret.Y + p.y, caret.Width, caret.Height));
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct POINT { public int x, y; }
    [DllImport("user32.dll")] private static extern bool ScreenToClient(IntPtr hwnd, ref POINT point);

    protected override void OnRender(DrawingContext dc)
    {
        if (box == null)
        {
            DrawPlaceholder(dc);
            return;
        }
        SizeI v = Box.ViewportSize;
        if (v.IsEmpty)
            return;
        if (bitmap == null || bitmap.PixelWidth != v.Width || bitmap.PixelHeight != v.Height)
            bitmap = new WriteableBitmap(v.Width, v.Height, 96 * scale, 96 * scale, PixelFormats.Pbgra32, null); // = our pixel format
        bitmap.Lock();
        try
        {
            Box.Render(bitmap.BackBuffer, v.Width, v.Height, bitmap.BackBufferStride);
            bitmap.AddDirtyRect(new Int32Rect(0, 0, v.Width, v.Height));
        }
        finally
        {
            bitmap.Unlock();
        }
        dc.DrawImage(bitmap, new Rect(0, 0, ActualWidth, ActualHeight));
        DrawMessages(dc);
        PlaceIme();
    }

    // in the designer: the background color and the name
    private void DrawPlaceholder(DrawingContext dc)
    {
        System.Windows.Media.Color c = BackgroundColor;
        dc.DrawRectangle(new SolidColorBrush(c), null, new Rect(0, 0, ActualWidth, ActualHeight));
        bool light = (c.R * 299 + c.G * 587 + c.B * 114) / 1000 > 128;
        Brush ink = light ? new SolidColorBrush(System.Windows.Media.Color.FromRgb(48, 48, 48)) : new SolidColorBrush(System.Windows.Media.Color.FromRgb(224, 224, 224));
        var pen = new Pen(ink, 1) { DashStyle = DashStyles.Dash };
        dc.DrawRectangle(null, pen, new Rect(0.5, 0.5, Math.Max(0, ActualWidth - 1), Math.Max(0, ActualHeight - 1)));
        string label = string.IsNullOrEmpty(Name) ? "LoupeMediaBox" : $"{Name} (LoupeMediaBox)";
        var text = new FormattedText(label, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, new Typeface("Segoe UI"), 13, ink, 1.0);
        dc.DrawText(text, new Point((ActualWidth - text.Width) / 2, (ActualHeight - text.Height) / 2));
        string summary = ContentSummary();
        if (summary.Length > 0)
        {
            var small = new FormattedText(summary, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, new Typeface("Segoe UI"), 11, ink, 1.0);
            dc.DrawText(small, new Point((ActualWidth - small.Width) / 2, (ActualHeight + text.Height) / 2 + 2));
        }
    }

    // a designer property changed (DesignerProperties.g.cs): to the box, or a new placeholder
    private void Apply(object value, Action<LoupeMediaBox, object> set)
    {
        if (syncingFromBox)
            return; // (the value came from the box)
        if (box != null)
            set(box, value);
        else
            InvalidateVisual();
    }
    // two-way binding: a value the box changed itself goes into the property without
    // replacing a binding (SetCurrentValue) and without being written back to the box
    private bool syncingFromBox;
    private readonly PropertyRefresh? bindingRefresh;
    private void SyncFromBox(DependencyProperty property, object value)
    {
        if (!Equals(GetValue(property), value))
            SetCurrentValue(property, value);
    }
    private static System.Windows.Media.Color FromLmb(Lmb.Color c) => System.Windows.Media.Color.FromArgb(c.A, c.R, c.G, c.B);
    private static Lmb.Color ToLmb(System.Windows.Media.Color c) => new(c.R, c.G, c.B, c.A);

    // the core's messages, dark rounded boxes in the middle, stacked
    private void DrawMessages(DrawingContext dc)
    {
        IReadOnlyList<StatusMessage> messages = Box.Messages;
        if (messages.Count == 0)
            return;
        var texts = messages.Select(m => new FormattedText(m.Text, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight,
            new Typeface("Segoe UI"), 13, Brushes.White, scale) { MaxTextWidth = Math.Max(50, ActualWidth - 40) }).ToList();
        const double pad = 10, gap = 8;
        double total = texts.Sum(t => t.Height + 2 * pad) + gap * (texts.Count - 1);
        double y = (ActualHeight - total) / 2;
        var back = new SolidColorBrush(System.Windows.Media.Color.FromArgb(200, 30, 30, 30));
        back.Freeze();
        foreach (FormattedText t in texts)
        {
            double w = t.WidthIncludingTrailingWhitespace + 2 * pad, h = t.Height + 2 * pad;
            double x = (ActualWidth - w) / 2;
            dc.DrawRoundedRectangle(back, null, new Rect(x, y, w, h), 6, 6);
            dc.DrawText(t, new Point(x + pad, y + pad));
            y += h + gap;
        }
    }

    private static Cursor ToCursor(CursorShape s) => s switch
    {
        CursorShape.OpenHand => Cursors.Hand,
        CursorShape.ClosedHand => Cursors.SizeAll,
        CursorShape.ZoomIn => Cursors.Cross,
        CursorShape.Crosshair => Cursors.Cross,
        CursorShape.Hidden => Cursors.None,
        _ => Cursors.Arrow,
    };

    // ---- mouse ------------------------------------------------------------------------
    private (double, double) Core(MouseEventArgs e)
    {
        Point p = e.GetPosition(this);
        return (p.X * scale, p.Y * scale);
    }

    private static Lmb.MouseButton ToButton(System.Windows.Input.MouseButton b) => b switch
    {
        System.Windows.Input.MouseButton.Left => Lmb.MouseButton.Left,
        System.Windows.Input.MouseButton.Right => Lmb.MouseButton.Right,
        System.Windows.Input.MouseButton.Middle => Lmb.MouseButton.Middle,
        System.Windows.Input.MouseButton.XButton1 => Lmb.MouseButton.X1,
        System.Windows.Input.MouseButton.XButton2 => Lmb.MouseButton.X2,
        _ => Lmb.MouseButton.None,
    };

    private static Modifiers CurrentModifiers()
    {
        ModifierKeys k = Keyboard.Modifiers;
        // AltGr = right Alt (Windows sends it together with a synthetic Ctrl)
        bool altGr = Keyboard.IsKeyDown(WpfKey.RightAlt);
        Modifiers m = Modifiers.None;
        if (k.HasFlag(ModifierKeys.Shift)) m |= Modifiers.Shift;
        if (altGr) m |= Modifiers.AltGr;
        else
        {
            if (k.HasFlag(ModifierKeys.Control)) m |= Modifiers.Ctrl;
            if (k.HasFlag(ModifierKeys.Alt)) m |= Modifiers.Alt;
        }
        return m;
    }

    protected override void OnMouseDown(MouseButtonEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseDown(e);
            return;
        }
        Focus();
        CaptureMouse();
        var (x, y) = Core(e);
        Lmb.MouseButton b = ToButton(e.ChangedButton);
        bool used = e.ClickCount == 2 ? Box.ProcessMouseDoubleClick(x, y, b, CurrentModifiers()) : Box.ProcessMousePress(x, y, b, CurrentModifiers());
        if (b == Lmb.MouseButton.Right)
            rightClickUsed = used;
        e.Handled = used;
        base.OnMouseDown(e);
    }

    protected override void OnMouseUp(MouseButtonEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseUp(e);
            return;
        }
        var (x, y) = Core(e);
        e.Handled = Box.ProcessMouseRelease(x, y, ToButton(e.ChangedButton), CurrentModifiers());
        if (Mouse.LeftButton == MouseButtonState.Released && Mouse.RightButton == MouseButtonState.Released &&
            Mouse.MiddleButton == MouseButtonState.Released)
            ReleaseMouseCapture();
        base.OnMouseUp(e);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseMove(e);
            return;
        }
        var (x, y) = Core(e);
        Box.ProcessMouseMove(x, y, CurrentModifiers());
        base.OnMouseMove(e);
    }

    protected override void OnMouseWheel(MouseWheelEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseWheel(e);
            return;
        }
        var (x, y) = Core(e);
        e.Handled = Box.ProcessWheel(x, y, e.Delta / 120.0, CurrentModifiers());
        base.OnMouseWheel(e);
    }

    protected override void OnMouseLeave(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseLeave(e);
            return;
        }
        Box.ProcessMouseLeave();
        base.OnMouseLeave(e);
    }

    protected override void OnContextMenuOpening(ContextMenuEventArgs e)
    {
        if (rightClickUsed) // (the core used the right click, e.g. removed a marker)
            e.Handled = true;
        rightClickUsed = false;
        base.OnContextMenuOpening(e);
    }

    // ---- keyboard and focus -------------------------------------------------------------
    internal static Lmb.Key ToKey(WpfKey k)
    {
        if (k >= WpfKey.A && k <= WpfKey.Z)
            return (Lmb.Key)('A' + (k - WpfKey.A));
        if (k >= WpfKey.D0 && k <= WpfKey.D9)
            return (Lmb.Key)('0' + (k - WpfKey.D0));
        if (k >= WpfKey.NumPad0 && k <= WpfKey.NumPad9)
            return (Lmb.Key)('0' + (k - WpfKey.NumPad0));
        if (k >= WpfKey.F1 && k <= WpfKey.F12)
            return Lmb.Key.F1 + (k - WpfKey.F1);
        return k switch
        {
            WpfKey.Space => Lmb.Key.Space,
            WpfKey.Add or WpfKey.OemPlus => Lmb.Key.Plus,
            WpfKey.Subtract or WpfKey.OemMinus => Lmb.Key.Minus,
            WpfKey.OemComma => Lmb.Key.Comma,
            WpfKey.Decimal or WpfKey.OemPeriod => Lmb.Key.Period,
            WpfKey.Escape => Lmb.Key.Escape,
            WpfKey.Tab => Lmb.Key.Tab,
            WpfKey.Back => Lmb.Key.Backspace,
            WpfKey.Enter => Lmb.Key.Enter,
            WpfKey.Insert => Lmb.Key.Insert,
            WpfKey.Delete => Lmb.Key.Delete,
            WpfKey.Pause => Lmb.Key.Pause,
            WpfKey.Home => Lmb.Key.Home,
            WpfKey.End => Lmb.Key.End,
            WpfKey.Left => Lmb.Key.Left,
            WpfKey.Up => Lmb.Key.Up,
            WpfKey.Right => Lmb.Key.Right,
            WpfKey.Down => Lmb.Key.Down,
            WpfKey.PageUp => Lmb.Key.PageUp,
            WpfKey.PageDown => Lmb.Key.PageDown,
            WpfKey.LeftAlt => Lmb.Key.Alt, // (the right one is AltGr)
            WpfKey.MediaPlayPause => Lmb.Key.MediaPlayPause,
            WpfKey.MediaStop => Lmb.Key.MediaStop,
            WpfKey.MediaNextTrack => Lmb.Key.MediaNext,
            WpfKey.MediaPreviousTrack => Lmb.Key.MediaPrevious,
            WpfKey.VolumeUp => Lmb.Key.VolumeUp,
            WpfKey.VolumeDown => Lmb.Key.VolumeDown,
            WpfKey.VolumeMute => Lmb.Key.VolumeMute,
            _ => Lmb.Key.Unknown,
        };
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (box == null)
        {
            base.OnKeyDown(e);
            return;
        }
        Lmb.Key k = ToKey(e.Key == WpfKey.System ? e.SystemKey : e.Key); // (Alt and Alt+key come as system keys)
        if (k != Lmb.Key.Unknown && Box.ProcessKeyPress(k, CurrentModifiers(), e.IsRepeat))
            // (Tab returning false: WPF moves the focus on.) While typing, a key that makes a
            // character stays unhandled, else WPF raises no TextInput for it.
            e.Handled = !(Box.Editing.TextInput && MakesText(k));
        base.OnKeyDown(e);
    }

    private static bool MakesText(Lmb.Key k)
    {
        var m = Keyboard.Modifiers;
        bool ctrl = (m & ModifierKeys.Control) != 0, alt = (m & ModifierKeys.Alt) != 0;
        return ctrl == alt && (int)k < 256; // (letters, digits, space, punctuation; Ctrl+Alt = AltGr)
    }

    // Editing.TextInput: typed characters (input method included)
    protected override void OnTextInput(TextCompositionEventArgs e)
    {
        if (box == null)
        {
            base.OnTextInput(e);
            return;
        }
        if (!string.IsNullOrEmpty(e.Text) && Box.ProcessTextInput(e.Text))
            e.Handled = true;
        base.OnTextInput(e);
    }

    protected override void OnKeyUp(KeyEventArgs e)
    {
        if (box == null)
        {
            base.OnKeyUp(e);
            return;
        }
        Lmb.Key k = ToKey(e.Key == WpfKey.System ? e.SystemKey : e.Key);
        if (k != Lmb.Key.Unknown && Box.ProcessKeyRelease(k, CurrentModifiers()))
            e.Handled = true; // (Alt tapped in fullscreen: no menu mode of the host window)
        base.OnKeyUp(e);
    }

    protected override void OnGotKeyboardFocus(KeyboardFocusChangedEventArgs e)
    {
        if (box == null)
        {
            base.OnGotKeyboardFocus(e);
            return;
        }
        ime.Reset();
        if (e.NewFocus == this)
        {
            FocusReason reason = FocusReason.Other;
            if (Keyboard.IsKeyDown(WpfKey.Tab))
                reason = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? FocusReason.Backtab : FocusReason.Tab;
            else if (Mouse.LeftButton == MouseButtonState.Pressed || Mouse.RightButton == MouseButtonState.Pressed)
                reason = FocusReason.Mouse;
            Box.ProcessFocusIn(reason);
        }
        base.OnGotKeyboardFocus(e);
    }

    protected override void OnLostKeyboardFocus(KeyboardFocusChangedEventArgs e)
    {
        if (box == null)
        {
            base.OnLostKeyboardFocus(e);
            return;
        }
        if (e.OldFocus == this)
            Box.ProcessFocusOut();
        base.OnLostKeyboardFocus(e);
    }

    // ---- dock areas: WPF elements at the edges -----------------------------------
    /// <summary>Shows `content` in a dock area (null: none). The box slides it in and out.</summary>
    public void SetDockWidget(DockSide side, FrameworkElement? content)
    {
        int i = (int)side;
        if (dockContent[i] == content)
            return;
        if (dockContent[i] is FrameworkElement old)
        {
            old.MouseEnter -= DockHover;
            old.MouseLeave -= DockHover;
            old.IsKeyboardFocusWithinChanged -= DockFocus;
            docks.Remove(old);
            RemoveLogicalChild(old);
        }
        dockContent[i] = content;
        if (content != null)
        {
            docks.Add(content);
            AddLogicalChild(content);
            content.MouseEnter += DockHover;
            content.MouseLeave += DockHover;
            content.IsKeyboardFocusWithinChanged += DockFocus;
        }
        if (box != null)
            box.Docks[side].Enabled = content != null;
        InvalidateArrange();
    }

    public FrameworkElement? DockWidget(DockSide side) => dockContent[(int)side];

    /// <summary>A control panel of your own (WPF elements) at the bottom, following the panel's rules.</summary>
    public void SetCustomControlPanel(FrameworkElement? panel)
    {
        Box.Docks.Bottom.Role = DockRole.ControlPanel;
        if (panel != null && !double.IsNaN(panel.Height))
            Box.Docks.Bottom.Size = panel.Height;
        SetDockWidget(DockSide.Bottom, panel);
    }

    private int SideOf(object sender) => Array.IndexOf(dockContent, sender as FrameworkElement);
    private void DockHover(object sender, MouseEventArgs e)
    {
        int i = SideOf(sender);
        if (i >= 0)
            Box.Docks[(DockSide)i].SetHover(((FrameworkElement)sender).IsMouseOver);
    }
    private void DockFocus(object sender, DependencyPropertyChangedEventArgs e)
    {
        int i = SideOf(sender);
        if (i >= 0)
            Box.Docks[(DockSide)i].SetFocus((bool)e.NewValue);
    }

    protected override int VisualChildrenCount => docks.Count;
    protected override Visual GetVisualChild(int index) => docks[index];
    protected override System.Collections.IEnumerator LogicalChildren => dockContent.Where(c => c != null).GetEnumerator();

    protected override Size MeasureOverride(Size available)
    {
        foreach (FrameworkElement? c in dockContent)
            c?.Measure(available);
        return new Size(double.IsInfinity(available.Width) ? 0 : available.Width, double.IsInfinity(available.Height) ? 0 : available.Height);
    }

    protected override Size ArrangeOverride(Size final)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (dockContent[i] is not FrameworkElement c || box == null)
                continue;
            RectF g = Box.Docks[(DockSide)i].Geometry; // device pixels; empty: hidden
            if (g.IsEmpty)
            {
                c.Visibility = Visibility.Hidden;
                c.Arrange(new Rect(0, 0, 0, 0));
                continue;
            }
            c.Visibility = Visibility.Visible;
            c.Arrange(new Rect(g.X / scale, g.Y / scale, g.Width / scale, g.Height / scale));
        }
        return final;
    }

    // ---- fullscreen (the core decides, the control moves into a borderless window) -----------
    private Window? fsWindow;
    private DockPanel? fsRoot;
    private DependencyObject? fsParent;
    private int fsIndex = -1;
    private Window? fsHost;
    private Menu? fsMenu;          // the host's menu while it is shown over the fullscreen box
    private Panel? fsMenuParent;
    private int fsMenuIndex = -1;

    private void ApplyFullscreen(bool on)
    {
        if (on && fsWindow == null)
        {
            fsHost = Window.GetWindow(this);
            fsParent = Parent;
            switch (fsParent)
            {
                case Panel p: fsIndex = p.Children.IndexOf(this); p.Children.Remove(this); break;
                case Decorator d: d.Child = null; break;
                case ContentControl cc: cc.Content = null; break;
                default: fsParent = null; break;
            }
            fsRoot = new DockPanel { LastChildFill = true, Background = Brushes.Black };
            fsRoot.Children.Add(this);
            Rect bounds = MonitorBounds(fsHost, Box.FullscreenScreen);
            fsWindow = new Window
            {
                WindowStyle = WindowStyle.None,
                ResizeMode = ResizeMode.NoResize,
                ShowInTaskbar = false,
                Topmost = true,
                Content = fsRoot,
                Left = bounds.Left,
                Top = bounds.Top,
                Width = bounds.Width,
                Height = bounds.Height,
                Owner = fsHost,
            };
            fsWindow.Closed += (_, _) => { if (Box.Fullscreen) Box.ExitFullscreen(); };
            fsWindow.Show();
            fsWindow.WindowState = WindowState.Maximized;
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
            }
            w.Close();
            fsRoot = null;
            Focus();
        }
    }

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
        Menu? menu = FindMenu(fsHost);
        if (menu?.Parent is not Panel parent)
            return;
        fsMenuParent = parent;
        fsMenuIndex = parent.Children.IndexOf(menu);
        parent.Children.Remove(menu);
        fsMenu = menu;
        DockPanel.SetDock(menu, System.Windows.Controls.Dock.Top);
        fsRoot.Children.Insert(0, menu);
        menu.AddHandler(MenuItem.ClickEvent, (RoutedEventHandler)OnFullscreenMenuClick);
    }

    private void OnFullscreenMenuClick(object sender, RoutedEventArgs e) => Dispatcher.BeginInvoke(new Action(HideFullscreenMenu));

    private void HideFullscreenMenu()
    {
        if (fsMenu == null)
            return;
        Menu menu = fsMenu;
        fsMenu = null;
        menu.RemoveHandler(MenuItem.ClickEvent, (RoutedEventHandler)OnFullscreenMenuClick);
        fsRoot?.Children.Remove(menu);
        fsMenuParent?.Children.Insert(Math.Clamp(fsMenuIndex, 0, fsMenuParent.Children.Count), menu);
        Focus();
    }

    private static Menu? FindMenu(DependencyObject root)
    {
        foreach (object child in LogicalTreeHelper.GetChildren(root))
        {
            if (child is Menu m && m.IsMainMenu)
                return m;
            if (child is DependencyObject d && FindMenu(d) is Menu found)
                return found;
        }
        return null;
    }

    // the monitor for fullscreen: box.FullscreenScreen (EnumDisplayMonitors order), else the host window's
    private static Rect MonitorBounds(Window? host, int index)
    {
        var monitors = new List<RECT>();
        EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr m, IntPtr hdc, ref RECT r, IntPtr data) =>
        {
            var info = new MONITORINFO { cbSize = Marshal.SizeOf<MONITORINFO>() };
            if (GetMonitorInfo(m, ref info))
                monitors.Add(info.rcMonitor);
            return true;
        }, IntPtr.Zero);
        RECT chosen;
        if (index >= 0 && index < monitors.Count)
            chosen = monitors[index];
        else
        {
            IntPtr hwnd = host != null ? new WindowInteropHelper(host).Handle : IntPtr.Zero;
            var info = new MONITORINFO { cbSize = Marshal.SizeOf<MONITORINFO>() };
            if (!GetMonitorInfo(MonitorFromWindow(hwnd, 2 /* nearest */), ref info))
                return new Rect(0, 0, SystemParameters.PrimaryScreenWidth, SystemParameters.PrimaryScreenHeight);
            chosen = info.rcMonitor;
        }
        double s = host != null ? VisualTreeHelper.GetDpi(host).DpiScaleX : 1.0; // (WPF positions in device-independent pixels)
        return new Rect(chosen.left / s, chosen.top / s, (chosen.right - chosen.left) / s, (chosen.bottom - chosen.top) / s);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct RECT { public int left, top, right, bottom; }
    [StructLayout(LayoutKind.Sequential)]
    private struct MONITORINFO { public int cbSize; public RECT rcMonitor; public RECT rcWork; public uint dwFlags; }
    private delegate bool MonitorEnumProc(IntPtr monitor, IntPtr hdc, ref RECT rect, IntPtr data);
    [DllImport("user32.dll")] private static extern bool EnumDisplayMonitors(IntPtr hdc, IntPtr clip, MonitorEnumProc proc, IntPtr data);
    [DllImport("user32.dll")] private static extern bool GetMonitorInfo(IntPtr monitor, ref MONITORINFO info);
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromWindow(IntPtr hwnd, uint flags);
}
