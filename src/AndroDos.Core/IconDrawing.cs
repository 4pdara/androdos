using System.Numerics;

namespace AndroDos.Core;

/// <summary>One layer of a drawn icon: a picture, a color over everything or a vector; Inset is the part of the size left empty at each edge.</summary>
public sealed record IconLayer(ApkPicture? Picture = null, uint? Color = null, VectorIcon? Vector = null, double Inset = 0);

/// <summary>An Android vector drawable: paths (SVG path data) in a viewport of Width x Height.</summary>
public sealed record VectorIcon(double Width, double Height, IReadOnlyList<VectorPath> Paths);

/// <param name="Fill">ARGB; a gradient is given as the mean of its colors.</param>
public sealed record VectorPath(string Data, uint? Fill, uint? Stroke, double StrokeWidth, bool EvenOdd, Matrix3x2 Transform);

/// <summary>Reads the drawables launcher icons are made of (adaptive-icon, vector, inset, layer-list, bitmap, shape) into layers.</summary>
internal sealed class IconDrawing(Func<uint, List<ApkPicture>> files, Func<uint, uint?> color, Func<uint, string?> text,
    Func<ApkPicture, bool> isPicture, Func<ApkPicture, byte[]?> read)
{
    private const int Drawable = 0x01010199, Src = 0x01010119, ColorOf = 0x010101a5, Inset = 0x010104b5, InsetLeft = 0x010101b7, Rotation = 0x01010326, ScaleX = 0x01010324, ScaleY = 0x01010325,
        PivotX = 0x010101b5, PivotY = 0x010101b6, TranslateX = 0x0101045a, TranslateY = 0x0101045b, ViewportWidth = 0x01010402, ViewportHeight = 0x01010403,
        FillColor = 0x01010404, PathData = 0x01010405, StrokeColor = 0x01010406, StrokeWidth = 0x01010407, FillType = 0x0101051e, FillAlpha = 0x010104cc,
        StrokeAlpha = 0x010104cb, StartColor = 0x0101019d, EndColor = 0x0101019e, CenterColor = 0x0101020b;
    private const int MaxPaths = 2000;

    public (List<IconLayer> Layers, bool Adaptive) Read(ApkPicture xml)
    {
        var layers = new List<IconLayer>();
        var adaptive = Read(xml, layers, 0, 0);
        return (layers, adaptive);
    }

    private bool Read(ApkPicture xml, List<IconLayer> layers, double inset, int depth)
    {
        if (depth > 5 || layers.Count > 20 || read(xml) is not { } data) return false;
        var elements = BinaryXml.Elements(data).ToList();
        if (elements.Count == 0) return false;
        var root = elements[0].Name;
        if (root == "vector")
        {
            if (Vector(elements) is { } vector) layers.Add(new(Vector: vector, Inset: inset));
            return false;
        }
        var from = inset;
        foreach (var (name, attributes, level) in elements)
        {
            var own = (Of(attributes, Inset) ?? Of(attributes, InsetLeft)) is { } edge && name == "inset" ? inset + Part(edge) : from;
            if (name == "monochrome") break; // a themed variant, not the icon
            if (name is "foreground" or "background") own = inset;
            from = own;
            if (name == "vector" && Vector(elements.SkipWhile(x => !ReferenceEquals(x.Attributes, attributes)).TakeWhile((x, i) => i == 0 || x.Depth > level).ToList()) is { } inline)
                layers.Add(new(Vector: inline, Inset: own));
            else if (name is "solid" or "color" && Color(Of(attributes, ColorOf)) is { } solid) layers.Add(new(Color: solid, Inset: own));
            else if (name == "gradient" && Mean(attributes) is { } mean) layers.Add(new(Color: mean, Inset: own));
            else if ((Of(attributes, Drawable) ?? (name == "bitmap" ? Of(attributes, Src) : null)) is { } drawable) Layer(drawable, layers, own, depth);
        }
        return root == "adaptive-icon";
    }

    private void Layer(BinaryXml.Attribute value, List<IconLayer> layers, double inset, int depth)
    {
        if (value.Type != 0x01) { if (Color(value) is { } plain) layers.Add(new(Color: plain, Inset: inset)); return; }
        var found = files(value.Value);
        if (found.FirstOrDefault(isPicture) is { } picture) layers.Add(new(Picture: picture, Inset: inset));
        else if (found.FirstOrDefault(x => x.Entry.EndsWith(".xml", StringComparison.Ordinal)) is { } xml && !xml.Entry.Contains("color", StringComparison.Ordinal)) Read(xml, layers, inset, depth + 1);
        else if (Color(value) is { } solid) layers.Add(new(Color: solid, Inset: inset));
    }

    private VectorIcon? Vector(List<(string Name, IReadOnlyList<BinaryXml.Attribute> Attributes, int Depth)> elements)
    {
        double width = Number(elements[0].Attributes, ViewportWidth, 0), height = Number(elements[0].Attributes, ViewportHeight, 0);
        if (width is not (> 0 and < 100000) || height is not (> 0 and < 100000)) return null;
        var groups = new Stack<(int Depth, Matrix3x2 Matrix)>();
        var paths = new List<VectorPath>();
        foreach (var (name, attributes, depth) in elements)
        {
            while (groups.Count > 0 && groups.Peek().Depth >= depth) groups.Pop();
            var matrix = groups.Count > 0 ? groups.Peek().Matrix : Matrix3x2.Identity;
            float Value(int id, double other) => (float)Number(attributes, id, other);
            if (name == "group")
            {
                var pivot = new Vector2(Value(PivotX, 0), Value(PivotY, 0));
                groups.Push((depth, Matrix3x2.CreateScale(Value(ScaleX, 1), Value(ScaleY, 1), pivot) * Matrix3x2.CreateRotation(Value(Rotation, 0) * MathF.PI / 180, pivot)
                    * Matrix3x2.CreateTranslation(Value(TranslateX, 0), Value(TranslateY, 0)) * matrix));
            }
            else if (name == "path" && Of(attributes, PathData) is { } data && (data.Text ?? (data.Type == 0x01 ? text(data.Value) : null)) is { } drawing && paths.Count < MaxPaths)
            {
                uint? fill = Alpha(Color(Of(attributes, FillColor)), Number(attributes, FillAlpha, 1)), stroke = Alpha(Color(Of(attributes, StrokeColor)), Number(attributes, StrokeAlpha, 1));
                if (fill is not null || stroke is not null)
                    paths.Add(new(drawing, fill, stroke, Number(attributes, StrokeWidth, 0), Of(attributes, FillType)?.Value == 1, matrix));
            }
        }
        return paths.Count > 0 ? new(width, height, paths) : null;
    }

    private uint? Color(BinaryXml.Attribute? value)
    {
        if (value is not { } x) return null;
        if (x.Type is >= 0x1c and <= 0x1f) return x.Value;
        if (x.Type != 0x01) return null; // a theme's color is not known here
        switch (x.Value) { case 0x0106000b: return 0xffffffff; case 0x0106000c: return 0xff000000; case 0x0106000d: return 0; }
        if (color(x.Value) is { } plain) return plain;
        // A gradient or a list of colors in a file.
        foreach (var file in files(x.Value).Where(f => f.Entry.EndsWith(".xml", StringComparison.Ordinal)))
            if (read(file) is { } data && Mean(BinaryXml.Elements(data).SelectMany(e => e.Attributes)) is { } mean) return mean;
        return null;
    }

    private uint? Mean(IEnumerable<BinaryXml.Attribute> attributes)
    {
        var colors = attributes.Where(x => x.Id is StartColor or CenterColor or EndColor or ColorOf)
            .Select(x => x.Type is >= 0x1c and <= 0x1f ? x.Value : x.Type == 0x01 ? color(x.Value) : null).OfType<uint>().ToList();
        if (colors.Count == 0) return null;
        uint result = 0;
        for (var shift = 0; shift < 32; shift += 8) result |= (uint)Math.Round(colors.Average(c => (c >> shift) & 0xff)) << shift;
        return result;
    }

    private static uint? Alpha(uint? color, double alpha) =>
        color is not { } c ? null : (uint)Math.Round((c >> 24) * Math.Clamp(alpha, 0, 1)) is var a && a == 0 ? null : a << 24 | c & 0xffffff;

    private static BinaryXml.Attribute? Of(IReadOnlyList<BinaryXml.Attribute> attributes, int id)
    {
        foreach (var x in attributes) if (x.Id == id) return x;
        return null;
    }

    private static double Number(IReadOnlyList<BinaryXml.Attribute> attributes, int id, double other) => Of(attributes, id) switch
    {
        { Type: 0x04 } x when float.IsFinite(BitConverter.UInt32BitsToSingle(x.Value)) => BitConverter.UInt32BitsToSingle(x.Value),
        { Type: 0x10 or 0x11 } x => (int)x.Value,
        _ => other
    };

    /// <summary>An inset (a fraction, or a dimension of an adaptive layer's 108 dp) as a part of the size.</summary>
    private static double Part(BinaryXml.Attribute x)
    {
        var number = (int)(x.Value & 0xffffff00) * (1.0 / 256) / (1L << new[] { 0, 7, 15, 23 }[x.Value >> 4 & 3]);
        return Math.Clamp(x.Type == 0x06 ? number : x.Type == 0x05 ? number / 108 : 0, 0, 0.45);
    }
}
