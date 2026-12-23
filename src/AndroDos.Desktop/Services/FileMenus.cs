using System.IO;
using AndroDos.Core;
using Microsoft.Win32;

namespace AndroDos.Desktop.Services;

/// <summary>The words that Setup put into Windows for app files (packaging/androdos.iss): "open in AndroDos" in a file's
/// menu, and what kind of file it is. They follow the language that is chosen here; nothing is added where Setup put nothing.</summary>
public static class FileMenus
{
    public static void ShowLanguage()
    {
        try
        {
            Set(@"Software\Classes\AndroDos.App", null, Strings.AppFileKind);
            foreach (var kind in new[] { ".apk", ".apks", ".apkm", ".xapk" }) Set($@"Software\Classes\SystemFileAssociations\{kind}\shell\AndroDos", "MUIVerb", Strings.OpenInAndroDos);
        }
        catch (Exception e) when (e is System.Security.SecurityException or UnauthorizedAccessException or IOException) { /* they stay as they were */ }
    }

    private static void Set(string path, string? name, string text)
    {
        using var key = Registry.CurrentUser.OpenSubKey(path, writable: true);
        if (key?.GetValue(name) is string known && known != text) key.SetValue(name, text);
    }
}
