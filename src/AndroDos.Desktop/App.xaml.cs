using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

public partial class App : Application
{
    private Mutex? mutex;
    private readonly CancellationTokenSource closing = new();

    public static ThemeManager Theme { get; } = new();

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        Controls.TouchpadScrolling.Register();

        string? Value(string name)
        {
            var index = Array.IndexOf(e.Args, name);
            return index >= 0 && index + 1 < e.Args.Length ? e.Args[index + 1] : null;
        }

        var root = Value("--root");
        UiLanguages.MarksDirections = true;
        // --language he|en|fr: for the display checks; nothing is kept. Before the first window or message.
        UiLanguages.Use(UiLanguages.Parse(Value("--language")) ?? UiLanguages.Choose(new DesktopPreferencesStore(new AppPaths(root)).Load().ChosenLanguage, UiLanguages.Windows));
        Controls.UiText.Attach(this);
        var normalizedRoot = Path.GetFullPath(root ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AndroDos"));
        var identity = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(normalizedRoot.ToUpperInvariant())));
        mutex = new Mutex(true, "Local\\AndroDos-" + identity, out var created);
        var channel = "AndroDos-open-" + identity;
        var file = OpenRequests.FileOf(e.Args);
        if (!created)
        {
            // The AndroDos that is open takes the file, or shows its window. While it starts or closes it may not answer yet.
            if (Task.Run(() => OpenRequests.SendAsync(channel, file, TimeSpan.FromSeconds(10))).Result) { Shutdown(); return; }
            MessageBox.Show(Strings.AlreadyOpen, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Information);
            Shutdown();
            return;
        }

        DispatcherUnhandledException += (_, error) =>
        {
            try
            {
                AppMessageDialog.ShowError(
                    MainWindow,
                    Strings.UnexpectedError,
                    Strings.UnexpectedErrorText,
                    error.Exception.ToString());
            }
            catch
            {
                MessageBox.Show(error.Exception.Message, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Error);
            }
            error.Handled = true;
        };

        // --site-output FILE.json --site-address http://127.0.0.1:PORT/: the check of the sites in the store (scripts/windows-smoke.py),
        // with a small server on this computer and no other address.
        (string, string)? siteCheck = Value("--site-output") is { } output && Value("--site-address") is { } address ? (output, address) : null;
        var mainWindow = new MainWindow(root, Value("--smoke-output"), Value("--accessibility-output"), siteCheck);
        MainWindow = mainWindow;
        if (file is not null) mainWindow.StartWith(file);
        mainWindow.Show();
        _ = Task.Run(() => OpenRequests.ListenAsync(channel, opened => Dispatcher.InvokeAsync(() => mainWindow.OpenFromWindows(opened)), closing.Token));
    }

    protected override void OnExit(ExitEventArgs e)
    {
        closing.Cancel();
        Theme.Shutdown();
        mutex?.Dispose();
        base.OnExit(e);
    }
}
