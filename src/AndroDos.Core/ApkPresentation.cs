using System.IO.Compression;

namespace AndroDos.Core;

/// <summary>A picture inside an APK file.</summary>
public sealed record ApkPicture(string File, string Entry);

/// <summary>
/// The name and icon an app gives itself: its manifest's application label and icon, looked up in its compiled
/// resource tables (resources.arsc) as Android does, those of its splits included (a bundle keeps its sharp
/// icons and its Hebrew there). For showing only: nothing is decided by it, and anything unexpected in the
/// files gives no name or no icon.
/// </summary>
/// <param name="Label">The app's name in the language of AndroDos when it has one, else its default.</param>
/// <param name="Icons">Pictures of the icon (PNG, WebP or JPEG), the sharpest first.</param>
/// <param name="Drawn">The icon's drawn form (adaptive, vector), when it has one: its layers, back to front. The only form of
/// many new apps, and the other choice when the pictures are WebP and this Windows has no WebP decoder.</param>
/// <param name="Adaptive">Whether the layers are an adaptive icon's: 108 dp, of which the middle 72 dp are shown.</param>
public sealed record ApkPresentation(string? Label, IReadOnlyList<ApkPicture> Icons, IReadOnlyList<IconLayer> Drawn, bool Adaptive)
{
    private const int LabelId = 0x01010001, IconId = 0x01010002, RoundIconId = 0x0101052c;
    private const int MaxTable = 128 * 1024 * 1024, MaxXml = 8 * 1024 * 1024;
    private static readonly ApkPresentation None = new(null, [], [], false);

    public static ApkPresentation Read(string apk, IEnumerable<string>? splits = null)
    {
        var zips = new List<(string File, ZipArchive Zip)>();
        try
        {
            zips.Add((apk, ZipFile.OpenRead(apk)));
            var table = new Table();
            table.Add(Bytes(zips[0].Zip, "resources.arsc", MaxTable), apk);
            foreach (var split in splits ?? [])
            {
                zips.Add((split, ZipFile.OpenRead(split)));
                if (zips[^1].Zip.GetEntry("resources.arsc") is not null) table.Add(Bytes(zips[^1].Zip, "resources.arsc", MaxTable), split);
            }
            ZipArchive Of(ApkPicture x) => zips.First(z => z.File == x.File).Zip;
            bool Exists(ApkPicture x) => Of(x).GetEntry(x.Entry) is not null;
            var application = BinaryXml.Elements(Bytes(zips[0].Zip, "AndroidManifest.xml", MaxXml)).First(x => x.Name == "application").Attributes;
            BinaryXml.Attribute? Find(int id) => application.Where(x => x.Id == id).Select(x => (BinaryXml.Attribute?)x).FirstOrDefault();
            var label = Find(LabelId) is { } stated ? stated.Text ?? (stated.Type == 0x01 ? table.Text(stated.Value) : null) : null;
            label = label is null ? null : new string(label.Where(c => !char.IsControl(c)).ToArray()).Trim();
            if (label is { Length: 0 or > 120 }) label = null;
            foreach (var id in new[] { IconId, RoundIconId })
            {
                if (Find(id) is not { Type: 0x01 } icon) continue;
                var files = table.Files(icon.Value).Where(Exists).ToList();
                var pictures = files.Where(x => IsPicture(x, Of(x))).ToList();
                var drawing = new IconDrawing(table.Files, table.Color, table.Text, x => Exists(x) && IsPicture(x, Of(x)), x => Exists(x) ? Bytes(Of(x), x.Entry, MaxXml) : null);
                foreach (var xml in files.Where(x => x.Entry.EndsWith(".xml", StringComparison.Ordinal)))
                    if (drawing.Read(xml) is { Layers.Count: > 0 } drawn) return new(label, pictures, drawn.Layers, drawn.Adaptive);
                if (pictures.Count > 0) return new(label, pictures, [], false);
            }
            return new(label, [], [], false);
        }
        catch (Exception e) when (e is InvalidDataException or IOException or UnauthorizedAccessException or InvalidOperationException or OverflowException
                                      or IndexOutOfRangeException or ArgumentException or KeyNotFoundException or NotSupportedException) { return None; }
        finally { foreach (var (_, zip) in zips) zip.Dispose(); }
    }

