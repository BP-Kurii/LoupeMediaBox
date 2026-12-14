// LoupeMediaBoxControl for Windows Forms: a Control that shows the core's frames in a
// bitmap and forwards input to it.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Linq;
using System.Windows.Forms;
using Lmb;
using FormsKeys = System.Windows.Forms.Keys;
using FormsButtons = System.Windows.Forms.MouseButtons;

namespace Lmb.WinForms;

/// <summary>The LoupeMediaBox as a WinForms control. Coordinates are device pixels
/// (the process should be DPI aware: Application.SetHighDpiMode). Owns its Box.
/// In the Forms designer it has no box (no native library there): it draws a placeholder and
/// keeps the designer properties until the form runs.</summary>
[ToolboxItem(true), ToolboxBitmap(typeof(LoupeMediaBoxControl), "LoupeMediaBoxControl.bmp")]
[Description("Shows images, video and audio with zoom, pan, layers and a media player.")]
[DefaultEvent(nameof(Click))]
public partial class LoupeMediaBoxControl : Control, INotifyPropertyChanged
{
    private Bitmap? frame;
    private readonly System.Windows.Forms.Timer tickTimer = new() { Interval = 10 };
    private bool rightClickUsed;
    private readonly Control?[] dockContent = new Control?[4];

    private readonly LoupeMediaBox? box; // null in the designer

