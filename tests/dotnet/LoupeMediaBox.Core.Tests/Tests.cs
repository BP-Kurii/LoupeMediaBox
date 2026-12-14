using Lmb;

namespace Lmb.Tests;

static partial class T
{
    [Test("library: version and C API")]
    static void Version()
    {
        Check(Library.Version.Length > 0);
        Equal(Library.ExpectedCApiVersion, Library.CApiVersion);
    }

    [Test("layers: add, set an image, properties, groups, paths, tags, events, cancel")]
    static void Layers()
    {
        using var box = MakeBox();
        var added = new List<int>();
        box.LayerAdd += (_, e) => added.Add(e.Index);
        Layer a = box.Layers.Add();
        a.Name = "base";
        Require(a.SetImage(Solid(4, 3, Color.FromRgb(200, 10, 10))));
        Equal(new SizeI(4, 3), a.Size);
        Equal(new SizeI(4, 3), box.ContentSize);
        a.Opacity = 0.5;
        Equal(0.5, a.Opacity);
        a.BlendMode = BlendMode.Multiply;
        Equal(BlendMode.Multiply, a.BlendMode);
        Layer g = box.Layers.AddGroup("G");
        Layer inner = g.Children.Add();
        inner.Name = "inner";
        Check(inner.Parent == g);
        Equal("G/inner", inner.Path);
        Check(box.Layers.Find("G/inner") == inner);
        Check(inner.AddTag("fx") && inner.HasTag("fx"));
        Equal(1, box.Layers.FindByTag("fx").Count);
        Check(added.Count == 3, "LayerAdd fired for each");
        // cancelable removal
        box.BeforeLayerRemove += (_, e) => e.Cancel = e.Layer == a;
        Check(!box.Layers.Remove(0));
        Equal(2, box.Layers.Count);
        Check(box.Layers.Remove(1)); // the group (and its child)
        Check(!inner.IsValid, "the removed child's handle is invalidated");
        Equal(1, box.Layers.Count);
        Image? img = a.Image;
        Require(img != null);
        Equal(Color.FromRgb(200, 10, 10), img!.PixelColor(1, 1));
    }

    [Test("view: zoom, pan, mapping, render, events")]
    static void View()
    {
        using var box = MakeBox(100, 50);
        box.Layers.Add().SetImage(Solid(10, 5, Color.FromRgb(0, 0, 255)));
        double zoomed = 0;
        box.ZoomChange += (_, e) => zoomed = e.Value;
        box.Zoom.ZoomTo(10);
        box.Zoom.OffsetX = 0;
        box.Zoom.OffsetY = 0;
        Equal(10.0, zoomed);
        Equal(new PointF(2.5, 1), box.Zoom.WidgetToImage(new PointF(25, 10)));
        Image? v = box.RenderToImage();
        Require(v != null);
        Equal(Color.FromRgb(0, 0, 255), v!.PixelColor(50, 25));
        bool canceled = false;
        box.BeforeZoomChange += (_, e) => { e.Cancel = true; canceled = true; };
        box.Zoom.ZoomTo(2);
        Check(canceled);
        Equal(10.0, box.Zoom.Factor);
    }

    private sealed class LmbxLoader : ImageLoader
    {
        public override string Name => "LMBX";
        public override IReadOnlyList<string> Extensions => new[] { ".lmbx" };
        public override bool CanLoad(ReadOnlySpan<byte> d) => d.Length >= 4 && d[..4].SequenceEqual("LMBX"u8);
        public override Image Load(ReadOnlySpan<byte> d)
        {
            if (d.Length < 6)
                throw new InvalidOperationException("lmbx: too short");
            return new Image(d[4], d[5], d[6..].ToArray());
        }
    }

