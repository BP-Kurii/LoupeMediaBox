// Layers as the designers set them (Visual Studio's property grid, XAML): a LayerDefinition is a
// layer's settings, not a layer. The controls turn their definitions into a description
// (Document.LoadDescription) when the form or window is built.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.ComponentModel.Design.Serialization;
using System.Globalization;
using System.Linq;
using System.Text;

namespace Lmb;

/// <summary>What a <see cref="LayerDefinition"/> makes.</summary>
public enum LayerKind
{
    /// <summary>A picture, video, audio, SVG or PDF page from <see cref="LayerDefinition.Source"/>.</summary>
    File = 0,
    /// <summary>A group of the <see cref="LayerDefinition.Children"/>.</summary>
    Group,
    /// <summary>A text layer (<see cref="LayerDefinition.Text"/> and the font settings).</summary>
    Text,
}

/// <summary>A layer as the designers set it: Visual Studio's collection editor, XAML. The control
/// builds the layers from these when the form is built (after InitializeComponent / EndInit) and
/// again whenever the list changes later. Sources are relative to the control's
/// LayerBaseDirectory (default: the application folder) or absolute.</summary>
[TypeConverter(typeof(LayerDefinitionConverter))]
public sealed class LayerDefinition
{
    private const string General = "Layer";
    private const string Placement = "Placement";
    private const string TextCategory = "Text";
    private const string Adjust = "Adjustments";

    [Category(General), Description("A picture, a group or a text."), DefaultValue(LayerKind.File)]
    public LayerKind Kind { get; set; } = LayerKind.File;

    [Category(General), Description("The layer's name."), DefaultValue("")]
    public string Name { get; set; } = "";

    [Category(General), Description("The file: a picture, video, audio, SVG or PDF; relative to the control's LayerBaseDirectory (default: the application folder) or absolute."),
     DefaultValue(""), Editor("System.Windows.Forms.Design.FileNameEditor, System.Design", "System.Drawing.Design.UITypeEditor, System.Drawing")]
    public string Source { get; set; } = "";

    [Category(General), Description("The page of a PDF or multi-page TIFF (0 = the first)."), DefaultValue(0)]
    public int Page { get; set; }

    [Category(General), Description("Shown or hidden."), DefaultValue(true)]
    public bool Visible { get; set; } = true;

    [Category(General), Description("0 (transparent) to 1."), DefaultValue(1.0)]
    public double Opacity { get; set; } = 1.0;

    [Category(General), Description("How the layer mixes with what is below it."), DefaultValue(BlendMode.Normal)]
    public BlendMode BlendMode { get; set; } = BlendMode.Normal;

    [Category(General), Description("What the blend mode mixes with: everything below, the group, or the layer right below."), DefaultValue(BlendScope.Global)]
    public BlendScope BlendScope { get; set; } = BlendScope.Global;

    [Category(General), Description("Tags, separated by commas (Layers.FindByTag)."), DefaultValue("")]
    public string Tags { get; set; } = "";

    [Category(General), Description("Video and audio: seconds before it starts on the timeline."), DefaultValue(0.0)]
    public double Delay { get; set; }

    [Category(General), Description("Video and audio: the layer's volume (0 to 100)."), DefaultValue(100.0)]
    public double Volume { get; set; } = 100.0;

    [Category(Placement), Description("Quarter turns of the picture."), DefaultValue(Rotation.None)]
    public Rotation Rotation { get; set; } = Rotation.None;

    [Category(Placement), Description("Moves the layer right (document pixels)."), DefaultValue(0.0)]
    public double X { get; set; }

    [Category(Placement), Description("Moves the layer down (document pixels)."), DefaultValue(0.0)]
    public double Y { get; set; }

    [Category(Placement), Description("Horizontal scale (1 = 100 %)."), DefaultValue(1.0)]
    public double ScaleX { get; set; } = 1.0;

    [Category(Placement), Description("Vertical scale (1 = 100 %)."), DefaultValue(1.0)]
    public double ScaleY { get; set; } = 1.0;

    [Category(Placement), Description("Turns the layer around its center (degrees, clockwise)."), DefaultValue(0.0)]
    public double Angle { get; set; }

    [Category(Placement), Description("Mirrors the layer left to right."), DefaultValue(false)]
    public bool FlipHorizontal { get; set; }

    [Category(Placement), Description("Mirrors the layer top to bottom."), DefaultValue(false)]
    public bool FlipVertical { get; set; }

    [Category(TextCategory), Description("The text of a text layer (new lines with \\n)."), DefaultValue("")]
    public string Text { get; set; } = "";

