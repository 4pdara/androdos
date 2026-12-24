using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>
/// The program, and what it does without its window (<see cref="PushBackground"/>): the engine starts it for an app that a
/// message came for (--wake, with the app's ID last), Windows when its user signs in (--background), Setup before it
/// changes the files (--end-background), the user's browser with an address for a running app (<see cref="AppLinks"/>), and the
/// engine for an app that wants to install another (<see cref="AppInstalls"/>), whose file it hands to the window. None of these shows anything, and none opens the AndroDos that is open.
/// </summary>
public static class Program
{
    [STAThread]
    public static int Main(string[] args)
    {
        if (args.Contains(AppLinks.Option)) return AppLinks.Asked(args) is { } link ? Quietly(() => Task.FromResult(GiveLink(link.Root, link.Address))) : 1;
        if (args.Contains(AppInstalls.Option)) return AppInstalls.Asked(args) is { } request ? Quietly(() => Task.FromResult(ShowInstall(request.Root, request.Id, request.Number))) : 1;
        var root = Array.IndexOf(args, "--root") is >= 0 and var at && at + 1 < args.Length ? args[at + 1] : null;
        if (args.Contains(PushBackground.Wake)) return Quietly(() => WakeAsync(root, args[^1]));
        if (args.Contains(PushBackground.Start)) return Quietly(() => StartAsync(root));
        if (args.Contains(PushBackground.End)) return Quietly(() => EndAsync(root));
        var app = new App();
        app.InitializeComponent();
        return app.Run();
    }

    private static int Quietly(Func<Task<int>> work)
    {
        try { return Task.Run(work).GetAwaiter().GetResult(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or InvalidDataException
                                      or TimeoutException or System.ComponentModel.Win32Exception or System.Security.SecurityException) { return 1; }
    }

    /// <summary>Runs the app without a window until it ends, and keeps its log as for any run.</summary>
    private static async Task<int> WakeAsync(string? root, string id)
    {
        var paths = new AppPaths(root);
        var prefs = new DesktopPreferencesStore(paths).Load();
        UiLanguages.Use(UiLanguages.Choose(prefs.ChosenLanguage, UiLanguages.Windows));
        using var library = new LibraryService(paths) { DrawsWithCpu = prefs.DrawsWithCpu, InterfaceLanguage = () => prefs.ChosenLanguage, LinkProgram = Environment.ProcessPath };
        // The engine that asks was started for this choice; it may have been taken back a moment ago.
        if (!library.Settings.WakesApps || library.Apps.FirstOrDefault(x => x.Id == id) is not { } app) return 2;
        var launch = await library.LaunchAsync(app, woken: true);
        return await launch.Completion;
    }

    /// <summary>The file of an app's request is opened as one from Windows, by the AndroDos that is open or by a new one.</summary>
    private static int ShowInstall(string root, string id, int number)
    {
        if (!Directory.Exists(root) || Environment.ProcessPath is not { } program || AppInstalls.Prepare(new AppPaths(root), id, number) is not { } file) return 2;
        OpenRequests.LetAppComeForward();
        using var window = System.Diagnostics.Process.Start(program, ["--root", root, file]);
        return window is null ? 1 : 0;
    }

    private static int GiveLink(string root, string address)
    {
        if (!Directory.Exists(root)) return 2;
        using var library = new LibraryService(new AppPaths(root)) { LinkProgram = Environment.ProcessPath };
        if (AppLinks.Give(library.Paths, library.Apps, address)) return 0;
        library.SyncLinks();
        return 2;
    }

    private static async Task<int> StartAsync(string? root)
    {
        using var library = new LibraryService(new AppPaths(root));
        if (Environment.ProcessPath is not { } program) return 1;
        if (library.Settings.WakesApps) return await library.StartSystemAsync(program) ? 0 : 1;
        PushBackground.StartWithWindows(program, library.Paths.Root, false);
        return 0;
    }

    /// <summary>The apps that were woken, then microG. An app with a window is its user's: Setup asks for it as before.</summary>
    private static async Task<int> EndAsync(string? root)
    {
        using var library = new LibraryService(new AppPaths(root));
        var hidden = library.Apps.Where(x => AppBackground.IsHidden(library.Paths, x)).ToList();
        foreach (var app in hidden) AppBackground.Close(library.Paths, app);
        for (var until = DateTime.UtcNow.AddSeconds(15); DateTime.UtcNow < until && hidden.Any(x => AppBackground.HasEngine(library.Paths, x));) await Task.Delay(200);
        return await PushBackground.StopAsync(library.Paths) ? 0 : 1;
    }
}
