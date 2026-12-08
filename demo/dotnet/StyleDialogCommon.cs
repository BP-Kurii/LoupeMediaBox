// The image editor's "Layer Style" dialog, the part all three toolkits share: the library's
// schema (LayerStyle.Schema) and the values by path as JSON (get / set on the core).

using System.Globalization;
using System.Text.Json.Nodes;

namespace Lmb.Demo;

/// <summary>One entry of the dialog's list: a schema section, or an added effect of a kind ("Drop Shadow 2":
/// prefix "moreDropShadows.0", index 0); prefix + "." + field key = the path.</summary>
public sealed record StyleEntry(string Label, string Prefix, JsonObject Section, int Index)
{
    public bool CanAdd => ((string?)Section["more"] ?? "").Length > 0;
    public bool CanRemove => Index >= 0;
    public string Kind => (string)Section["key"]!;
}

public sealed class StyleModel
{
    public StyleModel(Func<string, JsonNode?> get, Func<string, JsonNode?, bool> set, Func<string, string, bool> loadPattern,
                      Func<IEnumerable<StyleEntry>>? entries = null, Func<string, bool>? addMore = null, Func<string, int, bool>? removeMore = null)
    {
        Get = get;
        Set = set;
        LoadPattern = loadPattern;
        Schema = LayerStyle.Schema;
        this.entries = entries;
        AddMore = addMore ?? (_ => false);
        RemoveMore = removeMore ?? ((_, _) => false);
    }

    private readonly Func<IEnumerable<StyleEntry>>? entries;
    /// <summary>The list's entries (the sections, plus the added effects of a kind).</summary>
    public List<StyleEntry> Entries => entries?.Invoke().ToList() ?? Sections.Select(s => new StyleEntry((string)s["label"]!, (string)s["key"]!, s, -1)).ToList();
    /// <summary>"Add another" of a kind (section key) / "Remove" an added one (kind, index).</summary>
    public Func<string, bool> AddMore { get; }
    public Func<string, int, bool> RemoveMore { get; }

    public static string PathOf(StyleEntry entry, JsonObject field)
    {
        string key = (string)field["key"]!;
        return entry.Prefix.Length == 0 ? key : entry.Prefix + "." + key;
    }
    public bool IsOn(StyleEntry entry) => entry.Prefix.Length > 0 && Get(entry.Prefix + ".enabled")?.GetValue<bool>() == true;
    /// <summary>The row to show after "Add another" (the kind's last) or "Remove" (the one before).</summary>
    public int AfterMore(StyleEntry entry, bool added, int row) =>
        added ? Entries.FindLastIndex(e => e.Kind == entry.Kind) : row - 1;
    /// <summary>"Add another" / "Remove" for the entry in `row`: the row to show then, or -1 (nothing changed).</summary>
    public int More(StyleEntry entry, bool add, int row) =>
        (add ? AddMore(entry.Kind) : entry.CanRemove && RemoveMore(entry.Kind, entry.Index)) ? AfterMore(entry, add, row) : -1;

    public Func<string, JsonNode?> Get { get; }
    public Func<string, JsonNode?, bool> Set { get; }
    /// <summary>A pattern field from an image file (path, file).</summary>
    public Func<string, string, bool> LoadPattern { get; }

    // the pattern combos' last two entries: "Own image" (a picture of the host) and "Load image..."
    public static readonly JsonNode OwnImage = JsonValue.Create("(own image)")!, LoadImage = JsonValue.Create("(load image)")!;
    public const string ImageFiles = "*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.psd";
    public JsonObject Schema { get; }
    public IEnumerable<JsonObject> Sections => Schema["sections"]!.AsArray().Select(s => (JsonObject)s!);


    // a combo field's entries: (names, JSON values)
    // (pattern fields: the built-in patterns by name, or none = null)
    public (List<string> Names, List<JsonNode?> Values) Presets(JsonObject field)
    {
        string type = (string)field["type"]!;
        if (type == "enum" || type == "pattern")
        {
            var opts = field["options"]!.AsArray().Select(o => (string)o!).ToList();
            var values = opts.Select(o => (JsonNode?)JsonValue.Create(o)).ToList();
            if (type == "pattern")
            {
                opts.Insert(0, "None");
                values.Insert(0, null);
                opts.AddRange(new[] { "Own image", "Load image..." });
                values.AddRange(new[] { OwnImage, LoadImage });
            }
            return (opts, values);
        }
        var group = Schema[type == "contour" ? "contours" : "gradients"]!.AsObject();
        return (group.Select(p => p.Key).ToList(), group.Select(p => (JsonNode?)p.Value!.DeepClone()).ToList());
    }

    public static int IndexOf(List<JsonNode?> values, JsonNode? v)
    {
        if (v is JsonValue j && j.TryGetValue(out Lmb.Image? _))
            return values.IndexOf(OwnImage);
        string text = v?.ToJsonString() ?? "null";
        return values.FindIndex(x => (x?.ToJsonString() ?? "null") == text);
    }


    public static string Number(double v) => v.ToString("0.##", CultureInfo.InvariantCulture);

    public static bool ParseNumber(string text, JsonObject field, out double v)
    {
        if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out v))
            return false;
        v = Math.Clamp(v, (double)field["min"]!, (double)field["max"]!);
        return true;
    }

    public static bool ValidColor(string s) => s.Length == 9 && s[0] == '#' && s.Skip(1).All(Uri.IsHexDigit);

    // "#rrggbbaa" <-> {r, g, b, a} (for the color pickers)
    public static byte[] Rgba(string? s) => ValidColor(s ?? "")
        ? Enumerable.Range(0, 4).Select(i => byte.Parse(s!.AsSpan(1 + 2 * i, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture)).ToArray()
        : new byte[] { 0, 0, 0, 255 };
    public static string Hex(IReadOnlyList<byte> c) => $"#{c[0]:x2}{c[1]:x2}{c[2]:x2}{c[3]:x2}";
}
