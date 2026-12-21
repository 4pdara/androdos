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
    public sealed record ManifestFacts(string Package, long VersionCode, string VersionName, int MinSdk, int TargetSdk,
        IReadOnlyList<string> Permissions, string Split = "", string ConfigForSplit = "");

    private const int VersionCodeId = 0x0101021b, VersionNameId = 0x0101021c, VersionCodeMajorId = 0x01010576;
    private const int MinSdkId = 0x0101020c, TargetSdkId = 0x01010270, NameId = 0x01010003, MaxSdkId = 0x01010271;
    private const int MaxStrings = 1 << 20;

    public static ManifestFacts ReadManifest(byte[] data, int platformSdk = int.MaxValue)
    {
        if (data.Length < 8 || U16(data, 0) != 0x0003 || U32(data, 4) != data.Length)
            throw new InvalidDataException("AndroidManifest.xml is not a compiled Android XML document.");
        string[] strings = [];
        int[] resourceIds = [];
        string? package = null, versionName = null, split = null, configForSplit = null;
        long versionCode = -1, versionMajor = 0;
        int minSdk = 1, targetSdk = 0, depth = 0;
        bool manifestSeen = false, sdkSeen = false;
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
            split ?? "", configForSplit ?? "");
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
            if (utf8)
            {
                Length8(data, ref at); // UTF-16 length, unused
                var bytes = Length8(data, ref at);
                if (at + bytes > offset + size) throw new InvalidDataException("Truncated Android XML string.");
                result[i] = Encoding.UTF8.GetString(data, at, bytes);
            }
            else
            {
                int units = U16(data, at); at += 2;
                if ((units & 0x8000) != 0) { units = ((units & 0x7fff) << 16) | U16(data, at); at += 2; }
                if (at + units * 2L > offset + size) throw new InvalidDataException("Truncated Android XML string.");
                result[i] = Encoding.Unicode.GetString(data, at, units * 2);
            }
        }
        return result;
    }

    private static int Length8(byte[] data, ref int at)
    {
        int length = data[at++];
        if ((length & 0x80) != 0) length = ((length & 0x7f) << 8) | data[at++];
        return length;
    }

    private static string Text(string[] strings, int index) =>
        index >= 0 && index < strings.Length ? strings[index] : index == -1 ? "" : throw new InvalidDataException("Invalid Android XML string reference.");
    private static int U16(byte[] data, int at) => at + 2 <= data.Length ? BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(at)) : throw new InvalidDataException("Truncated Android XML.");
    private static uint U32(byte[] data, int at) => at + 4 <= data.Length ? BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at)) : throw new InvalidDataException("Truncated Android XML.");
}
