// Layer styles (.NET): the style's JSON, read and written by field name.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json.Nodes;
using Lmb.Interop;

namespace Lmb;

/// <summary>A part of a layer style (lmb/layer_style.h) by setting name, as in the C++ fields:
/// <c>style.DropShadow["distance"] = 12.0</c>. Colors as <see cref="Color"/>, contours as (x, y) arrays,
/// gradients as (position, Color) arrays, patterns as <see cref="Image"/>, a built-in pattern's name ("Bricks") or null, enums as their names.</summary>
public class StyleNode
{
    /// <summary>The settings as JSON (lmb::layerStyleToJson): a live view, changes go into the style.</summary>
    public JsonObject Data { get; }
    internal StyleNode(JsonObject data) => Data = data;

    public IEnumerable<string> Names => Data.Select(p => p.Key);

    public object? this[string name]
    {
        get
        {
            if (!Data.TryGetPropertyValue(name, out var v))
                throw new KeyNotFoundException(name);
            return Out(name, v);
        }
        set
        {
            if (!Data.ContainsKey(name))
                throw new KeyNotFoundException(name);
            Data[name] = In(name, value);
        }
    }

    public StyleNode Node(string name) => Data[name] is JsonObject o ? new StyleNode(o) : throw new KeyNotFoundException(name);

    private static object? Out(string name, JsonNode? v)
    {
        switch (v)
        {
            case null: return null;
            case JsonObject o: return new StyleNode(o);
            case JsonArray a when name.StartsWith("more", StringComparison.Ordinal): // more of a kind: live nodes
                return a.OfType<JsonObject>().Select(x => new StyleNode(x)).ToArray();
            case JsonArray a when name is "contour" or "glossContour":
                return a.Select(p => (p![0]!.GetValue<double>(), p[1]!.GetValue<double>())).ToArray();
            case JsonArray a when name == "gradient":
                return a.Select(s => (s!["position"]!.GetValue<double>(), ParseColor(s["color"]!.GetValue<string>()))).ToArray();
            case JsonValue j when j.TryGetValue(out Image? img): return img; // (a pattern)
            case JsonValue j when j.TryGetValue(out string? s):
                return s.Length == 9 && s[0] == '#' ? ParseColor(s) : s;
            case JsonValue j when j.TryGetValue(out bool b): return b;
            case JsonValue j when j.TryGetValue(out double d): return d;
            default: return v.ToJsonString();
        }
    }

    private static JsonNode? In(string name, object? value) => value switch
    {
        null => null,
        StyleNode n => n.Data.DeepClone(),
        IEnumerable<StyleNode> list => new JsonArray(list.Select(n => (JsonNode)n.Data.DeepClone()).ToArray()),
        Color c => JsonValue.Create(string.Format(CultureInfo.InvariantCulture, "#{0:x2}{1:x2}{2:x2}{3:x2}", c.R, c.G, c.B, c.A)),
        (double, double)[] pts => new JsonArray(pts.Select(p => (JsonNode)new JsonArray(p.Item1, p.Item2)).ToArray()),
        (double, Color)[] stops => new JsonArray(stops.Select(s => (JsonNode)new JsonObject
        {
            ["position"] = s.Item1,
            ["color"] = In("color", s.Item2),
        }).ToArray()),
        Image img => JsonValue.Create(img), // (a pattern: numbered when the style is set)
        Enum e => JsonValue.Create(e.ToString()),
        bool b => JsonValue.Create(b),
        int i => JsonValue.Create((double)i),
        double d => JsonValue.Create(d),
        string s => JsonValue.Create(s),
        _ => throw new ArgumentException($"unsupported value for {name}"),
    };

    private static Color ParseColor(string s) => new(
        byte.Parse(s.AsSpan(1, 2), NumberStyles.HexNumber), byte.Parse(s.AsSpan(3, 2), NumberStyles.HexNumber),
        byte.Parse(s.AsSpan(5, 2), NumberStyles.HexNumber), s.Length >= 9 ? byte.Parse(s.AsSpan(7, 2), NumberStyles.HexNumber) : (byte)255);
}

/// <summary>Photoshop's layer effects for a layer: <c>var s = new LayerStyle(); s.Stroke["enabled"] = true; layer.Style = s;</c></summary>
public sealed unsafe class LayerStyle : StyleNode
{
    public LayerStyle() : base((JsonObject)JsonNode.Parse(Strings.Read((p, n) => Native.lmb_layer_style_default_json((byte*)p, n)))!) { }
    internal LayerStyle(JsonObject data) : base(data) { }

