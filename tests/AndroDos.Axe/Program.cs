using System.Diagnostics;
using System.IO;
using System.Text.Encodings.Web;
using System.Text.Json;
using Axe.Windows.Automation;
using Axe.Windows.Automation.Data;

// AndroDos.Axe PROCESS REQUEST OUTPUT.json: scans the manager each time it has written the name of the screen it shows into REQUEST
// (MainWindow.Accessibility.cs, ScanFromOutsideAsync), and removes REQUEST for it to go on. Ends with the manager.
var process = Process.GetProcessById(int.Parse(args[0]));
var scanner = ScannerFactory.CreateScanner(Config.Builder.ForProcessId(process.Id).Build());
var screens = new List<object>();
while (!process.HasExited)
{
    if (!File.Exists(args[1])) { Thread.Sleep(20); continue; }
    var name = File.ReadAllText(args[1]);
    var watch = Stopwatch.StartNew();
    var found = new List<object>();
    string? failed = null;
    var windows = 0;
    try
    {
        var output = scanner.Scan(new ScanOptions(null, null));
        windows = output.WindowScanOutputs.Count;
        foreach (var error in output.WindowScanOutputs.SelectMany(x => x.Errors))
        {
            string Of(string property) => error.Element.Properties is { } all && all.TryGetValue(property, out var value) ? value : "";
            found.Add(new { Rule = error.Rule.ID.ToString(), error.Rule.Description, Name = Of("Name"), AutomationId = Of("AutomationId"), ClassName = Of("ClassName"), ControlType = Of("ControlType"),
                Bounds = Of("BoundingRectangle"), Parent = error.Element.Parent?.Properties is { } above && above.TryGetValue("AutomationId", out var id) ? id : "" });
        }
    }
    catch (Exception e) { failed = e.ToString(); }
    screens.Add(new { Screen = name, Windows = windows, Failed = failed, Milliseconds = watch.ElapsedMilliseconds, Problems = found });
    File.Delete(args[1]);
}
File.WriteAllText(args[2], JsonSerializer.Serialize(screens, new JsonSerializerOptions { WriteIndented = true, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping }));