    private sealed class AnimLoader : ImageLoader
    {
        public override string Name => "ANIM";
        public override bool CanLoad(ReadOnlySpan<byte> d) => d.Length >= 4 && d[..4].SequenceEqual("ANIM"u8);
        public override Image Load(ReadOnlySpan<byte> d) => throw new InvalidOperationException("not asked");
        public override IReadOnlyList<ImageFrame> LoadFrames(ReadOnlySpan<byte> d) =>
            new[] { new ImageFrame(Solid(1, 1, Color.FromRgb(1, 2, 3)), 150), new ImageFrame(Solid(1, 1, Color.FromRgb(4, 5, 6)), 150) };
    }

    [Test("image loaders: an animation from a host loader")]
    static void AnimatedLoader()
    {
        ImageLoaders.Register(new AnimLoader());
        try
        {
            using var box = MakeBox(10, 10);
            Layer l = box.Layers.Add();
            Check(l.LoadFromMemory("ANIM"u8.ToArray()));
            Check(l.IsMedia);
        }
        finally
        {
            ImageLoaders.Reset();
        }
    }

    [Test("streams: a video from a MemoryStream (its buffer, from the position) and from a FileStream")]
    static void LoadFromStreams()
    {
        byte[] video = System.IO.File.ReadAllBytes(Data("video", "frames_h264.mp4"));
        using var box = MakeBox(10, 10);
        Layer l = box.Layers.Add();
        var ms = new System.IO.MemoryStream();
        ms.Write("junk"u8);
        ms.Write(video);
        ms.Position = 4;
        if (Library.FfmpegVersion == "")
            return; // (no FFmpeg: bytes from memory then only count as an image)
        l.Load(ms);
        Check(l.IsMedia);
        Equal(new SizeI(64, 48), l.Size);
        Equal(ms.Length, ms.Position); // read to the end
        using var fs = System.IO.File.OpenRead(Data("video", "frames_h264.mp4"));
        Layer l2 = box.Layers.Add();
        Check(l2.Load(fs));
        Check(l2.IsMedia);
        Check(Math.Abs(l2.MediaDuration - 2.0) < 0.05);
    }

    [Test("decode limits: clamped, read back, restored")]
    static void DecodeLimitsRoundTrip()
    {
        DecodeLimits before = Image.DecodeLimits;
        Equal(1L << 28, before.MaxPixels);
        try
        {
            Image.DecodeLimits = new DecodeLimits(1000, 10);
            Equal(new DecodeLimits(1000, 1000), Image.DecodeLimits);
        }
        finally
        {
            Image.DecodeLimits = before;
        }
        Equal(before, Image.DecodeLimits);
    }

    [Test("image loaders: a host format first in line, errors, unregister, reset")]
    static void ImageLoaderRegistry()
    {
        Equal("PNG", ImageLoaders.Names[0]);
        ImageLoaders.Register(new LmbxLoader());
        try
        {
            Equal("LMBX", ImageLoaders.Names[0]);
            using var box = MakeBox(10, 10);
            Layer l = box.Layers.Add();
            Check(l.LoadFromMemory(new byte[] { (byte)'L', (byte)'M', (byte)'B', (byte)'X', 1, 1, 30, 20, 10, 255 }));
            Equal(new SizeI(1, 1), l.Size);
            Check(!l.LoadFromMemory("LMBX"u8.ToArray()));
            Equal("lmbx: too short", l.ErrorMessage);
            Check(ImageLoaders.Unregister("LMBX"));
        }
        finally
        {
            ImageLoaders.Reset();
        }
        Equal(15, ImageLoaders.Names.Count);
    }

    [Test("layers: MoveUp, MoveDown")]
    static void MoveUpDown()
    {
        using var box = MakeBox(10, 10);
        foreach (string n in new[] { "a", "b", "c" })
            box.Layers.Add().Name = n;
        Check(box.Layers.MoveUp(0));
        Equal("a", box.Layers[1].Name);
        Check(!box.Layers.MoveUp(2) && !box.Layers.MoveDown(0));
        Check(box.Layers.MoveDown(2));
        Equal("c", box.Layers[1].Name);
    }