    [Category(TextCategory), Description("A CSS font family list (\"Noto Serif, serif\")."), DefaultValue("sans-serif")]
    public string FontFamily { get; set; } = "sans-serif";

    [Category(TextCategory), Description("The font size in pixels."), DefaultValue(32.0)]
    public double FontSize { get; set; } = 32.0;

    [Category(TextCategory), Description("100 to 900 (400 normal, 700 bold)."), DefaultValue(400)]
    public int FontWeight { get; set; } = 400;

    [Category(TextCategory), Description("Italic letters."), DefaultValue(false)]
    public bool Italic { get; set; }

    [Category(TextCategory), Description("Underlined letters."), DefaultValue(false)]
    public bool Underline { get; set; }

    [Category(TextCategory), Description("The text color."), DefaultValue(typeof(System.Drawing.Color), "255, 0, 0, 0")]
    public System.Drawing.Color TextColor { get; set; } = System.Drawing.Color.FromArgb(255, 0, 0, 0);

    [Category(TextCategory), Description("How the lines are aligned."), DefaultValue(TextAlign.Left)]
    public TextAlign TextAlign { get; set; } = TextAlign.Left;

    [Category(TextCategory), Description("> 0: lines wrap at this width (pixels)."), DefaultValue(0.0)]
    public double TextBoxWidth { get; set; }

    [Category(Adjust), Description("-1 to 1 (0: unchanged)."), DefaultValue(0.0)]
    public double Brightness { get; set; }

    [Category(Adjust), Description("0 to 4 (1: unchanged)."), DefaultValue(1.0)]
    public double Contrast { get; set; } = 1.0;

    [Category(Adjust), Description("0.1 to 10 (1: unchanged; above 1 brightens the shadows)."), DefaultValue(1.0)]
    public double Gamma { get; set; } = 1.0;

    [Category(Adjust), Description("0 (gray) to 4 (1: unchanged)."), DefaultValue(1.0)]
    public double Saturation { get; set; } = 1.0;

    [Category(Adjust), Description("Turns the hue (degrees)."), DefaultValue(0.0)]
    public double Hue { get; set; }

    [Category(Adjust), Description("0 to 5 (0: off)."), DefaultValue(0.0)]
    public double Sharpen { get; set; }

    [Category("Style"), Description("Shadows, glows, bevel, overlays and stroke, like Photoshop's Layer Style."),
     DesignerSerializationVisibility(DesignerSerializationVisibility.Content)]
    public LayerStyleDefinition Style { get => style; set => style = value ?? new(); }
    private LayerStyleDefinition style = new();

    [Category(General), Description("The layers of a group (Kind Group), bottom first."),
     DesignerSerializationVisibility(DesignerSerializationVisibility.Content)]
    public Collection<LayerDefinition> Children { get; } = new();

    public override string ToString()
    {
        string what = Kind switch
        {
            LayerKind.Group => "group",
            LayerKind.Text => "text",
            _ => string.IsNullOrEmpty(Source) ? "file" : System.IO.Path.GetFileName(Source),
        };
        return string.IsNullOrEmpty(Name) ? what : $"{Name} ({what})";
    }

    /// <summary>The layers as a description's "layers" array (bottom first).</summary>
    public static string ToJson(IEnumerable<LayerDefinition> layers)
    {
        var sb = new StringBuilder("[");
        bool first = true;
        foreach (LayerDefinition l in layers)
        {
            if (!first)
                sb.Append(", ");
            first = false;
            l.Append(sb);
        }
        return sb.Append(']').ToString();
    }

    /// <summary>A description of these layers ({"layers": [...]}) for Document.LoadDescription.</summary>
    public static string ToDescription(IEnumerable<LayerDefinition> layers) => "{\"layers\": " + ToJson(layers) + "}";

