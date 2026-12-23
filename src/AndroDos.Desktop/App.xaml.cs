using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Windows;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

public partial class App : Application
{
    private Mutex? mutex;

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
        var normalizedRoot = Path.GetFullPath(root ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AndroDos"));
        var identity = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(normalizedRoot.ToUpperInvariant())));
        mutex = new Mutex(true, "Local\\AndroDos-" + identity, out var created);
        if (!created)
        {
            MessageBox.Show("AndroDos כבר פתוח עבור הספרייה הזו.", "AndroDos", MessageBoxButton.OK, MessageBoxImage.Information);
            Shutdown();
            return;
        }

        DispatcherUnhandledException += (_, error) =>
        {
            try
            {
                AppMessageDialog.ShowError(
                    MainWindow,
                    "אירעה שגיאה בלתי צפויה",
                    "הפעולה נקטעה עקב תקלה מקומית. אפשר להמשיך לעבוד או לשמור דוח אבחון.",
                    error.Exception.ToString());
            }
            catch
            {
                MessageBox.Show(error.Exception.Message, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Error);
            }
            error.Handled = true;
        };

        var mainWindow = new MainWindow(root, Value("--smoke-output"), Value("--accessibility-output"));
        MainWindow = mainWindow;
        mainWindow.Show();
    }

    protected override void OnExit(ExitEventArgs e)
    {
        Theme.Shutdown();
        mutex?.Dispose();
        base.OnExit(e);
    }
}
