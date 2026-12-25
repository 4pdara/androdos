using System.ComponentModel;
using AndroDos.Core;

namespace AndroDos.Desktop.Models;

/// <summary>A switch of the settings' "Blocked sites" card: a kind of <see cref="SiteBlocking.Kinds"/>, or YouTube's restricted mode.</summary>
public sealed class SiteKindRow(string kind) : INotifyPropertyChanged
{
    public const string YouTube = "youtube";

    public string Kind => kind;
    public string Id => "SettingsSites-" + kind;
    public string Title => kind == YouTube ? Strings.SafeYouTube : Strings.SiteKind(kind);
    public string Text => kind == YouTube ? Strings.SafeYouTubeText : Strings.SiteKindText(kind);
    public bool On { get; private set; }
    public bool Able { get; private set; } = true;
    public event PropertyChangedEventHandler? PropertyChanged;

    /// <summary>Everything is told each time: the language may have changed, and a switch whose change was given up goes back.</summary>
    public void Set(bool on, bool able)
    {
        (On, Able) = (on, able);
        PropertyChanged?.Invoke(this, new(null));
    }
}