    [Test("color: profiles, the document's, a layer's, the display's, conversion")]
    static void ColorProfiles()
    {
        var p3 = ColorProfile.DisplayP3;
        Equal("Display P3", p3.Description);
        Check(p3.ColorModel == ColorModel.Rgb && p3.CanBeOutput);
        bool threw = false;
        try { _ = new ColorProfile(new byte[] { 1, 2, 3 }); } catch (ArgumentException) { threw = true; }
        Check(threw, "junk is no profile");
        using var box = MakeBox(10, 10);
        Check(box.Document.ColorProfile.Equals(ColorProfile.Srgb));
        box.Document.ColorProfile = p3;
        Check(box.Document.ColorProfile.Equals(p3));
        Check(box.DisplayProfile == null);
        box.DisplayProfile = ColorProfile.AdobeRgb;
        Check(box.DisplayProfile!.Equals(ColorProfile.AdobeRgb));
        Layer l = box.Layers.Add();
        Require(l.SetImage(Solid(2, 2, Color.FromRgb(200, 10, 10))));
        Check(l.ColorProfile == null && l.ColorManaged);
        l.ColorProfile = ColorProfile.ProPhotoRgb;
        Check(l.ColorProfile!.Equals(ColorProfile.ProPhotoRgb));
        l.ColorManaged = false;
        Check(!l.ColorManaged);
        byte[] px = { 0, 0, 255, 255 }; // sRGB red, BGRA
        ColorProfile.ConvertColors(px, 1, 1, 4, null, p3);
        Check(px[2] < 255 && px[2] > 200 && px[1] > 20);
    }

    [Test("view: autoFit keeps the fit on resizes")]
    static void AutoFit()
    {
        using var box = MakeBox(100, 50);
        box.Layers.Add().SetImage(Solid(10, 5, Color.FromRgb(0, 0, 255)));
        box.Zoom.ZoomFit();
        Equal(10.0, box.Zoom.Factor);
        box.Zoom.AutoFit = true;
        Check(box.Zoom.AutoFit);
        Check(box.Zoom.DownscaleFilter == DownscaleFilter.Mipmap);
        Check(box.PartialRendering);
        box.PartialRendering = false;
        Check(!box.PartialRendering);
        var gif = System.IO.Path.Combine(System.IO.Path.GetTempPath(), "lmb_dotnet_anim.gif");
        box.SaveAnimation(gif, loops: -1); // (a still: one frame)
        Check(System.IO.File.ReadAllBytes(gif)[0] == (byte)'G');
        System.IO.File.Delete(gif);
        var psdWarnings = new List<string>();
        var psdRoot = box.Layers.AddLayered(System.IO.Path.Combine(TestData, "psd_layers", "layers8.psd"), psdWarnings);
        Check(psdRoot.IsGroup && psdRoot.Children.Count == 7 && psdWarnings.Count > 0);
        box.Layers.Remove(box.Layers.Count - 1);
        var pages = System.IO.Path.Combine(TestData, "tiff_ext", "pages.tif");
        Equal(3, Layer.PageCount(pages));
        var paged = box.Layers.Add();
        Check(paged.LoadPage(pages, 1) && paged.Page == 1);
        box.Layers.Remove(box.Layers.Count - 1);
        box.Zoom.PanLimit = PanLimit.Center;
        Check(box.Zoom.PanLimit == PanLimit.Center);
        box.Zoom.PanLimitMargin = 12;
        Equal(12.0, box.Zoom.PanLimitMargin);
        box.Zoom.DownscaleFilter = DownscaleFilter.Trilinear;
        Check(box.Zoom.DownscaleFilter == DownscaleFilter.Trilinear);
        box.SetViewportSize(200, 200);
        Equal(20.0, box.Zoom.Factor);
    }