    /// <summary>The addresses that the app's screens take from a browser (VIEW and BROWSABLE), the web's too: one for each intent
    /// filter and scheme. As Android, a filter's schemes and hosts go together in every way. Empty when the files cannot be read.</summary>
    public static IReadOnlyList<AppLink> Links(string apk, IEnumerable<string>? splits = null)
    {
        const int nameId = 0x01010003, schemeId = 0x01010027, hostId = 0x01010028;
        try
        {
            Table? table = null;
            string? Named(uint id)  // most manifests have the text itself
            {
                if (table is null)
                {
                    table = new Table();
                    foreach (var file in new[] { apk }.Concat(splits ?? []))
                    {
                        using var zip = ZipFile.OpenRead(file);
                        if (zip.GetEntry("resources.arsc") is not null) table.Add(Bytes(zip, "resources.arsc", MaxTable), file);
                    }
                }
                return table.Text(id);
            }
            var links = new List<AppLink>();
            HashSet<string> says = [], schemes = [], hosts = [];
            void End()
            {
                if (says.Contains("android.intent.action.VIEW") && says.Contains("android.intent.category.BROWSABLE"))
                    links.AddRange(schemes.Select(x => new AppLink(x.ToLowerInvariant(), hosts.ToList())));
                says = []; schemes = []; hosts = [];
            }
            var activity = false;
            foreach (var (name, attributes, depth) in BinaryXml.Elements(ApkFiles.ManifestBytes(apk)))
            {
                string? Value(int id)
                {
                    foreach (var x in attributes)
                        if (x.Id == id) return x.Text ?? (x.Type == 0x01 ? Named(x.Value) : null);
                    return null;
                }
                if (depth <= 4) End();
                if (depth == 3) activity = name is "activity" or "activity-alias";
                if (depth != 5 || !activity) continue;
                if (name is "action" or "category") says.Add(Value(nameId) ?? "");
                if (name != "data") continue;
                if (Value(schemeId) is { Length: > 0 } scheme) schemes.Add(scheme);
                if (Value(hostId) is { Length: > 0 } host) hosts.Add(host);
            }
            End();
            return links;
        }
        catch (Exception e) when (e is InvalidDataException or IOException or UnauthorizedAccessException or InvalidOperationException or OverflowException
                                      or IndexOutOfRangeException or ArgumentException or KeyNotFoundException or NotSupportedException) { return []; }
    }

    /// <summary>Whether the APK's own resources have anything in a language ("he"). False when it has none or cannot be read.</summary>
    public static bool HasLanguage(string apk, string language)
    {
        try
        {
            using var zip = ZipFile.OpenRead(apk);
            if (zip.GetEntry("resources.arsc") is null) return false;
            var table = new Table();
            table.Add(Bytes(zip, "resources.arsc", MaxTable), apk);
            return table.Languages().Any(x => AppBundles.Language(x) == AppBundles.Language(language));
        }
        catch (Exception e) when (e is InvalidDataException or IOException or UnauthorizedAccessException or OverflowException
                                      or IndexOutOfRangeException or ArgumentException or NotSupportedException) { return false; }
    }

    /// <summary>
    /// Whether a library name is only an installation file's name ("VLC-Android-3.7.0-x86_64"): one word
    /// that holds the app's package, its version or a processor's name. A name a person wrote is not one.
    /// </summary>
    public static bool IsFileName(string name, ApkIdentity identity)
    {
        name = System.Text.RegularExpressions.Regex.Replace(name.Trim(), @"\s*\(\d+\)\z", "");
        if (name.Length == 0 || name.Any(char.IsWhiteSpace)) return false;
        bool Holds(string? part) => !string.IsNullOrEmpty(part) && name.Contains(part, StringComparison.OrdinalIgnoreCase);
        return Holds(identity.Package) || (identity.VersionName is { Length: >= 3 } && Holds(identity.VersionName)) || Holds("_" + identity.VersionCode)
            || new[] { "x86_64", "arm64", "armeabi", "-release", "-universal", "_universal" }.Any(Holds);
    }

    private static byte[] Bytes(ZipArchive zip, string name, int limit)
    {
        var entry = zip.GetEntry(name);
        if (entry is null || entry.Length > limit) throw new InvalidDataException("Missing or oversized " + name);
        var buffer = new byte[entry.Length];
        using var stream = entry.Open();
        stream.ReadExactly(buffer);
        return buffer;
    }

    /// <summary>A picture by its name; where a shrinker took the ending away ("res/ima", as in Chrome), by its first bytes.</summary>
    private static bool IsPicture(ApkPicture x, ZipArchive zip)
    {
        if (x.Entry.EndsWith(".9.png", StringComparison.OrdinalIgnoreCase)) return false;
        if (new[] { ".png", ".webp", ".jpg", ".jpeg" }.Any(end => x.Entry.EndsWith(end, StringComparison.OrdinalIgnoreCase))) return true;
        if (x.Entry[(x.Entry.LastIndexOf('/') + 1)..].Contains('.') || zip.GetEntry(x.Entry) is not { Length: >= 12 } entry) return false;
        Span<byte> start = stackalloc byte[12];
        using (var stream = entry.Open()) stream.ReadExactly(start);
        return start.StartsWith((ReadOnlySpan<byte>)[0x89, 0x50, 0x4e, 0x47]) || start.StartsWith((ReadOnlySpan<byte>)[0xff, 0xd8, 0xff])
            || start.StartsWith("RIFF"u8) && start[8..].SequenceEqual("WEBP"u8);
    }

    /// <summary>The resource tables of an app's APKs: the values of a resource ID in each configuration that has it.</summary>
    private sealed class Table
    {
        private readonly List<(byte[] Data, string File, int Strings, int Package, int Type, int Offset)> types = [];

