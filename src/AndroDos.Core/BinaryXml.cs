using System.Buffers.Binary;
using System.Text;

namespace AndroDos.Core;

/// <summary>
/// Reads the identity attributes from a compiled (binary) AndroidManifest.xml:
/// package, versionCode(+Major), versionName, minSdkVersion,
/// targetSdkVersion and the requested permissions (uses-permission and
/// uses-permission-sdk-23 names). Android attributes are matched by resource ID, as the
/// platform does, so obfuscated attribute names cannot spoof them.
/// </summary>
public static class BinaryXml
{
    /// <param name="Permissions">Requested permission names. An entry limited by android:maxSdkVersion below
    /// the platform level given to ReadManifest is not requested on that platform and is left out.</param>
    /// <param name="Split">The manifest's split attribute: empty for a base APK, the split name for a split APK
    /// (config.x86_64, config.xhdpi, config.he, a feature module's name, feature.config.x86_64).</param>
    /// <param name="ConfigForSplit">The configForSplit attribute: the feature split a configuration split belongs to.</param>
    /// <param name="SplitRequired">isSplitRequired: the base APK does not work without split APKs.</param>
    /// <param name="RequiredSplitTypes">requiredSplitTypes ("base__abi,base__density"): kinds of splits that must be there.</param>
    /// <param name="SplitTypes">splitTypes: the kinds a split APK answers.</param>
    public sealed record ManifestFacts(string Package, long VersionCode, string VersionName, int MinSdk, int TargetSdk,
        IReadOnlyList<string> Permissions, string Split = "", string ConfigForSplit = "",
        bool SplitRequired = false, string RequiredSplitTypes = "", string SplitTypes = "");

    private const int VersionCodeId = 0x0101021b, VersionNameId = 0x0101021c, VersionCodeMajorId = 0x01010576;
    private const int MinSdkId = 0x0101020c, TargetSdkId = 0x01010270, NameId = 0x01010003, MaxSdkId = 0x01010271;
    private const int SplitRequiredId = 0x01010591, RequiredSplitTypesId = 0x0101064e, SplitTypesId = 0x0101064f;
    private const int MaxStrings = 1 << 20;