    [Test("document, transform, adjustments, save and .lmb round trip")]
    static void DocumentAndFiles()
    {
        string dir = Path.Combine(Path.GetTempPath(), "lmb_dotnet_test");
        Directory.CreateDirectory(dir);
        using var box = MakeBox();
        Layer l = box.Layers.Add();
        l.SetImage(Solid(8, 4, Color.FromRgb(10, 200, 10)));
        Equal(new SizeI(8, 4), box.Document.Size);
        box.Document.Width = 20;
        Equal(new SizeI(20, 4), box.Document.Size);
        Check(!box.Document.IsAutomatic);
        l.Transform.X = 5;
        l.Transform.ScaleX = 2;
        Equal(new RectF(5, 0, 16, 4), l.Transform.Bounds);
        l.Adjustments.Brightness = 0.1;
        Check(l.Adjustments.IsActive);
        box.Markers.Add(3.5, 1.5);
        box.ControlPanel.AddTimeRange(null, 0.5);
        string png = Path.Combine(dir, "out.png");
        box.Save(png);
        Check(new FileInfo(png).Length > 0);
        string lmb = Path.Combine(dir, "work.lmb");
        box.Document.Save(lmb);
        Equal(1, box.Document.Revision);
        using var other = MakeBox();
        var warnings = other.Document.Load(lmb);
        Equal(0, warnings.Count);
        Equal(new SizeI(20, 4), other.Document.Size);
        Equal(5.0, other.Layers[0].Transform.X);
        Equal(1, other.Markers.Count);
        Equal(new PointF(3.5, 1.5), other.Markers[0]);
        Equal(new TimeRange(null, 0.5), other.ControlPanel.GetTimeRange(0));
        Check(Throws<IOException>(() => other.Document.Load(Path.Combine(dir, "missing.lmb"))));
    }

    [Test("document description: layers from their sources, only the given parts change, back as JSON")]
    static void DocumentDescription()
    {
        string dir = Path.Combine(Path.GetTempPath(), "lmb_dotnet_description");
        Directory.CreateDirectory(dir);
        using (var source = MakeBox())
        {
            source.Layers.Add().SetImage(Solid(8, 4, Color.FromRgb(10, 200, 10)));
            source.Save(Path.Combine(dir, "a.png"));
        }
        using var box = MakeBox();
        var warnings = box.Document.LoadDescription(
            """{"document": {"name": "Card"}, "layers": [{"source": "a.png", "opacity": 0.5}, {"source": "gone.png"}]}""", dir);
        Equal(1, warnings.Count);
        Equal("Card", box.Document.Name);
        Equal(2, box.Layers.Count);
        Equal(0.5, box.Layers[0].Opacity);
        Equal(new SizeI(8, 4), box.Layers[0].Size);
        Check(box.Document.Description(dir).Contains("\"a.png\""));
        Check(Throws<FormatException>(() => box.Document.LoadDescription("[1,", dir)));
    }