        public void Add(byte[] data, string file)
        {
            if (BinaryXml.U16(data, 0) != 0x0002) throw new InvalidDataException("Not a resource table.");
            var strings = BinaryXml.U16(data, 2);
            Chunks(data, strings, data.Length, (type, offset, header, size) =>
            {
                if (type != 0x0200) return;
                var package = (int)BinaryXml.U32(data, offset + 8);
                Chunks(data, offset + header, offset + size, (inner, at, _, _) => { if (inner == 0x0201) types.Add((data, file, strings, package, data[at + 8], at)); });
            });
        }

        private static void Chunks(byte[] data, int from, int end, Action<int, int, int, int> visit)
        {
            for (var offset = from; offset + 8 <= end;)
            {
                int header = BinaryXml.U16(data, offset + 2), size = checked((int)BinaryXml.U32(data, offset + 4));
                if (header < 8 || size < header || offset + size > end) throw new InvalidDataException("Invalid resource table chunk.");
                visit(BinaryXml.U16(data, offset), offset, header, size);
                offset += size;
            }
        }

        private readonly record struct Found(byte Type, uint Value, string Language, int Density, byte[] Data, string File, int Strings)
        {
            public string Text => BinaryXml.PoolString(Data, Strings, checked((int)Value));
        }

        /// <summary>The language of a type's configuration: two letters, three packed in two bytes, or none.</summary>
        private static string Language(byte[] data, int at)
        {
            byte a = data[at + 28], b = data[at + 29];
            if (a == 0) return "";
            return a < 0x80 ? $"{(char)a}{(char)b}"
                : $"{(char)('a' + (b & 0x1f))}{(char)('a' + ((b & 0xe0) >> 5 | (a & 3) << 3))}{(char)('a' + ((a & 0x7c) >> 2))}";
        }

        public IEnumerable<string> Languages() => types.Select(x => Language(x.Data, x.Offset)).Where(x => x.Length > 0).Distinct();

        private IEnumerable<Found> Values(uint id, int depth = 0)
        {
            int package = (int)(id >> 24), kind = (int)(id >> 16 & 0xff), index = (int)(id & 0xffff);
            foreach (var (data, file, strings, _, _, at) in types.Where(x => x.Package == package && x.Type == kind))
            {
                int header = BinaryXml.U16(data, at + 2), flags = data[at + 9], count = (int)BinaryXml.U32(data, at + 12), start = at + (int)BinaryXml.U32(data, at + 16);
                long entry = -1;
                if ((flags & 1) != 0) // sparse: (index, offset / 4) pairs
                {
                    for (var i = 0; i < count; i++)
                        if (BinaryXml.U16(data, at + header + i * 4) == index) { entry = BinaryXml.U16(data, at + header + i * 4 + 2) * 4L; break; }
                }
                else if (index < count)
                {
                    if ((flags & 2) != 0) { var small = BinaryXml.U16(data, at + header + index * 2); entry = small == 0xffff ? -1 : small * 4L; }
                    else { var offset = BinaryXml.U32(data, at + header + index * 4); entry = offset == 0xffffffff ? -1 : offset; }
                }
                if (entry < 0) continue;
                var position = checked((int)(start + entry));
                var entryFlags = BinaryXml.U16(data, position + 2);
                byte type; uint value;
                if ((entryFlags & 8) != 0) (type, value) = ((byte)(entryFlags >> 8), BinaryXml.U32(data, position + 4)); // compact
                else if ((entryFlags & 1) != 0) continue; // a bag (style, array): not a name or a picture
                else
                {
                    var body = position + BinaryXml.U16(data, position);
                    (type, value) = (data[body + 3], BinaryXml.U32(data, body + 4));
                }
                var config = at + 20;
                var language = Language(data, at);
                if (type == 0x01) { if (value != id && depth < 6) foreach (var next in Values(value, depth + 1)) yield return next; }
                else yield return new(type, value, language, BinaryXml.U16(data, config + 14), data, file, strings);
            }
        }

        public string? Text(uint id)
        {
            var found = Values(id).Where(x => x.Type == 0x03).ToList();
            // "" is the app's default, in most apps English.
            foreach (var language in UiLanguages.Current switch { UiLanguage.Hebrew => new[] { "iw", "he", "", "en" }, UiLanguage.French => ["fr", "", "en"], _ => ["en", "", "iw"] })
                if (found.Where(x => x.Language == language).Select(x => (Found?)x).FirstOrDefault() is { } value) return value.Text;
            return found.Count > 0 ? found[0].Text : null;
        }

        /// <summary>Files of a drawable or mipmap: the densest first; "any density" (vector and adaptive) last.</summary>
        public List<ApkPicture> Files(uint id) => Values(id).Where(x => x.Type == 0x03)
            .OrderByDescending(x => x.Density is 0xfffe or 0xffff ? 1 : x.Density == 0 ? 160 : x.Density).Select(x => new ApkPicture(x.File, x.Text)).Distinct().ToList();

        public uint? Color(uint id) => Values(id).Where(x => x.Type is >= 0x1c and <= 0x1f).Select(x => (uint?)x.Value).FirstOrDefault();
    }
}
