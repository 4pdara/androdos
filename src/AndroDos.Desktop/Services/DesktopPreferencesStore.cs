using System.IO;
using System.Text.Json;
using AndroDos.Core;
using AndroDos.Desktop.Models;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Loads and persists desktop-specific UI preferences under AppPaths.Root\desktop-ui.json
/// without altering Core's Settings file format.
/// </summary>
public sealed class DesktopPreferencesStore
{
    private readonly string filePath;

    public DesktopPreferencesStore(AppPaths paths)
    {
        filePath = Path.Combine(paths.Root, "desktop-ui.json");
    }

    public DesktopPreferences Load()
    {
        try
        {
            var prefs = JsonFiles.Load(filePath, new DesktopPreferences());
            prefs.PinnedAppIds ??= [];
            prefs.AppSettings ??= new Dictionary<string, PerAppPreferences>(StringComparer.Ordinal);
            foreach (var damaged in prefs.AppSettings.Where(x => x.Value is null).Select(x => x.Key).ToList()) prefs.AppSettings.Remove(damaged);
            return prefs;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or JsonException or InvalidDataException)
        {
            return new DesktopPreferences();
        }
    }

    public void Save(DesktopPreferences preferences)
    {
        try
        {
            JsonFiles.Save(filePath, preferences);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            // Non-fatal UI preference failure; Core state remains unaffected.
        }
    }
}