    [Test("layer definitions (designers): file, group, text, placement, adjustments and style become layers")]
    static void LayerDefinitions()
    {
        string dir = Path.Combine(Path.GetTempPath(), "lmb_dotnet_definitions");
        Directory.CreateDirectory(dir);
        using (var source = MakeBox())
        {
            source.Layers.Add().SetImage(Solid(8, 4, Color.FromRgb(10, 200, 10)));
            source.Save(Path.Combine(dir, "a.png"));
        }
        var photo = new LayerDefinition { Source = "a.png", Name = "photo", Opacity = 0.75, X = 3, Brightness = 0.2, Tags = "x, y" };
        photo.Style.DropShadow.Enabled = true;
        photo.Style.DropShadow.Distance = 7;
        photo.Style.DropShadow.Color = System.Drawing.Color.FromArgb(255, 255, 0, 0);
        photo.Style.Bevel.Enabled = true;
        photo.Style.Bevel.Style = BevelStyle.Emboss;
        photo.Style.Bevel.GlossContour = "Gaussian";
        var group = new LayerDefinition { Kind = LayerKind.Group, Name = "g", BlendMode = BlendMode.Multiply };
        group.Children.Add(new LayerDefinition { Kind = LayerKind.Text, Text = "Hi \"you\"", FontSize = 20, Visible = false });
        string json = LayerDefinition.ToDescription(new[] { photo, group });
        using var box = MakeBox();
        var warnings = box.Document.LoadDescription(json, dir);
        Equal(0, warnings.Count);
        Equal(2, box.Layers.Count);
        Layer l = box.Layers[0];
        Equal("photo", l.Name);
        Equal(0.75, l.Opacity);
        Equal(3.0, l.Transform.X);
        Equal(0.2, l.Adjustments.Brightness);
        Check(l.HasTag("y"));
        LayerStyle st = l.Style;
        Check((bool)st.DropShadow["enabled"]!);
        Equal(7.0, (double)st.DropShadow["distance"]!);
        Equal(Color.FromRgb(255, 0, 0), (Color)st.DropShadow["color"]!);
        Equal("Emboss", (string)st.Bevel["style"]!);
        Check(!(bool)st.InnerShadow["enabled"]!);
        Layer g = box.Layers[1];
        Check(g.IsGroup);
        Equal(BlendMode.Multiply, g.BlendMode);
        Equal(1, g.Children.Count);
        Check(g.Children[0].IsText);
        Equal("Hi \"you\"", g.Children[0].TextSettings.Text);
        Check(!g.Children[0].Visible);
        Equal("{}", new LayerStyleDefinition().ToJson());
    }

    [Test("still hook: before (cancel all), the host's still from a thread; after sees both pictures")]
    static void StillHook()
    {
        using var box = MakeBox();
        Layer l = box.Layers.Add();
        if (!l.Load(Data("video", "noisy_static.mp4")))
            return; // (no FFmpeg)
        ulong id = 0;
        bool merge = false;
        Image? frame = null;
        box.BeforeStillEnhance += (_, e) =>
        {
            id = e.Id;
            merge = e.Runs(EnhanceStep.Merge);
            frame = e.Source;
            e.CancelAll();
        };
        box.ControlPanel.CurrentTime = 0.2;
        var end = DateTime.UtcNow.AddSeconds(5);
        while (id == 0 && DateTime.UtcNow < end)
        {
            box.Tick();
            Thread.Sleep(5);
        }
        Require(id != 0 && frame != null);
        Check(merge);
        var img = new Image(frame!.Width, frame.Height, (byte[])frame.Data.Clone());
        for (int i = 1; i < img.Data.Length; i += 4)
            img.Data[i] = 9;
        bool ok = false;
        var t = new Thread(() => ok = box.ControlPanel.ProvideStill(id, img));
        t.Start();
        t.Join();
        Check(ok);
        end = DateTime.UtcNow.AddSeconds(5);
        while (box.NeedsTick && DateTime.UtcNow < end)
        {
            box.Tick();
            Thread.Sleep(5);
        }
        Check(l.IsStillEnhanced);
        Equal((byte)9, l.Image!.Data[1]);
        // after: the frame and the built-in result, changeable
        using var box2 = MakeBox();
        Layer l2 = box2.Layers.Add();
        Require(l2.Load(Data("video", "noisy_static.mp4")));
        bool both = false;
        box2.StillEnhance += (_, e) =>
        {
            var src = e.Source;
            var res = e.Result;
            both = src != null && res != null && src.Width == res.Width;
            res!.Data[2] = 200;
            Check(e.SetResult(res));
        };
        box2.ControlPanel.CurrentTime = 0.2;
        end = DateTime.UtcNow.AddSeconds(10);
        while (box2.NeedsTick && DateTime.UtcNow < end)
        {
            box2.Tick();
            Thread.Sleep(5);
        }
        Check(both);
        Equal((byte)200, l2.Image!.Data[2]);
    }

