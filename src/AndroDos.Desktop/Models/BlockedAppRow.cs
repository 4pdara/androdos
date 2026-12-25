using AndroDos.Core;

namespace AndroDos.Desktop.Models;

/// <summary>An installed app in the window "My apps" (<see cref="Dialogs.AppListsDialog"/>).</summary>
public sealed class BlockedAppRow(string name, string package, AppKind kind, bool blocked)
{
    public string Name => name;
    public string Package => package;
    /// <summary>What it is, when that may block it, and its package.</summary>
    public string About => string.Join(" • ", new[] { kind.HasFlag(AppKind.Browser) ? Strings.AppIsBrowser : null, kind.HasFlag(AppKind.Vpn) ? Strings.AppIsVpn : null, package }.OfType<string>());
    public string Says => Strings.AppBlockSwitch(name);
    public AppKind Kind => kind;
    public bool Blocked { get; set; } = blocked;
}
