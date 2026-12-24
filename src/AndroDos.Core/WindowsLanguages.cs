using System.Globalization;
using System.Runtime.InteropServices;

namespace AndroDos.Core;

/// <summary>
/// The Windows user's display languages, in their order: what the engine gives apps as the device's languages
/// (HostLocaleManager.systemLocales). The bundle intake keeps the language parts of an app for them.
/// </summary>
public static class WindowsLanguages
{
    /// <summary>Language codes as "he", "en" and "pt", each once. Never empty.</summary>
    public static IReadOnlyList<string> All { get; } = Of(Names());

    public static IReadOnlyList<string> Of(IEnumerable<string> names)
    {
        var codes = names.Select(x => x.Trim()).Where(x => x.Length > 0 && !x.StartsWith("qps", StringComparison.OrdinalIgnoreCase))
            .Select(AppBundles.Language).Where(x => x.Length is 2 or 3 && x.All(char.IsAsciiLetterLower)).Distinct().ToList();
        return codes.Count > 0 ? codes : ["en"];
    }

    /// <summary>A language's name in the language of AndroDos where it has one, else in its own.</summary>
    public static string Name(string code) => code switch
    {
        "he" => Strings.PartHebrew,
        "fr" => Strings.PartFrench,
        _ => CultureInfo.GetCultureInfo(code).NativeName
    };

    private static IEnumerable<string> Names()
    {
        const uint byName = 8; // MUI_LANGUAGE_NAME
        if (OperatingSystem.IsWindows())
        {
            uint size = 0;
            if (GetUserPreferredUILanguages(byName, out _, null, ref size) && size is > 0 and < 8192)
            {
                var buffer = new char[size];
                if (GetUserPreferredUILanguages(byName, out _, buffer, ref size))
                    return new string(buffer).Split('\0', StringSplitOptions.RemoveEmptyEntries);
            }
        }
        return [CultureInfo.InstalledUICulture.Name];
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetUserPreferredUILanguages(uint flags, out uint count, [Out] char[]? buffer, ref uint size);
}