    private void Append(StringBuilder sb)
    {
        var w = new StyleJsonWriter();
        if (Kind == LayerKind.Group)
            w.Value("kind", "group");
        w.Value("name", Name ?? "");
        if (Kind == LayerKind.File && !string.IsNullOrEmpty(Source))
        {
            if (Page != 0)
            {
                w.Value("source.path", Source);
                w.Value("source.relative", Source);
                w.Value("source.page", Page);
            }
            else
                w.Value("source", Source);
        }
        if (Kind == LayerKind.Text)
        {
            w.Value("text.text", Text ?? "");
            w.Value("text.fontFamily", FontFamily ?? "sans-serif");
            w.Value("text.size", FontSize);
            w.Value("text.weight", FontWeight);
            w.Value("text.italic", Italic);
            w.Value("text.underline", Underline);
            w.Value("text.color", TextColor);
            w.Value("text.align", TextAlign.ToString());
            w.Value("text.boxWidth", TextBoxWidth);
        }
        if (!Visible)
            w.Value("visible", false);
        if (Opacity != 1.0)
            w.Value("opacity", Opacity);
        if (BlendMode != BlendMode.Normal)
            w.Value("blendMode", BlendMode.ToString());
        if (BlendScope != BlendScope.Global)
            w.Value("blendScope", BlendScope.ToString());
        string[] tags = (Tags ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (tags.Length > 0)
            w.Value("tags", tags);
        if (Kind != LayerKind.Group)
        {
            if (Delay != 0)
                w.Value("delay", Delay);
            if (Volume != 100)
                w.Value("volume", Volume);
            if (Rotation != Rotation.None)
                w.Value("rotation", (int)Rotation * 90);
            if (X != 0 || Y != 0 || ScaleX != 1 || ScaleY != 1 || Angle != 0 || FlipHorizontal || FlipVertical)
            {
                w.Value("transform.x", X);
                w.Value("transform.y", Y);
                w.Value("transform.scaleX", ScaleX);
                w.Value("transform.scaleY", ScaleY);
                w.Value("transform.angle", Angle);
                w.Value("transform.flipHorizontal", FlipHorizontal);
                w.Value("transform.flipVertical", FlipVertical);
            }
            if (Brightness != 0 || Contrast != 1 || Gamma != 1 || Saturation != 1 || Hue != 0 || Sharpen != 0)
            {
                w.Value("adjustments.brightness", Brightness);
                w.Value("adjustments.contrast", Contrast);
                w.Value("adjustments.gamma", Gamma);
                w.Value("adjustments.saturation", Saturation);
                w.Value("adjustments.hue", Hue);
                w.Value("adjustments.sharpen", Sharpen);
            }
            string style = Style.ToJson();
            if (style != "{}")
                w.Raw("style", style);
        }
        else
            w.Raw("children", ToJson(Children));
        sb.Append(w.ToString());
    }
}

/// <summary>Lets the Forms designer write <c>new LayerDefinition()</c> and then the changed properties.</summary>
public sealed class LayerDefinitionConverter : ExpandableObjectConverter
{
    public override bool CanConvertTo(ITypeDescriptorContext? context, Type? destinationType) =>
        destinationType == typeof(InstanceDescriptor) || base.CanConvertTo(context, destinationType);

    public override object? ConvertTo(ITypeDescriptorContext? context, CultureInfo? culture, object? value, Type destinationType)
    {
        if (destinationType == typeof(InstanceDescriptor) && value is LayerDefinition)
            return new InstanceDescriptor(typeof(LayerDefinition).GetConstructor(Type.EmptyTypes), null, false);
        return base.ConvertTo(context, culture, value, destinationType);
    }
}

/// <summary>The layer definitions of a control; <see cref="Changed"/> tells it to build the layers again.</summary>
public sealed class LayerDefinitionCollection : Collection<LayerDefinition>
{
    public event EventHandler? Changed;
    protected override void InsertItem(int index, LayerDefinition item) { base.InsertItem(index, item); Changed?.Invoke(this, EventArgs.Empty); }
    protected override void SetItem(int index, LayerDefinition item) { base.SetItem(index, item); Changed?.Invoke(this, EventArgs.Empty); }
    protected override void RemoveItem(int index) { base.RemoveItem(index); Changed?.Invoke(this, EventArgs.Empty); }
    protected override void ClearItems() { base.ClearItems(); Changed?.Invoke(this, EventArgs.Empty); }
}

/// <summary>Writes a JSON object from dotted paths ("transform.x"), the parents made on the way.</summary>
internal sealed class StyleJsonWriter
{
    private sealed class Node
    {
        public readonly List<(string Key, object Value)> Items = new();
        public Node Child(string key)
        {
            foreach (var (k, v) in Items)
                if (k == key && v is Node n)
                    return n;
            var c = new Node();
            Items.Add((key, c));
            return c;
        }
    }
    private sealed class RawJson
    {
        public readonly string Text;
        public RawJson(string text) => Text = text;
    }

    private readonly Node root = new();
    private string prefix = "";

    /// <summary>The following values go below this key (a style section).</summary>
    public void Begin(string section) => prefix = section + ".";
    public void End() => prefix = "";