    /// <summary>The core. Not available in the Forms designer.</summary>
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public LoupeMediaBox Box => box ?? throw new InvalidOperationException("LoupeMediaBox has no box in the designer");
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Zoom Zoom => Box.Zoom;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Layers Layers => Box.Layers;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public ControlPanel ControlPanel => Box.ControlPanel;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Markers Markers => Box.Markers;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Document Document => Box.Document;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Editing Editing => Box.Editing;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Overlays Overlays => Box.Overlays;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Hotkeys Hotkeys => Box.Hotkeys;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Docks Docks => Box.Docks;
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)] public Minimap Minimap => Box.Minimap;

    public LoupeMediaBoxControl()
    {
        SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint | ControlStyles.Opaque | ControlStyles.Selectable |
                 ControlStyles.ResizeRedraw, true);
        SetStyle(ControlStyles.OptimizedDoubleBuffer, false); // (we draw the whole frame ourselves)
        TabStop = true;
        LayerDefinitions.Changed += (_, _) => ContentChanged();
        if (InDesigner)
            return; // (the designer: no box, a placeholder)
        box = new LoupeMediaBox();
        tickTimer.Tick += (_, _) =>
        {
            Box.Tick();
            if (!Box.NeedsTick)
                tickTimer.Stop();
        };
        Box.UpdateRequest += (_, _) => Invalidate();
        Box.TickRequest += (_, _) => tickTimer.Start();
        Box.CursorChange += (_, e) => Cursor = ToCursor(e.Value);
        Box.FullscreenChange += (_, e) => ApplyFullscreen(e.Value);
        Box.FullscreenMenuRequest += (_, _) => ToggleFullscreenMenu();
        Box.DockGeometryChange += (_, _) => LayoutDocks();
        Box.DockVisibilityChange += (_, _) => LayoutDocks();
        bindingRefresh = new PropertyRefresh(Box, a =>
        {
            if (!IsHandleCreated || IsDisposed)
                return false;
            BeginInvoke(a);
            return true;
        }, RefreshDesignerProperties);
        RefreshDesignerProperties(); // (the starting values)
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            tickTimer.Dispose();
            frame?.Dispose();
            bindingRefresh?.Stop();
            box?.Dispose();
        }
        base.Dispose(disposing);
    }

    // ---- size and painting ----------------------------------------------------------------
    private double DpiScale => DeviceDpi / 96.0;

    private void SyncViewport()
    {
        if (box == null)
            return;
        Box.SetDevicePixelRatio(DpiScale);
        Box.SetViewportSize(ClientSize.Width, ClientSize.Height); // (WinForms coordinates are device pixels)
        LayoutDocks();
    }

    protected override void OnHandleCreated(EventArgs e)
    {
        base.OnHandleCreated(e);
        SyncViewport();
        bindingRefresh?.Queue(); // (changes made before the window existed)
    }

    protected override void OnResize(EventArgs e)
    {
        base.OnResize(e);
        SyncViewport();
    }

    protected override void OnDpiChangedAfterParent(EventArgs e)
    {
        base.OnDpiChangedAfterParent(e);
        SyncViewport();
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        int w = ClientSize.Width, h = ClientSize.Height;
        if (w <= 0 || h <= 0)
            return;
        if (box == null)
        {
            DrawPlaceholder(e.Graphics);
            return;
        }
        if (frame == null || frame.Width != w || frame.Height != h)
        {
            frame?.Dispose();
            frame = new Bitmap(w, h, PixelFormat.Format32bppPArgb); // premultiplied BGRA: our pixel format
        }
        BitmapData data = frame.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppPArgb);
        try
        {
            Box.Render(data.Scan0, w, h, data.Stride);
            if (Focused && Box.Editing.TextCursorInWidget is RectF caret) // (device pixels = client pixels)
                ime.Place(Handle, caret);
        }
        finally
        {
            frame.UnlockBits(data);
        }
        e.Graphics.CompositingMode = CompositingMode.SourceCopy;
        e.Graphics.InterpolationMode = InterpolationMode.NearestNeighbor;
        e.Graphics.DrawImageUnscaled(frame, 0, 0);
        e.Graphics.CompositingMode = CompositingMode.SourceOver;
        DrawMessages(e.Graphics);
    }

    // in the designer: the background color, the icon and the name
    private void DrawPlaceholder(Graphics g)
    {
        using (var back = new SolidBrush(BackgroundColor))
            g.FillRectangle(back, ClientRectangle);
        var text = BackgroundColor.GetBrightness() > 0.5f ? System.Drawing.Color.FromArgb(48, 48, 48) : System.Drawing.Color.FromArgb(224, 224, 224);
        using var pen = new Pen(text, 1) { DashStyle = DashStyle.Dash };
        g.DrawRectangle(pen, 0, 0, ClientSize.Width - 1, ClientSize.Height - 1);
        using var font = new Font("Segoe UI", 10f);
        using var brush = new SolidBrush(text);
        string label = string.IsNullOrEmpty(Name) ? "LoupeMediaBox" : $"{Name} (LoupeMediaBox)";
        SizeF size = g.MeasureString(label, font);
        float x = (ClientSize.Width - size.Width) / 2, y = (ClientSize.Height - size.Height) / 2;
        using (var icon = ToolboxIcon())
            if (icon != null)
                g.DrawImage(icon, x - 22, y + (size.Height - 16) / 2, 16, 16);
        g.DrawString(label, font, brush, x, y);
        string summary = ContentSummary();
        if (summary.Length > 0)
        {
            using var small = new Font("Segoe UI", 8.5f);
            SizeF s2 = g.MeasureString(summary, small);
            g.DrawString(summary, small, brush, (ClientSize.Width - s2.Width) / 2, y + size.Height + 2);
        }
    }

    // Visual Studio draws .NET forms in its own process (DesignToolsServer). A control dropped from
    // the toolbox is made there without a design-time license context, so LicenseManager alone
    // misses it; the native library must never be loaded in the designer.
    private static readonly bool designerProcess =
        System.Diagnostics.Process.GetCurrentProcess().ProcessName is "DesignToolsServer" or "devenv";

    private static bool InDesigner => designerProcess || LicenseManager.UsageMode == LicenseUsageMode.Designtime;

    private static Bitmap? ToolboxIcon()
    {
        using var s = typeof(LoupeMediaBoxControl).Assembly.GetManifestResourceStream(typeof(LoupeMediaBoxControl), "LoupeMediaBoxControl.bmp");
        if (s == null)
            return null;
        var bmp = new Bitmap(s);
        bmp.MakeTransparent(bmp.GetPixel(0, 0));
        return bmp;
    }

    // designer properties without a box (DesignerProperties.g.cs): kept here until the form runs
    private readonly Dictionary<string, object?> designValues = new();
    private T DesignValue<T>(T fallback, [System.Runtime.CompilerServices.CallerMemberName] string name = "") =>
        designValues.TryGetValue(name, out object? v) && v is T t ? t : fallback;
    private void SetDesignValue<T>(T value, [System.Runtime.CompilerServices.CallerMemberName] string name = "")
    {
        designValues[name] = value;
        Invalidate();
    }
    // two-way binding: Binding/DataBindings follow PropertyChanged; it reports the designer
    // properties the box changed itself (control panel, hotkeys) or through Box
    public event PropertyChangedEventHandler? PropertyChanged;
    private readonly PropertyRefresh? bindingRefresh;
    private readonly object?[] boundValues = new object?[DesignerPropertyCount];
    private readonly List<string> changedNames = new();
    private readonly HashSet<string> notPulledYet = new();
    private void Notify(int index, string name, object value)
    {
        object? old = boundValues[index];
        boundValues[index] = value;
        if (old != null && !Equals(old, value))
            changedNames.Add(name);
    }
    // WinForms pushes every bound value from the data source again after one binding wrote
    // to it; a property whose PropertyChanged is still to come would get its old value back
    // from there, so the box ignores writes to it until its own binding has pulled the new one
    private void RaisePropertyChanges()
    {
        if (changedNames.Count == 0)
            return;
        var names = changedNames.ToArray();
        changedNames.Clear();
        notPulledYet.UnionWith(names);
        try
        {
            foreach (string name in names)
            {
                notPulledYet.Remove(name);
                PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
            }
        }
        finally
        {
            notPulledYet.Clear();
        }
    }
    private bool AcceptsValue([System.Runtime.CompilerServices.CallerMemberName] string name = "") => !notPulledYet.Contains(name);
    private static System.Drawing.Color FromLmb(Lmb.Color c) => System.Drawing.Color.FromArgb(c.A, c.R, c.G, c.B);
    private static Lmb.Color ToLmb(System.Drawing.Color c) => new(c.R, c.G, c.B, c.A);

    // the core's messages, dark rounded boxes in the middle, stacked
    private void DrawMessages(Graphics g)
    {
        IReadOnlyList<StatusMessage> messages = Box.Messages;
        if (messages.Count == 0)
            return;
        using var font = new Font("Segoe UI", 10f);
        float pad = 10 * (float)DpiScale, gap = 8 * (float)DpiScale;
        var sizes = messages.Select(m => g.MeasureString(m.Text, font, Math.Max(50, ClientSize.Width - 40))).ToList();
        float total = sizes.Sum(s => s.Height + 2 * pad) + gap * (sizes.Count - 1);
        float y = (ClientSize.Height - total) / 2;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using var back = new SolidBrush(System.Drawing.Color.FromArgb(200, 30, 30, 30));
        for (int i = 0; i < messages.Count; ++i)
        {
            float w = sizes[i].Width + 2 * pad, h = sizes[i].Height + 2 * pad, x = (ClientSize.Width - w) / 2;
            using (var path = RoundedRect(new RectangleF(x, y, w, h), 6 * (float)DpiScale))
                g.FillPath(back, path);
            g.DrawString(messages[i].Text, font, Brushes.White, new RectangleF(x + pad, y + pad, sizes[i].Width + 1, sizes[i].Height + 1));
            y += h + gap;
        }
    }

    private static GraphicsPath RoundedRect(RectangleF r, float radius)
    {
        var p = new GraphicsPath();
        float d = radius * 2;
        p.AddArc(r.X, r.Y, d, d, 180, 90);
        p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        p.CloseFigure();
        return p;
    }

    private static Cursor ToCursor(CursorShape s) => s switch
    {
        CursorShape.OpenHand => Cursors.Hand,
        CursorShape.ClosedHand => Cursors.SizeAll,
        CursorShape.ZoomIn or CursorShape.Crosshair => Cursors.Cross,
        CursorShape.Hidden => BlankCursor.Value,
        _ => Cursors.Default,
    };

    private static readonly Lazy<Cursor> BlankCursor = new(() =>
    {
        using var bmp = new Bitmap(16, 16, PixelFormat.Format32bppArgb); // (all transparent)
        return new Cursor(bmp.GetHicon());
    });

    // ---- mouse ----------------------------------------------------------------------------
    private static Lmb.MouseButton ToButton(FormsButtons b) => b switch
    {
        FormsButtons.Left => Lmb.MouseButton.Left,
        FormsButtons.Right => Lmb.MouseButton.Right,
        FormsButtons.Middle => Lmb.MouseButton.Middle,
        FormsButtons.XButton1 => Lmb.MouseButton.X1,
        FormsButtons.XButton2 => Lmb.MouseButton.X2,
        _ => Lmb.MouseButton.None,
    };

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern short GetKeyState(int virtualKey);

    private static Lmb.Modifiers CurrentModifiers()
    {
        FormsKeys k = ModifierKeys;
        bool altGr = GetKeyState(0xA5 /* VK_RMENU */) < 0; // (right Alt with a synthetic Ctrl)
        Lmb.Modifiers m = Lmb.Modifiers.None;
        if (k.HasFlag(FormsKeys.Shift)) m |= Lmb.Modifiers.Shift;
        if (altGr) m |= Lmb.Modifiers.AltGr;
        else
        {
            if (k.HasFlag(FormsKeys.Control)) m |= Lmb.Modifiers.Ctrl;
            if (k.HasFlag(FormsKeys.Alt)) m |= Lmb.Modifiers.Alt;
        }
        return m;
    }

    protected override void OnMouseDown(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseDown(e);
            return;
        }
        Focus();
        Lmb.MouseButton b = ToButton(e.Button);
        bool used = e.Clicks == 2 ? Box.ProcessMouseDoubleClick(e.X, e.Y, b, CurrentModifiers()) : Box.ProcessMousePress(e.X, e.Y, b, CurrentModifiers());
        if (b == Lmb.MouseButton.Right)
            rightClickUsed = used;
        base.OnMouseDown(e);
    }

    protected override void OnMouseUp(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseUp(e);
            return;
        }
        Box.ProcessMouseRelease(e.X, e.Y, ToButton(e.Button), CurrentModifiers());
        // a right click the core used (e.g. removed a marker): no context menu
        if (e.Button == FormsButtons.Right && rightClickUsed && ContextMenuStrip != null)
        {
            ContextMenuStrip ctx = ContextMenuStrip;
            ContextMenuStrip = null;
            base.OnMouseUp(e);
            BeginInvoke(new Action(() => ContextMenuStrip = ctx));
            return;
        }
        base.OnMouseUp(e);
    }

    protected override void OnMouseMove(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseMove(e);
            return;
        }
        Box.ProcessMouseMove(e.X, e.Y, CurrentModifiers());
        base.OnMouseMove(e);
    }

    protected override void OnMouseWheel(MouseEventArgs e)
    {
        if (box == null)
        {
            base.OnMouseWheel(e);
            return;
        }
        Box.ProcessWheel(e.X, e.Y, e.Delta / 120.0, CurrentModifiers());
        base.OnMouseWheel(e);
    }

    protected override void OnMouseLeave(EventArgs e)
    {
        if (box == null)
        {
            base.OnMouseLeave(e);
            return;
        }
        Box.ProcessMouseLeave();
        base.OnMouseLeave(e);
    }

    // ---- keyboard and focus -------------------------------------------------------------------
    internal static Lmb.Key ToKey(FormsKeys code)
    {
        FormsKeys k = code & FormsKeys.KeyCode;
        if (k >= FormsKeys.A && k <= FormsKeys.Z)
            return (Lmb.Key)('A' + (k - FormsKeys.A));
        if (k >= FormsKeys.D0 && k <= FormsKeys.D9)
            return (Lmb.Key)('0' + (k - FormsKeys.D0));
        if (k >= FormsKeys.NumPad0 && k <= FormsKeys.NumPad9)
            return (Lmb.Key)('0' + (k - FormsKeys.NumPad0));
        if (k >= FormsKeys.F1 && k <= FormsKeys.F12)
            return Lmb.Key.F1 + (k - FormsKeys.F1);
        return k switch
        {
            FormsKeys.Space => Lmb.Key.Space,
            FormsKeys.Add or FormsKeys.Oemplus => Lmb.Key.Plus,
            FormsKeys.Subtract or FormsKeys.OemMinus => Lmb.Key.Minus,
            FormsKeys.Oemcomma => Lmb.Key.Comma,
            FormsKeys.Decimal or FormsKeys.OemPeriod => Lmb.Key.Period,
            FormsKeys.Escape => Lmb.Key.Escape,
            FormsKeys.Tab => Lmb.Key.Tab,
            FormsKeys.Back => Lmb.Key.Backspace,
            FormsKeys.Enter => Lmb.Key.Enter,
            FormsKeys.Insert => Lmb.Key.Insert,
            FormsKeys.Delete => Lmb.Key.Delete,
            FormsKeys.Pause => Lmb.Key.Pause,
            FormsKeys.Home => Lmb.Key.Home,
            FormsKeys.End => Lmb.Key.End,
            FormsKeys.Left => Lmb.Key.Left,
            FormsKeys.Up => Lmb.Key.Up,
            FormsKeys.Right => Lmb.Key.Right,
            FormsKeys.Down => Lmb.Key.Down,
            FormsKeys.PageUp => Lmb.Key.PageUp,
            FormsKeys.PageDown => Lmb.Key.PageDown,
            FormsKeys.Menu or FormsKeys.LMenu => Lmb.Key.Alt,
            FormsKeys.MediaPlayPause => Lmb.Key.MediaPlayPause,
            FormsKeys.MediaStop => Lmb.Key.MediaStop,
            FormsKeys.MediaNextTrack => Lmb.Key.MediaNext,
            FormsKeys.MediaPreviousTrack => Lmb.Key.MediaPrevious,
            FormsKeys.VolumeUp => Lmb.Key.VolumeUp,
            FormsKeys.VolumeDown => Lmb.Key.VolumeDown,
            FormsKeys.VolumeMute => Lmb.Key.VolumeMute,
            _ => Lmb.Key.Unknown,
        };
    }

    // arrows, Tab etc. reach OnKeyDown while the box wants them (else the dialog navigation)
    protected override bool IsInputKey(FormsKeys keyData)
    {
        if (box == null)
            return base.IsInputKey(keyData);
        Lmb.Key k = ToKey(keyData);
        if (k != Lmb.Key.Unknown && Box.WantsKey(k, CurrentModifiers()))
            return true;
        return base.IsInputKey(keyData);
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (box == null)
        {
            base.OnKeyDown(e);
            return;
        }
        bool rightAlt = (e.KeyCode == FormsKeys.Menu && GetKeyState(0xA5) < 0);
        Lmb.Key k = rightAlt ? Lmb.Key.Unknown : ToKey(e.KeyData);
        if (k != Lmb.Key.Unknown && Box.ProcessKeyPress(k, CurrentModifiers()))
        {
            e.Handled = true;
            e.SuppressKeyPress = k == Lmb.Key.Alt; // (no menu mode of the form for an Alt tap in fullscreen)
        }
        base.OnKeyDown(e);
    }

    // Editing.TextInput: typed characters (KeyPress; a character beyond the BMP comes in two halves)
    private char highSurrogate;
    protected override void OnKeyPress(KeyPressEventArgs e)
    {
        if (box == null)
        {
            base.OnKeyPress(e);
            return;
        }
        char c = e.KeyChar;
        if (char.IsHighSurrogate(c))
        {
            highSurrogate = c;
            e.Handled = Box.Editing.TextInput;
            return;
        }
        string text = char.IsLowSurrogate(c) ? (highSurrogate != 0 ? new string(new[] { highSurrogate, c }) : "") : c.ToString();
        highSurrogate = '\0';
        if (text.Length > 0 && Box.ProcessTextInput(text))
            e.Handled = true;
        base.OnKeyPress(e);
    }

    protected override void OnKeyUp(KeyEventArgs e)
    {
        if (box == null)
        {
            base.OnKeyUp(e);
            return;
        }
        Lmb.Key k = ToKey(e.KeyData);
        if (k != Lmb.Key.Unknown && Box.ProcessKeyRelease(k, CurrentModifiers()))
            e.Handled = true;
        base.OnKeyUp(e);
    }

    private readonly ImeWindows ime = new();

    protected override void OnGotFocus(EventArgs e)
    {
        if (box == null)
        {
            base.OnGotFocus(e);
            return;
        }
        ime.Reset();
        FocusReason reason = FocusReason.Other;
        if (GetKeyState(0x09 /* VK_TAB */) < 0)
            reason = ModifierKeys.HasFlag(FormsKeys.Shift) ? FocusReason.Backtab : FocusReason.Tab;
        else if (MouseButtons != FormsButtons.None)
            reason = FocusReason.Mouse;
        Box.ProcessFocusIn(reason);
        base.OnGotFocus(e);
    }

    protected override void OnLostFocus(EventArgs e)
    {
        if (box == null)
        {
            base.OnLostFocus(e);
            return;
        }
        Box.ProcessFocusOut();
        base.OnLostFocus(e);
    }

    // ---- dock areas: child controls at the edges ------------------------------------
    public void SetDockWidget(DockSide side, Control? content)
    {
        int i = (int)side;
        if (dockContent[i] == content)
            return;
        if (dockContent[i] is Control old)
        {
            old.MouseEnter -= DockHoverIn;
            old.MouseLeave -= DockHoverOut;
            old.Enter -= DockFocusIn;
            old.Leave -= DockFocusOut;
            Controls.Remove(old);
        }
        dockContent[i] = content;
        if (content != null)
        {
            content.Visible = false;
            Controls.Add(content);
            content.MouseEnter += DockHoverIn;
            content.MouseLeave += DockHoverOut;
            content.Enter += DockFocusIn;
            content.Leave += DockFocusOut;
        }
        if (box != null)
            box.Docks[side].Enabled = content != null;
        LayoutDocks();
    }

    public Control? DockWidget(DockSide side) => dockContent[(int)side];

    /// <summary>A control panel of your own (a control) at the bottom, following the panel's rules.</summary>
    public void SetCustomControlPanel(Control? panel)
    {
        Box.Docks.Bottom.Role = DockRole.ControlPanel;
        if (panel != null)
            Box.Docks.Bottom.Size = panel.Height / DpiScale;
        SetDockWidget(DockSide.Bottom, panel);
    }

    private DockSide? SideOf(object? sender)
    {
        int i = Array.IndexOf(dockContent, sender as Control);
        return i < 0 ? null : (DockSide)i;
    }
    private void DockHoverIn(object? s, EventArgs e) { if (SideOf(s) is DockSide d) Box.Docks[d].SetHover(true); }
    private void DockHoverOut(object? s, EventArgs e)
    {
        // (a child of the content takes the pointer: still inside)
        if (SideOf(s) is DockSide d && s is Control c && !c.ClientRectangle.Contains(c.PointToClient(MousePosition)))
            Box.Docks[d].SetHover(false);
    }
    private void DockFocusIn(object? s, EventArgs e) { if (SideOf(s) is DockSide d) Box.Docks[d].SetFocus(true); }
    private void DockFocusOut(object? s, EventArgs e) { if (SideOf(s) is DockSide d) Box.Docks[d].SetFocus(false); }

    private void LayoutDocks()
    {
        if (box == null)
            return;
        for (int i = 0; i < 4; ++i)
        {
            if (dockContent[i] is not Control c)
                continue;
            RectF g = Box.Docks[(DockSide)i].Geometry; // device pixels = client pixels
            if (g.IsEmpty)
            {
                c.Visible = false;
                continue;
            }
            c.SetBounds((int)Math.Round(g.X), (int)Math.Round(g.Y), (int)Math.Round(g.Width), (int)Math.Round(g.Height));
            c.Visible = true;
            c.BringToFront();
        }
    }

    // ---- fullscreen: the control moves into a borderless form on its monitor -------------------
    private Form? fsForm;
    private Control? fsParent;
    private int fsIndex;
    private Rectangle fsBounds;
    private DockStyle fsDock;
    private Form? fsHost;
    private MenuStrip? fsMenu;
    private Control? fsMenuParent;
    private int fsMenuIndex;

    private void ApplyFullscreen(bool on)
    {
        if (on && fsForm == null)
        {
            fsHost = FindForm();
            fsParent = Parent;
            fsIndex = fsParent?.Controls.GetChildIndex(this) ?? 0;
            fsBounds = Bounds;
            fsDock = Dock;
            Screen[] screens = Screen.AllScreens;
            int i = Box.FullscreenScreen;
            Screen screen = i >= 0 && i < screens.Length ? screens[i] : Screen.FromControl(this);
            fsForm = new Form
            {
                FormBorderStyle = FormBorderStyle.None,
                StartPosition = FormStartPosition.Manual,
                Bounds = screen.Bounds,
                ShowInTaskbar = false,
                TopMost = true,
                BackColor = System.Drawing.Color.Black,
                KeyPreview = false,
            };
            fsParent?.Controls.Remove(this);
            Dock = DockStyle.Fill;
            fsForm.Controls.Add(this);
            fsForm.FormClosed += (_, _) => { if (Box.Fullscreen) Box.ExitFullscreen(); };
            fsForm.Show(fsHost);
            Focus();
        }
        else if (!on && fsForm != null)
        {
            HideFullscreenMenu();
            Form f = fsForm;
            fsForm = null;
            f.Controls.Remove(this);
            Dock = fsDock;
            Bounds = fsBounds;
            if (fsParent != null)
            {
                fsParent.Controls.Add(this);
                fsParent.Controls.SetChildIndex(this, fsIndex);
            }
            f.Close();
            f.Dispose();
            Focus();
        }
    }

    // Alt tapped in fullscreen: the host form's MenuStrip moves over the box (and back)
    private void ToggleFullscreenMenu()
    {
        if (fsMenu != null)
        {
            HideFullscreenMenu();
            return;
        }
        MenuStrip? menu = fsHost?.MainMenuStrip ?? fsHost?.Controls.OfType<MenuStrip>().FirstOrDefault();
        if (fsForm == null || menu == null || menu.Parent == null)
            return;
        fsMenuParent = menu.Parent;
        fsMenuIndex = fsMenuParent.Controls.GetChildIndex(menu);
        fsMenuParent.Controls.Remove(menu);
        fsMenu = menu;
        fsForm.Controls.Add(menu);
        menu.BringToFront();
        menu.ItemClicked += OnFullscreenMenuClick;
    }

    private void OnFullscreenMenuClick(object? sender, ToolStripItemClickedEventArgs e)
    {
        if (e.ClickedItem is ToolStripMenuItem item && !item.HasDropDownItems)
            BeginInvoke(new Action(HideFullscreenMenu));
    }

    private void HideFullscreenMenu()
    {
        if (fsMenu == null)
            return;
        MenuStrip menu = fsMenu;
        fsMenu = null;
        menu.ItemClicked -= OnFullscreenMenuClick;
        menu.Parent?.Controls.Remove(menu);
        if (fsMenuParent != null)
        {
            fsMenuParent.Controls.Add(menu);
            fsMenuParent.Controls.SetChildIndex(menu, fsMenuIndex);
        }
        Focus();
    }
}