    public static ManifestFacts ReadManifest(byte[] data, int platformSdk = int.MaxValue)
    {
        if (data.Length < 8 || U16(data, 0) != 0x0003 || U32(data, 4) != data.Length)
            throw new InvalidDataException("AndroidManifest.xml is not a compiled Android XML document.");
        string[] strings = [];
        int[] resourceIds = [];
        string? package = null, versionName = null, split = null, configForSplit = null, requiredSplitTypes = null, splitTypes = null;
        long versionCode = -1, versionMajor = 0;
        int minSdk = 1, targetSdk = 0, depth = 0;
        bool manifestSeen = false, sdkSeen = false, splitRequired = false;
        var permissions = new List<string>();
        var offset = U16(data, 2);
        while (offset < data.Length)
        {
            if (offset + 8 > data.Length) throw new InvalidDataException("Truncated Android XML chunk.");
            int type = U16(data, offset), header = U16(data, offset + 2), size = checked((int)U32(data, offset + 4));
            if (header < 8 || size < header || offset + size > data.Length) throw new InvalidDataException("Invalid Android XML chunk.");
            switch (type)
            {
                case 0x0001: strings = StringPool(data, offset, header, size); break;
                case 0x0180:
                    resourceIds = new int[(size - header) / 4];
                    for (var i = 0; i < resourceIds.Length; i++) resourceIds[i] = (int)U32(data, offset + header + i * 4);
                    break;
                case 0x0102:
                {
                    depth++;
                    if (header < 16 || offset + header + 20 > data.Length) throw new InvalidDataException("Invalid Android XML element.");
                    var ext = offset + header;
                    var name = Text(strings, (int)U32(data, ext + 4));
                    int attributeStart = U16(data, ext + 8), attributeSize = U16(data, ext + 10), count = U16(data, ext + 12);
                    if (attributeSize < 20 || ext + attributeStart + count * attributeSize > offset + size) throw new InvalidDataException("Invalid Android XML attributes.");
                    var isManifest = depth == 1 && name == "manifest";
                    var isSdk = depth == 2 && name == "uses-sdk" && !sdkSeen;
                    var isPermission = depth == 2 && name is "uses-permission" or "uses-permission-sdk-23";
                    if (depth == 1 && !isManifest) throw new InvalidDataException("The manifest root element is missing.");
                    manifestSeen |= isManifest;
                    if (!isManifest && !isSdk && !isPermission) break;
                    sdkSeen |= isSdk;
                    string? permission = null;
                    int? permissionMaxSdk = null;
                    for (var i = 0; i < count; i++)
                    {
                        var at = ext + attributeStart + i * attributeSize;
                        var nameIndex = (int)U32(data, at + 4);
                        var id = nameIndex >= 0 && nameIndex < resourceIds.Length ? resourceIds[nameIndex] : 0;
                        var raw = (int)U32(data, at + 8);
                        var valueType = data[at + 15];
                        var value = (int)U32(data, at + 16);
                        string? AsString() => valueType == 0x03 ? Text(strings, value) : raw >= 0 ? Text(strings, raw) : null;
                        int? AsInt() => valueType is >= 0x10 and <= 0x1f ? value : int.TryParse(AsString(), out var n) ? n : null;
                        if (isManifest)
                        {
                            if (id == 0 && Text(strings, nameIndex) == "package") package = AsString();
                            else if (id == 0 && Text(strings, nameIndex) == "split") split = AsString();
                            else if (id == 0 && Text(strings, nameIndex) == "configForSplit") configForSplit = AsString();
                            else if (id == VersionCodeId) versionCode = (uint)(AsInt() ?? throw new InvalidDataException("Invalid versionCode."));
                            else if (id == VersionCodeMajorId) versionMajor = (uint)(AsInt() ?? 0);
                            else if (id == SplitRequiredId) splitRequired = valueType == 0x12 && value != 0;
                            else if (id == RequiredSplitTypesId) requiredSplitTypes = AsString();
                            else if (id == SplitTypesId) splitTypes = AsString();
                            else if (id == VersionNameId) versionName = valueType == 0x03 ? AsString() : "";
                        }
                        else if (isPermission)
                        {
                            if (id == NameId) permission = AsString();
                            else if (id == MaxSdkId) permissionMaxSdk = AsInt();
                        }
                        else if (id == MinSdkId) minSdk = AsInt() ?? 0;
                        else if (id == TargetSdkId) targetSdk = AsInt() ?? 0;
                    }
                    if (!string.IsNullOrEmpty(permission) && !(permissionMaxSdk < platformSdk) && !permissions.Contains(permission))
                        permissions.Add(permission);
                    break;
                }
                case 0x0103: depth--; break;
            }
            offset += size;
        }
        if (!manifestSeen || string.IsNullOrEmpty(package)) throw new InvalidDataException("The manifest has no package name.");
        if (versionCode < 0) versionCode = 0;
        if (targetSdk == 0) targetSdk = minSdk;
        return new(package, (versionMajor << 32) | versionCode, versionName ?? "", minSdk, targetSdk, permissions,
            split ?? "", configForSplit ?? "", splitRequired, requiredSplitTypes ?? "", splitTypes ?? "");
    }

    /// <summary>One attribute as compiled: its resource ID, value type and value, and the text of a string value.</summary>
    public readonly record struct Attribute(int Id, byte Type, uint Value, string? Text);

