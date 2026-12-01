using System.IO;
using System.Windows;

namespace AndroDos.Desktop;

public partial class App : Application
{
    private Mutex? mutex;
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        string? Value(string name)
        {
            var index = Array.IndexOf(e.Args, name);
            return index >= 0 && index + 1 < e.Args.Length ? e.Args[index + 1] : null;
        }
        var root = Value("--root");
        var identity = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes(Path.GetFullPath(root ?? Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AndroDos")).ToUpperInvariant())));
        mutex = new Mutex(true, "Local\\AndroDos-" + identity, out var created);
        if (!created) { MessageBox.Show("AndroDos כבר פתוח עבור הספרייה הזו."); Shutdown(); return; }
        DispatcherUnhandledException += (_, error) =>
        {
            MessageBox.Show(error.Exception.Message, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Error);
            error.Handled = true;
        };
        new MainWindow(root, Value("--smoke-output")).Show();
    }
    protected override void OnExit(ExitEventArgs e) { mutex?.Dispose(); base.OnExit(e); }
}