    [Test("playback: an animation, time ranges, selection, events")]
    static void Playback()
    {
        using var box = MakeBox();
        Layer l = box.Layers.Add();
        Require(l.Load(Data("gif", "anim_keep.gif")), l.ErrorMessage);
        Check(l.IsMedia);
        Check(Math.Abs(box.ControlPanel.Duration - 0.6) < 1e-6);
        int plays = 0;
        box.Play += (_, _) => ++plays;
        box.BeforePause += (_, e) => e.Cancel = true;
        box.ControlPanel.Play();
        Check(box.ControlPanel.IsPlaying);
        box.ControlPanel.Pause(); // canceled
        Check(box.ControlPanel.IsPlaying);
        Equal(1, plays);
        box.ControlPanel.CurrentTime = 0.1;
        box.ControlPanel.MarkTimeRangeStart();
        box.ControlPanel.CurrentTime = 0.3;
        box.ControlPanel.MarkTimeRangeEnd();
        Equal(new TimeRange(0.1, 0.3), box.ControlPanel.GetTimeRange(0));
        Equal(0, box.ControlPanel.SelectedTimeRange);
    }

    [Test("editing: pixel lock, edit events, double click, grid and brush settings")]
    static void EditingHooks()
    {
        using var box = MakeBox(100, 100);
        Layer l = box.Layers.Add();
        l.SetImage(Solid(4, 4, Color.FromRgb(10, 20, 30)));
        var changes = new List<RectI>();
        box.LayerPixelsChange += (_, e) => changes.Add(e.Changed);
        using (PixelLock? px = l.LockPixels())
        {
            Require(px != null);
            px!.Pixels[0] = 0;
            px.Pixels[1] = 0;
            px.Pixels[2] = 255; // BGRA: red at (0, 0)
            px.MarkChanged(0, 0, 1, 1);
        }
        Equal(1, changes.Count);
        Equal(new RectI(0, 0, 1, 1), changes[0]);
        Check(l.PixelsModified);
        Equal(Color.FromRgb(255, 0, 0), box.Composite()!.PixelColor(0, 0));
        Image? snap = l.CopyRegion(new RectI(0, 0, 2, 2));
        Require(snap != null);
        l.EditLocked = true;
        Check(l.LockPixels() == null);
        l.EditLocked = false;
        // edit events
        box.Zoom.ZoomTo(10);
        box.Zoom.OffsetX = 0;
        box.Zoom.OffsetY = 0;
        box.Editing.Enabled = true;
        var edits = new List<EditEventArgs>();
        box.EditPress += (_, e) => edits.Add(e);
        Check(box.ProcessMousePress(25, 35, MouseButton.Left));
        box.ProcessMouseRelease(25, 35, MouseButton.Left);
        Equal(1, edits.Count);
        Equal(2, edits[0].X);
        Equal(3, edits[0].Y);
        box.DoubleClickAction = DoubleClickAction.Fit;
        Equal(DoubleClickAction.Fit, box.DoubleClickAction);
        box.Editing.PixelGrid = true;
        box.Editing.BrushRadius = 3;
        Equal(3.0, box.Editing.BrushRadius);
        box.Editing.SetBrushStamp(new byte[] { 0, 1, 0, 1, 1, 1, 0, 1, 0 }, 3, 3);
        box.Editing.SetBrushStamp(null);
    }

