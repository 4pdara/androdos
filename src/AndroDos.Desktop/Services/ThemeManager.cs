using System.ComponentModel;
using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Manages Light, Dark, System and automatic Windows High Contrast theme dictionaries
/// and generates the WPF Window icon directly from Assets/Logo.xaml.
/// </summary>
public sealed class ThemeManager
{
    private const string LightUri = "Themes/Light.xaml";
    private const string DarkUri = "Themes/Dark.xaml";
    private const string HighContrastUri = "Themes/HighContrast.xaml";

    private bool subscribed;
    private bool shownHighContrast;
    private Color? contrastText;

    public ThemeMode CurrentMode { get; private set; } = ThemeMode.Light;
    public bool IsHighContrastActive => SystemParameters.HighContrast || shownHighContrast;
    public bool IsEffectiveDark { get; private set; }

    /// <summary>How many times a theme was put in place.</summary>
    internal static int Applied { get; private set; }

    public event Action? ThemeChanged;

    public void Initialize(ThemeMode initialMode)
    {
        CurrentMode = initialMode;
        if (!subscribed)
        {
            SystemParameters.StaticPropertyChanged += OnSystemParametersChanged;
            SystemEvents.UserPreferenceChanged += OnUserPreferenceChanged;
            subscribed = true;
        }
        ApplyEffectiveTheme();
    }

    public void SetMode(ThemeMode mode)
    {
        CurrentMode = mode;
        ApplyEffectiveTheme();
    }

    /// <summary>The high contrast colours without the Windows setting, for the accessibility check.</summary>
    internal void ShowHighContrast(bool show)
    {
        shownHighContrast = show;
        ApplyEffectiveTheme();
    }

    public void Shutdown()
    {
        if (!subscribed) return;
        SystemParameters.StaticPropertyChanged -= OnSystemParametersChanged;
        SystemEvents.UserPreferenceChanged -= OnUserPreferenceChanged;
        subscribed = false;
    }

    private void OnSystemParametersChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(SystemParameters.HighContrast))
        {
            Application.Current?.Dispatcher.InvokeAsync(ApplyEffectiveTheme);
        }
    }

    private void OnUserPreferenceChanged(object? sender, UserPreferenceChangedEventArgs e)
    {
        if (e.Category is UserPreferenceCategory.General or UserPreferenceCategory.Color or UserPreferenceCategory.Accessibility)
        {
            Application.Current?.Dispatcher.InvokeAsync(ApplyEffectiveTheme);
        }
    }

    private void ApplyEffectiveTheme()
    {
        var app = Application.Current;
        if (app is null) return;

        string targetUri;
        if (IsHighContrastActive)
        {
            targetUri = HighContrastUri;
            IsEffectiveDark = false;
        }
        else
        {
            var useDark = CurrentMode switch
            {
                ThemeMode.Dark => true,
                ThemeMode.Light => false,
                _ => IsWindowsDarkMode()
            };
            IsEffectiveDark = useDark;
            targetUri = useDark ? DarkUri : LightUri;
        }

        var merged = app.Resources.MergedDictionaries;
        var existingIndex = -1;
        for (var i = 0; i < merged.Count; i++)
        {
            var src = merged[i].Source?.OriginalString ?? string.Empty;
            if (src.EndsWith(LightUri, StringComparison.OrdinalIgnoreCase) ||
                src.EndsWith(DarkUri, StringComparison.OrdinalIgnoreCase) ||
                src.EndsWith(HighContrastUri, StringComparison.OrdinalIgnoreCase))
            {
                existingIndex = i;
                break;
            }
        }

        var nextDict = new ResourceDictionary { Source = new Uri(targetUri, UriKind.Relative) };
        if (existingIndex >= 0)
        {
            merged[existingIndex] = nextDict;
        }
        else
        {
            merged.Add(nextDict);
        }

        Applied++;
        FollowContrast(nextDict);
        ThemeChanged?.Invoke();
    }

    /// <summary>Windows may say that high contrast is on before WPF has its colours: the brushes then change in place a moment later.
    /// Everything follows but the text in fields, which stays as it was drawn (black on black). New brushes draw it again.</summary>
    private void FollowContrast(ResourceDictionary theme)
    {
        if (!IsHighContrastActive) { contrastText = null; return; }
        if (theme["TextPrimaryBrush"] is not SolidColorBrush { IsFrozen: false } text) return;
        contrastText ??= text.Color;
        text.Changed += (_, _) =>
        {
            if (!IsHighContrastActive || contrastText == text.Color) return;
            contrastText = text.Color;
            Application.Current?.Dispatcher.InvokeAsync(ApplyEffectiveTheme);
        };
    }

    public static bool IsWindowsDarkMode()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize");
            var value = key?.GetValue("AppsUseLightTheme");
            return value is int intVal && intVal == 0;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>
    /// Renders the vector LogoAppIconImage resource from Assets/Logo.xaml into a
    /// PNG-backed BitmapFrame suitable for Window.Icon (title bar and taskbar).
    /// </summary>
    public static ImageSource? CreateWindowIcon(int pixelSize = 64)
    {
        try
        {
            if (Application.Current?.TryFindResource("LogoAppIconImage") is not DrawingImage drawingImage)
            {
                return null;
            }

            var visual = new DrawingVisual();
            using (var dc = visual.RenderOpen())
            {
                dc.DrawImage(drawingImage, new Rect(0, 0, pixelSize, pixelSize));
            }

            var renderTarget = new RenderTargetBitmap(pixelSize, pixelSize, 96, 96, PixelFormats.Pbgra32);
            renderTarget.Render(visual);
            renderTarget.Freeze();

            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(renderTarget));
            using var stream = new MemoryStream();
            encoder.Save(stream);
            stream.Position = 0;

            var decoder = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            var frame = decoder.Frames[0];
            frame.Freeze();
            return frame;
        }
        catch
        {
            return null;
        }
    }
}
