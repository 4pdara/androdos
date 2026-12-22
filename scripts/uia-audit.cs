// A small UI Automation client for scripts/windows-smoke.py: it reads the manager from outside, as a screen reader does,
// presses real Tab keys and listens for announcements. Compiled by Windows PowerShell 5.1 (Add-Type), so it is C# 5.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Automation;

public static class UiaAudit
{
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] private static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);

    private static readonly List<string> Lines = new List<string>();
    private static readonly AutomationProperty[] Actions =
    {
        AutomationElement.IsInvokePatternAvailableProperty, AutomationElement.IsTogglePatternAvailableProperty,
        AutomationElement.IsSelectionItemPatternAvailableProperty, AutomationElement.IsExpandCollapsePatternAvailableProperty
    };

    /// <summary>Lines "PAGE id controls", "KEYS stops" (or "KEYS none": the window could not come to the front),
    /// "SAID text" and "PROBLEM ...".</summary>
    public static string[] Run(int process, string[] pages, string announcing, int seconds)
    {
        var window = Window(process, seconds);
        if (window == null) { Lines.Add("PROBLEM the window of the manager was not found"); return Lines.ToArray(); }
        foreach (var page in pages)
        {
            var item = Find(window, page, seconds);
            if (item == null) { Lines.Add("PROBLEM no element " + page); continue; }
            ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern)).Select();
            Thread.Sleep(400);
            var request = new CacheRequest { TreeScope = TreeScope.Subtree, TreeFilter = Automation.ControlViewCondition };
            foreach (var property in new[] { AutomationElement.NameProperty, AutomationElement.ControlTypeProperty, AutomationElement.AutomationIdProperty,
                AutomationElement.IsKeyboardFocusableProperty, AutomationElement.FrameworkIdProperty }) request.Add(property);
            foreach (var property in Actions) request.Add(property);
            var controls = 0;
            Read(window.GetUpdatedCache(request), page, ref controls);
            Lines.Add("PAGE " + page + " " + controls);
        }
        Keys(process, window);
        Listen(window, announcing, seconds);
        return Lines.ToArray();
    }

    private static AutomationElement Window(int process, int seconds)
    {
        for (var time = Stopwatch.StartNew(); time.Elapsed.TotalSeconds < seconds; Thread.Sleep(200))
            using (var manager = Process.GetProcessById(process))
                if (manager.MainWindowHandle != IntPtr.Zero) return AutomationElement.FromHandle(manager.MainWindowHandle);
        return null;
    }

    private static AutomationElement Find(AutomationElement window, string id, int seconds)
    {
        var named = new PropertyCondition(AutomationElement.AutomationIdProperty, id);
        for (var time = Stopwatch.StartNew(); time.Elapsed.TotalSeconds < seconds; Thread.Sleep(200))
        {
            var found = window.FindFirst(TreeScope.Descendants, named);
            if (found != null) return found;
        }
        return null;
    }

    /// <summary>Every WPF control that takes the focus or does something says what it is.</summary>
    private static void Read(AutomationElement element, string page, ref int controls)
    {
        var type = element.Cached.ControlType;
        // The parts of a scroll bar are for the mouse.
        if (type == ControlType.ScrollBar) return;
        var acts = element.Cached.IsKeyboardFocusable;
        foreach (var property in Actions) acts |= true.Equals(element.GetCachedPropertyValue(property));
        if (acts && element.Cached.FrameworkId == "WPF")
        {
            controls++;
            if (string.IsNullOrWhiteSpace(element.Cached.Name)) Lines.Add("PROBLEM " + page + ": no name: " + type.ProgrammaticName + " " + element.Cached.AutomationId);
        }
        foreach (AutomationElement child in element.CachedChildren) Read(child, page, ref controls);
    }

    private static void Press(byte key)
    {
        keybd_event(key, 0, 0, UIntPtr.Zero);
        keybd_event(key, 0, 2, UIntPtr.Zero);
        Thread.Sleep(60);
    }

    /// <summary>Real Tab keys: the focus stays in the window, every stop has a name, and the way comes back to its start.</summary>
    private static void Keys(int process, AutomationElement window)
    {
        var handle = new IntPtr(window.Current.NativeWindowHandle);
        for (var i = 0; i < 10 && GetForegroundWindow() != handle; i++)
        {
            // Windows lets a program bring a window to the front only right after a key: F24 does nothing anywhere.
            Press(0x87);
            SetForegroundWindow(handle);
            Thread.Sleep(100);
        }
        if (GetForegroundWindow() != handle) { Lines.Add("KEYS none"); return; }
        var stops = new List<string>();
        Press(0x09);
        var first = AutomationElement.FocusedElement;
        for (var at = first; stops.Count < 200; at = AutomationElement.FocusedElement)
        {
            if (stops.Count > 0 && Automation.Compare(at, first)) { Lines.Add("KEYS " + stops.Count); return; }
            var now = at.Current;
            if (now.ProcessId != process) { Lines.Add("PROBLEM Tab leaves the window after \"" + (stops.Count > 0 ? stops[stops.Count - 1] : "") + "\""); return; }
            if (now.ControlType == ControlType.Window || string.IsNullOrWhiteSpace(now.Name)) Lines.Add("PROBLEM Tab stops on something without a name: " + now.ControlType.ProgrammaticName + " " + now.AutomationId);
            stops.Add(now.Name);
            Press(0x09);
        }
        Lines.Add("PROBLEM Tab does not come back to \"" + first.Current.Name + "\"");
    }

    /// <summary>Chooses a radio button whose effect the status bar says: a client must be told.</summary>
    private static void Listen(AutomationElement window, string announcing, int seconds)
    {
        var said = new List<string>();
        AutomationEventHandler heard = delegate(object sender, AutomationEventArgs e)
        {
            string text;
            try { text = ((AutomationElement)sender).Current.Name; } catch (ElementNotAvailableException) { return; }
            lock (said) said.Add(text);
        };
        Automation.AddAutomationEventHandler(AutomationElementIdentifiers.LiveRegionChangedEvent, window, TreeScope.Subtree, heard);
        var item = Find(window, announcing, seconds);
        if (item == null) { Lines.Add("PROBLEM no element " + announcing); return; }
        ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern)).Select();
        for (var time = Stopwatch.StartNew(); time.Elapsed.TotalSeconds < seconds; Thread.Sleep(100)) lock (said) if (said.Count > 0) break;
        lock (said) foreach (var text in said) Lines.Add("SAID " + text);
    }
}
