using System.Buffers.Binary;
using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.NativeApkDemo;

public sealed record NativeManifest(string Package, string Activity, string LibraryName);

public static class AndroidBinaryManifest
{
    private const string Android = "http://schemas.android.com/apk/res/android";
    private const uint None = 0xffffffff;
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private static readonly UnicodeEncoding Utf16 = new(false, false, true);
    private sealed record Attribute(string Namespace, string Name, uint ResourceId, byte Type, uint Data, string? Text);
    private sealed class Node(string name, string ns)
    {
        public string Name { get; } = name;
        public string Namespace { get; } = ns;
        public List<Attribute> Attributes { get; } = [];
        public List<Node> Children { get; } = [];
        public Attribute Required(string name, string ns = Android)
        {
            var values = Attributes.Where(x => x.Name == name && x.Namespace == ns).ToArray();
            if (values.Length != 1) throw Invalid("Missing or ambiguous attribute " + name);
            var value = values[0];
            uint expected = name switch { "name" => 0x01010003, "hasCode" => 0x0101000c,
                "exported" => 0x01010010, "value" => 0x01010024, _ => 0 };
            if (ns == Android && expected != 0 && value.ResourceId != expected)
                throw Invalid("Android attribute resource ID mismatch: " + name);
            return value;
        }
        public string String(string name, string ns = Android)
        {
            var a = Required(name, ns);
            return a.Type == 3 && a.Text is not null ? a.Text : throw Invalid("Expected string attribute " + name);
        }
        public bool Boolean(string name)
        {
            var a = Required(name);
            if (a.Type != 0x12 || (a.Data != 0 && a.Data != 1 && a.Data != uint.MaxValue))
                throw Invalid("Expected boolean attribute " + name);
            return a.Data != 0;
        }
    }

