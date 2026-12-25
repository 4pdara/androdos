using System.Diagnostics;
using System.Runtime.Versioning;
using System.Security;
using System.Security.Principal;
using Microsoft.Win32;

namespace AndroDos.Core;

/// <summary>
/// The lock of the blocking (docs/SITES.md, "The lock"): the blocked kinds of sites and apps are written under HKLM, where only
/// an administrator writes, and there they win over the settings of the user. Windows itself asks for the approval; AndroDos has
/// no password. It is of one Windows account, so a parent's own account is not blocked by the lock of a child's.
/// </summary>
/// <remarks>What runs with the administrator's rights is Windows' own reg.exe with the whole of what it writes on its command
/// line. A program of ours lies in the user's folder, where it could be exchanged before a parent approves it.</remarks>
public static class BlockingLock
{
    private const string Users = @"SOFTWARE\Policies\AndroDos\Users\", Value = "Blocking", Version = "1";

    /// <summary>What Windows surely passes on to a program that it starts after asking. Longer lists cannot be locked.</summary>
    public const int Longest = 1800;

    /// <summary>All that the lock holds, in one line without spaces or quotes: names of kinds, sites and packages have none.</summary>
    public static string Text(Settings settings)
    {
        var (sites, apps) = (SiteBlocking.Of(settings), AppBlocking.Of(settings));
        return string.Join(';', new[]
        {
            Version, "kinds=" + string.Join(',', sites.Kinds), "allow=" + string.Join(',', sites.Allowed), "refuse=" + string.Join(',', sites.Refused),
            "youtube=" + (sites.SafeYouTube ? "1" : "0"), "browsers=" + (apps.Browsers ? "1" : "0"),
            "allow-apps=" + string.Join(',', apps.Allowed), "refuse-apps=" + string.Join(',', apps.Refused)
        });
    }

    /// <summary>The settings with what is locked in place of the user's own; as they are when nothing is.</summary>
    public static Settings Over(Settings settings, string? locked)
    {
        if (locked is null) return settings;
        var said = locked.Split(';').Select(x => x.Split('=', 2)).Where(x => x.Length == 2).DistinctBy(x => x[0]).ToDictionary(x => x[0], x => x[1]);
        string? List(string name) => said.GetValueOrDefault(name) is { Length: > 0 } text ? text : null;
        return settings with
        {
            SiteKinds = List("kinds"), SitesAllowed = List("allow"), SitesRefused = List("refuse"), SafeYouTube = List("youtube") == "1",
            BlockBrowsers = List("browsers") == "1", AppsAllowed = List("allow-apps"), AppsRefused = List("refuse-apps")
        };
    }

    /// <summary>What is locked for the account this program runs in; null when nothing is.</summary>
    [SupportedOSPlatform("windows")]
    public static string? Read()
    {
        try
        {
            using var machine = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
            using var key = machine.OpenSubKey(Users + Account());
            return key?.GetValue(Value) as string;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or SecurityException) { return null; }
    }

    [SupportedOSPlatform("windows")]
    private static string Account()
    {
        using var identity = WindowsIdentity.GetCurrent();
        return identity.User!.Value;
    }

    /// <summary>The program that Windows asks about, for a lock or (null) for its end.</summary>
    public static ProcessStartInfo Command(string account, string? locked)
    {
        var key = @"HKLM\" + Users + account;
        return new(Path.Combine(Environment.SystemDirectory, "reg.exe"), locked is null
            ? ["delete", key, "/f", "/reg:64"]
            : ["add", key, "/v", Value, "/t", "REG_SZ", "/d", locked, "/f", "/reg:64"])
        { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden };
    }

    /// <summary>Asks Windows for the approval and writes. False: it was not given, or nothing changed; what stands is read again.</summary>
    /// <param name="locked"><see cref="Text"/>, or null to end the lock.</param>
    [SupportedOSPlatform("windows")]
    public static async Task<bool> SetAsync(string? locked)
    {
        if (locked is { Length: > Longest }) throw new ArgumentException("The lists are too long for a lock.", nameof(locked));
        try
        {
            using var process = Process.Start(Command(Account(), locked));
            if (process is not null) await process.WaitForExitAsync();
        }
        catch (System.ComponentModel.Win32Exception) { return false; }  // "No" in Windows' question
        return Read() == locked;
    }
}