    [Test("overlays: a fill in image coordinates, the draw callback")]
    static void OverlaysAndPainter()
    {
        using var box = MakeBox(40, 30);
        box.Layers.Add().SetImage(Solid(4, 3, Color.FromRgb(100, 100, 100)));
        box.Zoom.ZoomTo(10);
        box.Zoom.OffsetX = 0;
        box.Zoom.OffsetY = 0;
        Overlay o = box.Overlays.Add();
        o.FillColor = Color.FromRgb(0, 0, 200);
        o.StrokeWidth = 0;
        o.SetPath(new VectorPath().AddRect(1, 1, 2, 1)); // widget 10 .. 30 x 10 .. 20
        Equal(Color.FromRgb(0, 0, 200), box.RenderToImage()!.PixelColor(20, 15));
        o.BlinkInterval = 0.5;
        Equal(0.5, o.BlinkInterval);
        o.RestartBlink();
        o.BlinkInterval = 0;
        int calls = 0;
        EventHandler<Painter> draw = (_, p) => { ++calls; p.Fill(new VectorPath().AddRect(0, 0, 5, 5), Color.FromRgb(1, 2, 3)); };
        box.Overlays.Draw += draw;
        Image v = box.RenderToImage()!;
        Equal(1, calls);
        Equal(Color.FromRgb(1, 2, 3), v.PixelColor(2, 2));
        box.Overlays.Draw -= draw;
        box.RenderToImage();
        Equal(1, calls);
        Check(box.Overlays.Remove(o));
        Equal(0, box.Overlays.Count);
    }

    [Test("hotkeys, docks, minimap, sync")]
    static void HotkeysDocksSync()
    {
        using var box = MakeBox();
        box.Layers.Add().SetImage(Solid(20, 10, Color.FromRgb(1, 1, 1)));
        Check(box.Hotkeys.ActionFor(Key.Plus) == HotkeyAction.ZoomIn);
        box.Hotkeys[HotkeyAction.ZoomIn] = new[] { new KeyCombo(Key.F2, Modifiers.Ctrl) };
        Equal(new KeyCombo(Key.F2, Modifiers.Ctrl), box.Hotkeys[HotkeyAction.ZoomIn][0]);
        Check(box.ProcessKeyPress(Key.F2, Modifiers.Ctrl));
        box.Docks.Left.Enabled = true;
        box.Docks.Left.Size = 50; // (240 by default: no room in 200 px, the pin would be ignored)
        box.Docks.Left.Mode = DockMode.Pinned;
        box.Tick();
        Check(box.Docks.FreeArea.X > 0);
        box.Docks.AllHidden = true;
        Check(box.Docks.AllHidden);
        box.Minimap.Visible = true;
        Check(box.Minimap.Visible);
        using var other = MakeBox();
        box.Sync.With(other);
        Equal(1, box.Sync.SyncedCount);
        box.Sync.Unsync();
        Equal(0, box.Sync.SyncedCount);
    }

    [Test("text: text layers, the caret in UTF-16 indexes, text input")]
    public static void TextLayers()
    {
        using var box = MakeBox();
        var keys = new List<Key>();
        var typed = "";
        box.EditKey += (_, e) => keys.Add(e.Key);
        box.EditText += (_, e) => typed += e.Value;
        Check(!box.ProcessTextInput("a"));
        box.Editing.TextInput = true;
        Check(box.Editing.TextInput);
        Check(box.ProcessKeyPress(Key.Left, Modifiers.Shift));
        Check(box.ProcessTextInput("Grüße 😀"));
        Check(keys.Count == 1 && keys[0] == Key.Left);
        Equal("Grüße 😀", typed);
        if (Fonts.Families.Count == 0)
            return; // (no system fonts)
        var l = box.Layers.Add();
        var s = new TextSettings { Text = "a😀b\ncd", Size = 30, Weight = 700, Align = TextAlign.Center, Color = Color.FromRgb(200, 0, 0) };
        l.SetText(s);
        Check(l.IsText);
        Check(l.TextSettings == s, "the settings come back");
        // UTF-16 indexes: the emoji is two units, the caret after it at index 3
        var afterEmoji = l.TextCaret(3);
        Check(afterEmoji.X > l.TextCaret(1).X);
        Equal(3, l.TextIndexAt(new PointF(afterEmoji.X + 0.1, afterEmoji.Y + afterEmoji.Height / 2)));
        Check(l.TextCaret(5).Y > l.TextCaret(0).Y);
        Equal(2, l.TextRangeRects(1, 6).Count);
        Equal(5, l.TextLineStart(6));
        Equal(4, l.TextLineEnd(0));
        l.SetText(s with { Text = "x" });
        Equal("x", l.TextSettings.Text);
        var g = box.Layers.AddGroup("g");
        Check(Throws<InvalidOperationException>(() => g.SetText(s)));
    }

