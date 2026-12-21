using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json.Nodes;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Builds an honest live preview of Core's ProblemReport (including Core's real redaction)
/// and writes a user-filtered ZIP when the user unticks any report section.
/// Never uploads anything to the network.
/// </summary>
public sealed class ProblemReportDraft
{
    public string AppSectionJson { get; init; } = string.Empty;
    public int AppSectionBytes { get; init; }
    public string EnvSectionJson { get; init; } = string.Empty;
    public int EnvSectionBytes { get; init; }
    public string LogsPreviewText { get; init; } = string.Empty;
    public int LogsTotalBytes { get; init; }
    public int LaunchCount { get; init; }
    public int CrashCount { get; init; }
    public string RedactedNote { get; init; } = string.Empty;
}

public static class ProblemReportPreviewBuilder
{
    private const int MaxPreviewLogChars = 16_000;

    public static ProblemReportDraft BuildDraft(AppPaths paths, ManagedApp app, string? userNote)
    {
        var launches = ProblemReport.Launches(paths, app).Take(ProblemReport.MaxLaunches).ToList();
        var crashes = launches.Count(x => x.ExitCode is not null and not 0);

        var tempZip = Path.Combine(paths.Staging, "preview-" + Guid.NewGuid().ToString("N") + ".zip");
        try
        {
            ProblemReport.Create(paths, app, tempZip, userNote);
            using var zip = ZipFile.OpenRead(tempZip);

            var reportEntry = zip.GetEntry("report.json");
            var reportJson = reportEntry is not null ? ReadEntryText(reportEntry) : "{}";
            var rootNode = JsonNode.Parse(reportJson)?.AsObject() ?? new JsonObject();

            var appObj = new JsonObject();
            if (rootNode["App"] is JsonNode appNode) appObj["App"] = appNode.DeepClone();
            var appJson = appObj.ToJsonString(JsonFiles.Options);

            var envObj = new JsonObject();
            foreach (var key in new[] { "Product", "ProductVersion", "OS", "Architecture", "Engine", "CreatedUtc" })
            {
                if (rootNode[key] is JsonNode node) envObj[key] = node.DeepClone();
            }
            var envJson = envObj.ToJsonString(JsonFiles.Options);

            var redactedNote = rootNode["UserNote"]?.GetValue<string>() ?? string.Empty;

            var logsBuilder = new StringBuilder();
            var logsTotalBytes = 0;

            if (rootNode["Launches"] is JsonNode launchesNode)
            {
                var launchesJson = new JsonObject { ["Launches"] = launchesNode.DeepClone() }.ToJsonString(JsonFiles.Options);
                logsTotalBytes += Encoding.UTF8.GetByteCount(launchesJson);
                logsBuilder.AppendLine(launchesJson);
            }

            foreach (var entry in zip.Entries.Where(e => e.FullName.StartsWith("logs/", StringComparison.OrdinalIgnoreCase))
                                             .OrderBy(e => e.FullName, StringComparer.Ordinal))
            {
                var text = ReadEntryText(entry);
                logsTotalBytes += Encoding.UTF8.GetByteCount(text);
                if (logsBuilder.Length < MaxPreviewLogChars)
                {
                    logsBuilder.AppendLine();
                    logsBuilder.AppendLine($"--- {entry.FullName} ---");
                    var remaining = MaxPreviewLogChars - logsBuilder.Length;
                    if (text.Length > remaining)
                    {
                        logsBuilder.Append(text.AsSpan(0, Math.Max(0, remaining)));
                        logsBuilder.AppendLine();
                        logsBuilder.AppendLine($"[התצוגה המקדימה קוצרה — הקובץ המלא יישמר בתוך ארכיון ה-ZIP ({FormatHelper.FormatBytes(text.Length)})]");
                    }
                    else
                    {
                        logsBuilder.AppendLine(text);
                    }
                }
            }

            if (logsBuilder.Length == 0)
            {
                logsBuilder.AppendLine("(אין עדיין יומני הרצה מקומיים לאפליקציה זו)");
            }

            return new ProblemReportDraft
            {
                AppSectionJson = appJson,
                AppSectionBytes = Encoding.UTF8.GetByteCount(appJson),
                EnvSectionJson = envJson,
                EnvSectionBytes = Encoding.UTF8.GetByteCount(envJson),
                LogsPreviewText = logsBuilder.ToString().TrimEnd(),
                LogsTotalBytes = logsTotalBytes,
                LaunchCount = launches.Count,
                CrashCount = crashes,
                RedactedNote = redactedNote
            };
        }
        finally
        {
            try { if (File.Exists(tempZip)) File.Delete(tempZip); }
            catch { }
        }
    }