    /// <summary>The settings for dialogs: sections with fields (key, type, label, min, max, step, options),
    /// plus "contours" and "gradients" presets (lmb::layerStyleSchemaJson).</summary>
    public static JsonObject Schema => (JsonObject)JsonNode.Parse(Strings.Read((p, n) => Native.lmb_layer_style_schema_json((byte*)p, n)))!;

    public LayerStyle Copy()
    {
        var (json, patterns) = ToNative();
        var copy = (JsonObject)JsonNode.Parse(json)!;
        void Walk(JsonObject o)
        {
            foreach (var key in o.Select(p => p.Key).ToList())
                if (o[key] is JsonObject child)
                    Walk(child);
                else if (o[key] is JsonArray items)
                    foreach (var item in items.OfType<JsonObject>())
                        Walk(item);
                else if (key == "pattern" && o[key] is JsonValue v && v.TryGetValue(out double i))
                    o[key] = JsonValue.Create(patterns[(int)i]);
        }
        Walk(copy);
        return new LayerStyle(copy);
    }

    public bool Enabled { get => (bool)this["enabled"]!; set => this["enabled"] = value; }
    public double FillOpacity { get => (double)this["fillOpacity"]!; set => this["fillOpacity"] = value; }
    public bool LayerMaskHidesEffects { get => (bool)this["layerMaskHidesEffects"]!; set => this["layerMaskHidesEffects"] = value; }
    public StyleNode DropShadow => Node("dropShadow");
    public StyleNode InnerShadow => Node("innerShadow");
    public StyleNode OuterGlow => Node("outerGlow");
    public StyleNode InnerGlow => Node("innerGlow");
    public StyleNode Bevel => Node("bevel");
    public StyleNode Satin => Node("satin");
    public StyleNode ColorOverlay => Node("colorOverlay");
    public StyleNode GradientOverlay => Node("gradientOverlay");
    public StyleNode PatternOverlay => Node("patternOverlay");
    public StyleNode Stroke => Node("stroke");
    // more of a kind (drawn above the first, in order): live nodes; assign a list to remove or reorder
    public StyleNode[] MoreDropShadows { get => (StyleNode[])this["moreDropShadows"]!; set => this["moreDropShadows"] = value; }
    public StyleNode[] MoreInnerShadows { get => (StyleNode[])this["moreInnerShadows"]!; set => this["moreInnerShadows"] = value; }
    public StyleNode[] MoreColorOverlays { get => (StyleNode[])this["moreColorOverlays"]!; set => this["moreColorOverlays"] = value; }
    public StyleNode[] MoreGradientOverlays { get => (StyleNode[])this["moreGradientOverlays"]!; set => this["moreGradientOverlays"] = value; }
    public StyleNode[] MoreStrokes { get => (StyleNode[])this["moreStrokes"]!; set => this["moreStrokes"] = value; }

    private static readonly Dictionary<string, string> MoreLists = new()
    {
        ["dropShadow"] = "moreDropShadows", ["innerShadow"] = "moreInnerShadows", ["colorOverlay"] = "moreColorOverlays",
        ["gradientOverlay"] = "moreGradientOverlays", ["stroke"] = "moreStrokes",
    };

    /// <summary>Another effect of a kind ("dropShadow", "innerShadow", "colorOverlay", "gradientOverlay", "stroke"),
    /// drawn above the others: switched on, else the kind's defaults. The node is live.</summary>
    public StyleNode AddMore(string kind)
    {
        if (!MoreLists.TryGetValue(kind, out var list))
            throw new ArgumentException("AddMore: not a kind with more: " + kind);
        var item = (JsonObject)new LayerStyle().Data[kind]!.DeepClone();
        item["enabled"] = true;
        ((JsonArray)Data[list]!).Add(item);
        return new StyleNode(item);
    }

    // to the C API: patterns (Image values) become indexes into a list
    // (the Image values are swapped for their indexes while writing: JSON can't hold them)
    internal (string Json, List<Image> Patterns) ToNative()
    {
        var patterns = new List<Image>();
        var swapped = new List<(JsonObject Owner, Image Image)>();
        void Walk(JsonObject o)
        {
            foreach (var key in o.Select(p => p.Key).ToList())
                if (o[key] is JsonObject child)
                    Walk(child);
                else if (o[key] is JsonArray items)
                    foreach (var item in items.OfType<JsonObject>())
                        Walk(item);
                else if (key == "pattern" && o[key] is JsonValue v && v.TryGetValue(out Image? img) && img != null)
                {
                    swapped.Add((o, img));
                    o[key] = patterns.Count;
                    patterns.Add(img);
                }
        }
        Walk(Data);
        string json = Data.ToJsonString();
        foreach (var (owner, img) in swapped)
            owner["pattern"] = JsonValue.Create(img);
        return (json, patterns);
    }
}