    private static InvalidDataException Invalid(string message) => new(message);
    private static void Range(byte[] bytes, int at, int size)
    {
        if (at < 0 || size < 0 || at > bytes.Length || size > bytes.Length - at)
            throw Invalid("Binary XML range is out of bounds");
    }
    private static ushort U16(byte[] b, int at) { Range(b, at, 2); return BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(at, 2)); }
    private static uint U32(byte[] b, int at) { Range(b, at, 4); return BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(at, 4)); }
    private static int I32(byte[] b, int at)
    {
        var value = U32(b, at);
        return value <= int.MaxValue ? (int)value : throw Invalid("Oversized binary XML value");
    }

    public static NativeManifest Parse(byte[] bytes)
    {
        if (bytes.Length is < 8 or > 262144 || U16(bytes, 0) != 3 || U16(bytes, 2) != 8 || I32(bytes, 4) != bytes.Length)
            throw Invalid("Expected one bounded binary Android manifest");
        string[]? strings = null;
        uint[] resourceIds = [];
        var namespaces = new List<(string Prefix, string Uri)>();
        var stack = new Stack<Node>();
        Node? root = null;
        int nodes = 0, attrs = 0;
        string Str(uint index) => strings is not null && index < strings.Length ? strings[index] : throw Invalid("Bad string index");
        string Ns(uint index) => index == None ? "" : Str(index);
        for (var offset = 8; offset < bytes.Length;)
        {
            Range(bytes, offset, 8);
            ushort type = U16(bytes, offset), header = U16(bytes, offset + 2);
            int size = I32(bytes, offset + 4);
            if (header < 8 || size < header || size > bytes.Length - offset) throw Invalid("Invalid XML chunk");
            int end = checked(offset + size);
            switch (type)
            {
                case 1:
                    if (strings is not null || root is not null || header < 28) throw Invalid("Unexpected string pool");
                    strings = ReadPool(bytes, offset, header, size);
                    break;
                case 0x0180:
                    if (strings is null || root is not null || resourceIds.Length != 0 || header != 8 || (size - 8) % 4 != 0)
                        throw Invalid("Invalid resource map");
                    resourceIds = new uint[(size - 8) / 4];
                    if (resourceIds.Length > strings.Length) throw Invalid("Oversized resource map");
                    for (int i = 0; i < resourceIds.Length; ++i) resourceIds[i] = U32(bytes, offset + 8 + i * 4);
                    break;
                case 0x0100:
                case 0x0101:
                    if (strings is null || header != 16 || size != 24) throw Invalid("Invalid namespace chunk");
                    var ns = (Prefix: Str(U32(bytes, offset + 16)), Uri: Str(U32(bytes, offset + 20)));
                    if (type == 0x0100)
                    {
                        if (namespaces.Count >= 8 || namespaces.Any(x => x.Prefix == ns.Prefix)) throw Invalid("Namespace collision");
                        namespaces.Add(ns);
                    }
                    else
                    {
                        if (namespaces.Count == 0 || namespaces[^1] != ns) throw Invalid("Namespace end mismatch");
                        namespaces.RemoveAt(namespaces.Count - 1);
                    }
                    break;
                case 0x0102:
                    if (strings is null || header != 16 || size < 36 || stack.Count >= 16 || ++nodes > 128)
                        throw Invalid("Invalid or excessive start element");
                    var node = new Node(Str(U32(bytes, offset + 20)), Ns(U32(bytes, offset + 16)));
                    if (node.Namespace != "") throw Invalid("Namespaced manifest elements are unsupported");
                    int attrStart = U16(bytes, offset + 24), attrSize = U16(bytes, offset + 26), count = U16(bytes, offset + 28);
                    if (attrStart < 20 || attrSize != 20 || count > 64 || (attrs += count) > 512 ||
                        checked(16 + attrStart + count * attrSize) != size) throw Invalid("Invalid attribute table");
                    var keys = new HashSet<(string, string)>();
                    for (int i = 0; i < count; ++i)
                    {
                        int a = checked(offset + 16 + attrStart + i * attrSize);
                        string aNs = Ns(U32(bytes, a)), name = Str(U32(bytes, a + 4));
                        uint nameIndex = U32(bytes, a + 4), raw = U32(bytes, a + 8), data = U32(bytes, a + 16);
                        byte valueType = bytes[a + 15];
                        if (U16(bytes, a + 12) != 8 || bytes[a + 14] != 0 || !keys.Add((aNs, name)))
                            throw Invalid("Invalid or duplicate typed attribute");
                        if (aNs != "" && !namespaces.Any(x => x.Uri == aNs)) throw Invalid("Undeclared attribute namespace");
                        string? text = valueType == 3 ? Str(data) : null;
                        if (raw != None && valueType == 3 && Str(raw) != text) throw Invalid("Conflicting raw attribute value");
                        if (raw != None) _ = Str(raw);
                        node.Attributes.Add(new(aNs, name, nameIndex < resourceIds.Length ? resourceIds[nameIndex] : 0,
                                                valueType, data, text));
                    }
                    if (stack.Count == 0)
                    {
                        if (root is not null) throw Invalid("Multiple XML roots");
                        root = node;
                    }
                    else stack.Peek().Children.Add(node);
                    stack.Push(node);
                    break;
                case 0x0103:
                    if (strings is null || header != 16 || size != 24 || stack.Count == 0) throw Invalid("Unexpected XML end");
                    var closing = stack.Pop();
                    if (closing.Name != Str(U32(bytes, offset + 20)) || closing.Namespace != Ns(U32(bytes, offset + 16)))
                        throw Invalid("XML end tag mismatch");
                    break;
                default: throw Invalid("Unsupported binary XML chunk");
            }
            offset = end;
        }
        if (root is null || root.Name != "manifest" || stack.Count != 0 || namespaces.Count != 0)
            throw Invalid("Unbalanced or invalid manifest");
        string package = root.String("package", "");
        if (package.Length > 255 || !Regex.IsMatch(package, @"^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+$"))
            throw Invalid("Invalid package name");
        if (root.Children.Any(x => x.Name != "application" && x.Name != "uses-sdk"))
            throw Invalid("Unsupported manifest declaration");
        var apps = root.Children.Where(x => x.Name == "application").ToArray();
        if (apps.Length != 1 || apps[0].Boolean("hasCode")) throw Invalid("An explicit hasCode=false application is required");
        var app = apps[0];
        if (app.Children.Count != 1 || app.Children[0].Name != "activity") throw Invalid("Exactly one native activity is supported");
        var activity = app.Children[0];
        const string activityClass = "android.app.NativeActivity";
        if (activity.String("name") != activityClass || !activity.Boolean("exported")) throw Invalid("Unsupported activity");
        if (activity.Children.Any(x => x.Name != "meta-data" && x.Name != "intent-filter")) throw Invalid("Unsupported activity child");
        var metadata = activity.Children.Where(x => x.Name == "meta-data").ToArray();
        if (metadata.Length != 1 || metadata[0].String("name") != "android.app.lib_name") throw Invalid("Missing or ambiguous native library metadata");
        string lib = metadata[0].String("value");
        if (!Regex.IsMatch(lib, @"^[A-Za-z][A-Za-z0-9_]{0,63}$")) throw Invalid("Unsafe library name");
        var filters = activity.Children.Where(x => x.Name == "intent-filter").ToArray();
        if (filters.Length != 1 || filters[0].Children.Count != 2 ||
            filters[0].Children.Count(x => x.Name == "action" && x.String("name") == "android.intent.action.MAIN") != 1 ||
            filters[0].Children.Count(x => x.Name == "category" && x.String("name") == "android.intent.category.LAUNCHER") != 1)
            throw Invalid("Exactly one MAIN/LAUNCHER intent is required");
        return new(package, activityClass, lib);
    }

    private static string[] ReadPool(byte[] b, int start, int header, int size)
    {
        int count = I32(b, start + 8), styles = I32(b, start + 12), dataStart = I32(b, start + 20);
        uint flags = U32(b, start + 16);
        if (count is < 1 or > 2048 || styles != 0 || U32(b, start + 24) != 0 || (flags & ~0x101u) != 0 ||
            header + checked(count * 4) > dataStart || dataStart >= size) throw Invalid("Invalid bounded string pool");
        var result = new string[count];
        int end = checked(start + size);
        for (int i = 0; i < count; ++i)
        {
            int relative = I32(b, start + header + i * 4);
            int cursor = checked(start + dataStart + relative);
            if (cursor < start + dataStart || cursor >= end) throw Invalid("String offset out of pool");
            if ((flags & 0x100) != 0)
            {
                int Length8()
                {
                    if (cursor >= end) throw Invalid("Truncated UTF-8 length");
                    int n = b[cursor++];
                    if ((n & 0x80) == 0) return n;
                    if (cursor >= end) throw Invalid("Truncated UTF-8 length");
                    return ((n & 0x7f) << 8) | b[cursor++];
                }
                int chars = Length8(), bytes = Length8();
                if (chars > 4096 || bytes > 16384 || bytes >= end - cursor || b[cursor + bytes] != 0) throw Invalid("Invalid UTF-8 string");
                result[i] = Utf8.GetString(b, cursor, bytes);
                if (result[i].Length != chars || result[i].Contains('\0')) throw Invalid("UTF-8 length mismatch");
            }
            else
            {
                if (cursor > end - 2) throw Invalid("Truncated UTF-16 length");
                int chars = U16(b, cursor); cursor += 2;
                if ((chars & 0x8000) != 0)
                {
                    if (cursor > end - 2) throw Invalid("Truncated UTF-16 length");
                    chars = ((chars & 0x7fff) << 16) | U16(b, cursor); cursor += 2;
                }
                if (chars > 4096 || checked(chars * 2 + 2) > end - cursor || U16(b, cursor + chars * 2) != 0)
                    throw Invalid("Invalid UTF-16 string");
                result[i] = Utf16.GetString(b, cursor, chars * 2);
                if (result[i].Contains('\0')) throw Invalid("Embedded string terminator");
            }
        }
        return result;
    }
}