    /// <summary>Every element with its attributes and depth (the root is 1), in document order (presentation only: icons and names).</summary>
    public static IEnumerable<(string Name, IReadOnlyList<Attribute> Attributes, int Depth)> Elements(byte[] data)
    {
        if (data.Length < 8 || U16(data, 0) != 0x0003) throw new InvalidDataException("Not a compiled Android XML document.");
        string[] strings = [];
        int[] ids = [];
        var depth = 0;
        for (var offset = U16(data, 2); offset + 8 <= data.Length;)
        {
            int type = U16(data, offset), header = U16(data, offset + 2), size = checked((int)U32(data, offset + 4));
            if (header < 8 || size < header || offset + size > data.Length) throw new InvalidDataException("Invalid Android XML chunk.");
            if (type == 0x0001) strings = StringPool(data, offset, header, size);
            else if (type == 0x0180) ids = Enumerable.Range(0, (size - header) / 4).Select(i => (int)U32(data, offset + header + i * 4)).ToArray();
            else if (type == 0x0102)
            {
                var ext = offset + header;
                int start = U16(data, ext + 8), width = U16(data, ext + 10), count = U16(data, ext + 12);
                if (width < 20 || ext + start + count * width > offset + size) throw new InvalidDataException("Invalid Android XML attributes.");
                var attributes = new List<Attribute>(count);
                for (var i = 0; i < count; i++)
                {
                    var at = ext + start + i * width;
                    var name = (int)U32(data, at + 4);
                    var value = U32(data, at + 16);
                    attributes.Add(new(name >= 0 && name < ids.Length ? ids[name] : 0, data[at + 15], value, data[at + 15] == 0x03 ? Text(strings, (int)value) : null));
                }
                yield return (Text(strings, (int)U32(data, ext + 4)), attributes, ++depth);
            }
            else if (type == 0x0103) depth--;
            offset += size;
        }
    }

    /// <summary>One string of a pool, without decoding the others.</summary>
    internal static string PoolString(byte[] data, int offset, int index)
    {
        int header = U16(data, offset + 2), size = checked((int)U32(data, offset + 4)), count = (int)U32(data, offset + 8);
        if (index < 0 || index >= count || offset + size > data.Length) throw new InvalidDataException("Invalid string reference.");
        var at = checked(offset + (int)U32(data, offset + 20) + (int)U32(data, offset + header + index * 4));
        return StringAt(data, at, offset + size, (U32(data, offset + 16) & 0x100) != 0);
    }

    private static string[] StringPool(byte[] data, int offset, int header, int size)
    {
        if (header < 28) throw new InvalidDataException("Invalid Android XML string pool.");
        var count = (int)U32(data, offset + 8);
        var utf8 = (U32(data, offset + 16) & 0x100) != 0;
        var start = offset + (int)U32(data, offset + 20);
        if (count < 0 || count > MaxStrings || offset + header + count * 4L > offset + size) throw new InvalidDataException("Invalid Android XML string count.");
        var result = new string[count];
        for (var i = 0; i < count; i++)
        {
            var at = start + (int)U32(data, offset + header + i * 4);
            if (at < start || at >= offset + size) throw new InvalidDataException("Invalid Android XML string offset.");
            result[i] = StringAt(data, at, offset + size, utf8);
        }
        return result;
    }

    private static string StringAt(byte[] data, int at, int end, bool utf8)
    {
        if (at < 0 || at + 2 > end) throw new InvalidDataException("Invalid Android XML string offset.");
        if (utf8)
        {
            Length8(data, ref at); // UTF-16 length, unused
            var bytes = Length8(data, ref at);
            if (at + bytes > end) throw new InvalidDataException("Truncated Android XML string.");
            return Encoding.UTF8.GetString(data, at, bytes);
        }
        int units = U16(data, at); at += 2;
        if ((units & 0x8000) != 0) { units = ((units & 0x7fff) << 16) | U16(data, at); at += 2; }
        if (at + units * 2L > end) throw new InvalidDataException("Truncated Android XML string.");
        return Encoding.Unicode.GetString(data, at, units * 2);
    }

    private static int Length8(byte[] data, ref int at)
    {
        int length = data[at++];
        if ((length & 0x80) != 0) length = ((length & 0x7f) << 8) | data[at++];
        return length;
    }

    private static string Text(string[] strings, int index) =>
        index >= 0 && index < strings.Length ? strings[index] : index == -1 ? "" : throw new InvalidDataException("Invalid Android XML string reference.");
    internal static int U16(byte[] data, int at) => at + 2 <= data.Length ? BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(at)) : throw new InvalidDataException("Truncated Android XML.");
    internal static uint U32(byte[] data, int at) => at + 4 <= data.Length ? BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at)) : throw new InvalidDataException("Truncated Android XML.");
}
