using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Interop;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>AndroDos's icon next to the clock, there only while its window is hidden. A click (or Enter) opens the window; the
/// menu, also by the keyboard's menu key, can close AndroDos.</summary>
public sealed class ClockIcon : IDisposable
{
    private const int Callback = 0x8000 + 0x0A1;  // WM_APP
    private const uint Open = 1, Close = 2;
    private readonly Action open, close;
    private readonly HwndSource source;
    private readonly uint taskbarCreated = RegisterWindowMessageW("TaskbarCreated");
    private IntPtr picture;
    private bool shown;

    public ClockIcon(Window window, Action open, Action close)
    {
        (this.open, this.close) = (open, close);
        source = HwndSource.FromHwnd(new WindowInteropHelper(window).Handle) ?? throw new InvalidOperationException("The window has no handle yet");
        source.AddHook(Hear);
    }

    /// <summary>False: Windows has no place for it now, and hiding the window would leave no way back to it.</summary>
    public bool Show()
    {
        if (shown) return true;
        // The program's own icon (ApplicationIcon), in the size of small icons on this screen (SM_CXSMICON). LoadIconMetric is not
        // for this: it is only in version 6 of comctl32, which the manifest does not ask for.
        if (picture == IntPtr.Zero)
        {
            var size = GetSystemMetricsForDpi(49, GetDpiForWindow(source.Handle));
            picture = LoadImageW(GetModuleHandleW(null), 32512, 1, size, size, 0);
        }
        var data = Data(0x1 | 0x2 | 0x4 | 0x80);  // NIF_MESSAGE, NIF_ICON, NIF_TIP, NIF_SHOWTIP
        shown = Shell_NotifyIconW(0, ref data);
        if (!shown) return false;
        data.VersionOrTimeout = 4;
        Shell_NotifyIconW(4, ref data);
        return true;
    }

    public void Hide()
    {
        if (!shown) return;
        shown = false;
        var data = Data(0);
        Shell_NotifyIconW(2, ref data);
    }

    public void Dispose()
    {
        Hide();
        source.RemoveHook(Hear);
        if (picture != IntPtr.Zero) DestroyIcon(picture);
        picture = IntPtr.Zero;
    }

    private NotifyIconData Data(uint flags) => new()
    {
        Size = (uint)Marshal.SizeOf<NotifyIconData>(), Window = source.Handle, Id = 1, Flags = flags, CallbackMessage = Callback, Icon = picture, Tip = "AndroDos", Info = "", InfoTitle = ""
    };

    private IntPtr Hear(IntPtr window, int message, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        if (message == taskbarCreated && shown)
        {
            // The taskbar started again and forgot its icons.
            shown = false;
            if (!Show()) open();
        }
        if (message != Callback) return IntPtr.Zero;
        handled = true;
        switch ((int)(lParam.ToInt64() & 0xffff))
        {
            case 0x400 or 0x401:  // NIN_SELECT, NIN_KEYSELECT
                open();
                break;
            case 0x7B:  // WM_CONTEXTMENU
                ShowMenu((short)(wParam.ToInt64() & 0xffff), (short)((wParam.ToInt64() >> 16) & 0xffff));
                break;
        }
        return IntPtr.Zero;
    }

    private void ShowMenu(int x, int y)
    {
        var menu = CreatePopupMenu();
        if (menu == IntPtr.Zero) return;
        uint chosen;
        try
        {
            AppendMenuW(menu, 0, Open, Strings.OpenAndroDos);
            AppendMenuW(menu, 0, Close, Strings.CloseAndroDos);
            SetMenuDefaultItem(menu, Open, 0);
            SetForegroundWindow(source.Handle);  // else the menu stays when its user clicks elsewhere
            var toTheLeft = UiLanguages.Current == UiLanguage.Hebrew ? 0x8000u | 0x8u : 0u;  // TPM_LAYOUTRTL, TPM_RIGHTALIGN
            chosen = TrackPopupMenuEx(menu, 0x100 | 0x2 | toTheLeft, x, y, source.Handle, IntPtr.Zero);  // TPM_RETURNCMD, TPM_RIGHTBUTTON
        }
        finally { DestroyMenu(menu); }
        if (chosen == Open) open();
        else if (chosen == Close) close();
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct NotifyIconData
    {
        public uint Size;
        public IntPtr Window;
        public uint Id, Flags;
        public int CallbackMessage;
        public IntPtr Icon;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Tip;
        public uint State, StateMask;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string Info;
        public uint VersionOrTimeout;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string InfoTitle;
        public uint InfoFlags;
        public Guid Item;
        public IntPtr BalloonIcon;
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode)] [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool Shell_NotifyIconW(uint message, ref NotifyIconData data);
    [DllImport("user32.dll")] private static extern IntPtr LoadImageW(IntPtr module, IntPtr name, uint type, int width, int height, uint flags);
    [DllImport("user32.dll")] private static extern int GetSystemMetricsForDpi(int index, uint dpi);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr GetModuleHandleW(string? name);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern uint RegisterWindowMessageW(string name);
    [DllImport("user32.dll")] private static extern bool DestroyIcon(IntPtr icon);
    [DllImport("user32.dll")] private static extern IntPtr CreatePopupMenu();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern bool AppendMenuW(IntPtr menu, uint flags, nuint id, string text);
    [DllImport("user32.dll")] private static extern bool SetMenuDefaultItem(IntPtr menu, uint item, uint byPosition);
    [DllImport("user32.dll")] private static extern uint TrackPopupMenuEx(IntPtr menu, uint flags, int x, int y, IntPtr window, IntPtr parameters);
    [DllImport("user32.dll")] private static extern bool DestroyMenu(IntPtr menu);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr window);
}
