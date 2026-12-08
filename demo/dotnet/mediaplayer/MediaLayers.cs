// The media player's "Layers" list, the part all three toolkits share: more files at once,
// each a layer with a start delay (the timeline is as long as the latest end: delay +
// duration of each layer). The list shows the top layer first.

using System.Globalization;

namespace Lmb.Demo.MediaPlayer;

public sealed class MediaLayers
{
    private readonly LoupeMediaBox box;
    private readonly Action<Layer> prepare;

    /// <param name="prepare">called for each loaded layer (the player's effects)</param>
    public MediaLayers(LoupeMediaBox box, Action<Layer> prepare)
    {
        this.box = box;
        this.prepare = prepare;
    }

    public int Count => box.Layers.Count;

    /// <summary>The list's texts, top layer first ("name  (+1.5 s)  [hidden]").</summary>
    public List<string> Items() => Enumerable.Range(0, Count).Reverse().Select(i => Text(box.Layers[i])).ToList();

    public static string Text(Layer l) =>
        l.Name + (l.Delay > 0 ? string.Format(CultureInfo.InvariantCulture, "  (+{0:0.0} s)", l.Delay) : "") + (l.Visible ? "" : "  [hidden]");

    /// <summary>The layer in list row `row`, or null.</summary>
    public Layer? At(int row) => row >= 0 && row < Count ? box.Layers[Count - 1 - row] : null;

    /// <summary>Each file as a new top layer; true when one was added (the list row 0 is then the last one).</summary>
    public bool Add(IEnumerable<string> files)
    {
        bool any = false;
        foreach (var f in files)
        {
            var l = box.Layers.Add();
            l.Name = System.IO.Path.GetFileName(f);
            if (l.Load(f))
                prepare(l);
            any = true;
        }
        return any;
    }

    public void Remove(int row)
    {
        if (row >= 0 && row < Count)
            box.Layers.Remove(Count - 1 - row);
    }

    /// <summary>A delay as typed (seconds, invariant or local decimal point); false when it isn't one.</summary>
    public static bool ParseDelay(string text, out double d) =>
        (double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out d) || double.TryParse(text, NumberStyles.Float, CultureInfo.CurrentCulture, out d)) && d >= 0;
}
