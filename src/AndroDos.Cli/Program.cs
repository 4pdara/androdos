using System.Text.Json;
using AndroDos.Core;

Console.OutputEncoding = System.Text.Encoding.UTF8;
try
{
    var arguments = args.ToList();
    string? root = null;
    var rootIndex = arguments.IndexOf("--root");
    if (rootIndex >= 0)
    {
        if (rootIndex + 1 >= arguments.Count) throw new ArgumentException("--root requires a path.");
        root = arguments[rootIndex + 1];
        arguments.RemoveRange(rootIndex, 2);
    }
    if (arguments.Count == 0) throw new ArgumentException(
        "Commands: setup-winapk | configure-winapk PATH | configure-gesher PATH | import APK [WinApk|Gesher] | list | launch ID | remove ID | diagnostics FILE. Optional --root DIRECTORY.");
    using var library = new LibraryService(new AppPaths(root));
    library.Status += text => Console.Error.WriteLine(text);
    string Arg(int index) => arguments.Count > index ? arguments[index] : throw new ArgumentException("Missing command argument.");
    void Print(object value) => Console.WriteLine(JsonSerializer.Serialize(value, JsonFiles.Options));
    switch (arguments[0])
    {
        case "setup-winapk":
            var path = await new RuntimeInstaller().InstallAsync(library.Paths, new Progress<string>(Console.Error.WriteLine));
            library.SaveSettings(library.Settings with { WinApkPath = path });
            Print(new { Configured = true, Version = RuntimeInstaller.Version });
            break;
        case "configure-winapk":
            library.SaveSettings(library.Settings with { WinApkPath = EngineCommands.CheckPath(Arg(1), "winapk-runtime.exe") });
            Print(new { Configured = true });
            break;
        case "configure-gesher":
            library.SaveSettings(library.Settings with { GesherPath = EngineCommands.CheckPath(Arg(1), "gesher-app.ps1") });
            Print(new { Configured = true });
            break;
        case "import":
            var engine = arguments.Count > 2 ? Enum.Parse<EngineKind>(Arg(2), true) : EngineKind.WinApk;
            Print(await library.ImportAsync(Arg(1), engine));
            break;
        case "list": Print(library.Apps); break;
        case "launch":
            var app = library.Apps.Single(x => x.Id == Arg(1));
            var process = await library.LaunchAsync(app);
            Print(new { process.Id, Requested = true, FunctionalSuccess = "not determined" });
            // Drain logs while the primary process is running. Detached apps may outlive it.
            await process.WaitForExitAsync();
            return process.ExitCode;
        case "remove": await library.RemoveFromLibraryAsync(Arg(1)); Print(new { RemovedFromLibrary = true, EngineDataRetained = true }); break;
        case "report":
            // report <app-id> <target.zip> [note]: explicit problem report for one app, to send to the developers.
            Print(new { File = library.CreateProblemReport(Arg(1), Arg(2), arguments.Count > 3 ? Arg(3) : null) });
            break;
        case "diagnostics": Print(new { File = library.ExportDiagnostics(Arg(1)) }); break;
        default: throw new ArgumentException("Unknown command.");
    }
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