    public void Value(string path, object value) => Put(prefix + path, value);
    public void Raw(string path, string json) => Put(prefix + path, new RawJson(json));

    private void Put(string path, object value)
    {
        string[] parts = path.Split('.');
        Node node = root;
        for (int i = 0; i < parts.Length - 1; ++i)
            node = node.Child(parts[i]);
        node.Items.Add((parts[^1], value));
    }

    public override string ToString()
    {
        var sb = new StringBuilder();
        Write(sb, root);
        return sb.ToString();
    }

    private static void Write(StringBuilder sb, Node node)
    {
        sb.Append('{');
        bool first = true;
        foreach (var (key, value) in node.Items)
        {
            if (!first)
                sb.Append(", ");
            first = false;
            String(sb, key);
            sb.Append(": ");
            WriteValue(sb, value);
        }
        sb.Append('}');
    }

    private static void WriteValue(StringBuilder sb, object value)
    {
        switch (value)
        {
            case Node n: Write(sb, n); break;
            case RawJson r: sb.Append(r.Text); break;
            case bool b: sb.Append(b ? "true" : "false"); break;
            case int i: sb.Append(i.ToString(CultureInfo.InvariantCulture)); break;
            case double d: sb.Append(double.IsFinite(d) ? d.ToString("R", CultureInfo.InvariantCulture) : "0"); break;
            case System.Drawing.Color c: String(sb, $"#{c.R:x2}{c.G:x2}{c.B:x2}{c.A:x2}"); break;
            case string[] list:
                sb.Append('[');
                for (int k = 0; k < list.Length; ++k)
                {
                    if (k > 0)
                        sb.Append(", ");
                    String(sb, list[k]);
                }
                sb.Append(']');
                break;
            default: String(sb, Convert.ToString(value, CultureInfo.InvariantCulture) ?? ""); break;
        }
    }

    private static void String(StringBuilder sb, string s)
    {
        sb.Append('"');
        foreach (char ch in s)
        {
            switch (ch)
            {
                case '"': sb.Append("\\\""); break;
                case '\\': sb.Append("\\\\"); break;
                case '\n': sb.Append("\\n"); break;
                case '\r': sb.Append("\\r"); break;
                case '\t': sb.Append("\\t"); break;
                default:
                    if (ch < 0x20)
                        sb.Append("\\u").Append(((int)ch).ToString("x4", CultureInfo.InvariantCulture));
                    else
                        sb.Append(ch);
                    break;
            }
        }
        sb.Append('"');
    }
}

/// <summary>What the controls do with their designer content (DocumentFile, LayerDefinitions,
/// LayerBaseDirectory) when the form is built.</summary>
public static class DesignerContent
{
    /// <summary>The folder relative sources are in: <paramref name="directory"/> (relative to the
    /// application folder), or the application folder itself.</summary>
    public static string BaseDirectory(string? directory) =>
        string.IsNullOrEmpty(directory) ? AppContext.BaseDirectory
        : System.IO.Path.IsPathRooted(directory) ? directory : System.IO.Path.Combine(AppContext.BaseDirectory, directory);

    /// <summary>Loads the document file (a .lmb, or a description in a .json file) and then the
    /// layer definitions (replacing the layers) into the box. Returns the warnings (missing
    /// sources, unreadable files); never throws for a file.</summary>
    public static IReadOnlyList<string> Apply(LoupeMediaBox box, string? documentFile, IReadOnlyCollection<LayerDefinition> layers,
                                              string? baseDirectory)
    {
        var warnings = new List<string>();
        string dir = BaseDirectory(baseDirectory);
        if (!string.IsNullOrEmpty(documentFile))
        {
            string path = System.IO.Path.IsPathRooted(documentFile) ? documentFile : System.IO.Path.Combine(dir, documentFile);
            try
            {
                if (string.Equals(System.IO.Path.GetExtension(path), ".json", StringComparison.OrdinalIgnoreCase))
                    warnings.AddRange(box.Document.LoadDescription(System.IO.File.ReadAllText(path),
                                                                   System.IO.Path.GetDirectoryName(System.IO.Path.GetFullPath(path))));
                else
                    warnings.AddRange(box.Document.Load(path));
            }
            catch (Exception e) when (e is System.IO.IOException or FormatException or UnauthorizedAccessException)
            {
                warnings.Add(e.Message);
            }
        }
        if (layers.Count > 0)
            warnings.AddRange(box.Document.LoadDescription(LayerDefinition.ToDescription(layers), dir));
        return warnings;
    }
}