    public static string BuildCombinedPreview(
        ProblemReportDraft draft,
        bool includeApp,
        bool includeEnv,
        bool includeLogs,
        string? notePreview = null)
    {
        var sb = new StringBuilder();
        var note = (notePreview ?? draft.RedactedNote).Trim();
        if (!string.IsNullOrEmpty(note))
        {
            sb.AppendLine($"UserNote: {note}");
            sb.AppendLine();
        }
        if (includeApp)
        {
            sb.AppendLine(draft.AppSectionJson);
            sb.AppendLine();
        }
        if (includeEnv)
        {
            sb.AppendLine(draft.EnvSectionJson);
            sb.AppendLine();
        }
        if (includeLogs)
        {
            sb.AppendLine(draft.LogsPreviewText);
        }

        var result = sb.ToString().Trim();
        return string.IsNullOrEmpty(result)
            ? "(לא סומן אף פריט לכלול בדוח. סמנו לפחות פריט אחד למעלה.)"
            : result;
    }

    public static string SaveReport(
        LibraryService library,
        ManagedApp app,
        string targetZipPath,
        string? userNote,
        bool includeApp,
        bool includeEnv,
        bool includeLogs)
    {
        targetZipPath = Path.GetFullPath(targetZipPath);
        if (!targetZipPath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException("The problem report must be saved as a .zip file.");
        }

        if (includeApp && includeEnv && includeLogs)
        {
            return library.CreateProblemReport(app.Id, targetZipPath, userNote);
        }

        Directory.CreateDirectory(Path.GetDirectoryName(targetZipPath)!);

        // Build Core's canonical redacted report first, then strip only unchecked sections.
        var fullTemp = Path.Combine(library.Paths.Staging, "report-src-" + Guid.NewGuid().ToString("N") + ".zip");
        var filteredTemp = targetZipPath + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            library.CreateProblemReport(app.Id, fullTemp, userNote);
            using (var source = ZipFile.OpenRead(fullTemp))
            using (var dest = ZipFile.Open(filteredTemp, ZipArchiveMode.Create))
            {
                var reportEntry = source.GetEntry("report.json");
                if (reportEntry is not null)
                {
                    var root = JsonNode.Parse(ReadEntryText(reportEntry))?.AsObject() ?? new JsonObject();
                    if (!includeApp) root.Remove("App");
                    if (!includeEnv)
                    {
                        root.Remove("ProductVersion");
                        root.Remove("OS");
                        root.Remove("Architecture");
                        root.Remove("Engine");
                    }
                    if (!includeLogs) root.Remove("Launches");
                    root["IncludedSections"] = new JsonObject
                    {
                        ["AppDetails"] = includeApp,
                        ["SystemAndEngine"] = includeEnv,
                        ["RedactedLogs"] = includeLogs
                    };
                    WriteEntryText(dest, "report.json", root.ToJsonString(JsonFiles.Options));
                }

                if (includeLogs)
                {
                    foreach (var entry in source.Entries.Where(e => e.FullName.StartsWith("logs/", StringComparison.OrdinalIgnoreCase)))
                    {
                        WriteEntryText(dest, entry.FullName, ReadEntryText(entry));
                    }
                }
            }

            File.Move(filteredTemp, targetZipPath, true);
            return targetZipPath;
        }
        finally
        {
            try { if (File.Exists(fullTemp)) File.Delete(fullTemp); } catch { }
            try { if (File.Exists(filteredTemp)) File.Delete(filteredTemp); } catch { }
        }
    }

    private static string ReadEntryText(ZipArchiveEntry entry)
    {
        using var reader = new StreamReader(entry.Open(), Encoding.UTF8);
        return reader.ReadToEnd();
    }

    private static void WriteEntryText(ZipArchive zip, string name, string content)
    {
        using var writer = new StreamWriter(zip.CreateEntry(name, CompressionLevel.Optimal).Open(), new UTF8Encoding(false));
        writer.Write(content);
    }
}