    [Test("layer style: effects by name, colors, contours, patterns; drawn")]
    public static void LayerStyles()
    {
        using var box = MakeBox();
        box.Document.SetSize(120, 120);
        var l = box.Layers.Add();
        var img = new Image(120, 120);
        for (int y = 40; y < 80; ++y)
            for (int x = 40; x < 80; ++x)
                img.Data[(y * 120 + x) * 4] = img.Data[(y * 120 + x) * 4 + 1] = img.Data[(y * 120 + x) * 4 + 2] = img.Data[(y * 120 + x) * 4 + 3] = 255;
        l.SetImage(img);
        var s = new LayerStyle();
        Check(!(bool)s.Stroke["enabled"]!);
        s.Stroke["enabled"] = true;
        s.Stroke["size"] = 4.0;
        s.Stroke["color"] = Color.FromRgb(0, 0, 255);
        s.DropShadow["contour"] = new[] { (0.0, 0.0), (0.5, 1.0), (1.0, 0.0) };
        s.Bevel["style"] = "PillowEmboss";
        s.PatternOverlay["enabled"] = true;
        var pattern = new Image(2, 1);
        pattern.Data[3] = pattern.Data[7] = 255;
        pattern.Data[0] = 255;
        s.PatternOverlay.Node("fill")["pattern"] = pattern;
        Check(Throws<KeyNotFoundException>(() => s.Stroke["colour"] = 1.0));
        l.Style = s;
        var back = l.Style;
        Check((Color)back.Stroke["color"]! == Color.FromRgb(0, 0, 255));
        Equal(3, (((double, double)[])back.DropShadow["contour"]!).Length);
        Equal("PillowEmboss", (string)back.Bevel["style"]!);
        Equal(2, ((Image)back.PatternOverlay.Node("fill")["pattern"]!).Width);
        var c = box.Composite()!;
        Check(c.PixelColor(38, 60) == Color.FromRgb(0, 0, 255), "the stroke is drawn");
        box.Document.GlobalLightAngle = 45;
        Equal(45.0, box.Document.GlobalLightAngle);
        s.Stroke.Node("pattern")["pattern"] = "Bricks"; // a built-in pattern by name
        l.Style = s;
        Equal("Bricks", (string)l.Style.Stroke.Node("pattern")["pattern"]!);
        var decoded = Image.Load(Data("icc", "embedded_adobe.png"));
        Check(decoded != null && decoded.Width > 0 && decoded.Data.Length == decoded.Width * decoded.Height * 4, "an image file decoded");
        Check(Image.Load(Data("missing.png")) == null, "a missing file");
        // more of a kind: a second, red stroke with its own pattern, drawn above the blue one
        var thin = s.AddMore("stroke");
        thin["size"] = 2.0;
        thin["color"] = Color.FromRgb(255, 0, 0);
        thin.Node("pattern")["pattern"] = pattern;
        l.Style = s;
        var again = l.Style;
        Equal(1, again.MoreStrokes.Length);
        Equal(2.0, (double)again.MoreStrokes[0]["size"]!);
        Equal(2, ((Image)again.MoreStrokes[0].Node("pattern")["pattern"]!).Width);
        Check(box.Composite()!.PixelColor(39, 60) == Color.FromRgb(255, 0, 0), "the second stroke above the first");
        again.MoreStrokes = Array.Empty<StyleNode>();
        l.Style = again;
        Equal(0, l.Style.MoreStrokes.Length);
        Check(Throws<ArgumentException>(() => s.AddMore("satin")));
    }

    static bool Throws<TE>(Action a) where TE : Exception
    {
        try
        {
            a();
            return false;
        }
        catch (TE)
        {
            return true;
        }
    }
}
