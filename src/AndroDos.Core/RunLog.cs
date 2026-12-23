using System.Text;

namespace AndroDos.Core;

/// <summary>
/// The log of one run on disk, with a bounded size: when it is full, its middle goes, so a run of hours still
/// has its start and its end, where a crash is written. Every line reaches the file at once, without personal
/// details (<see cref="LogPrivacy"/>).
/// </summary>
public sealed class RunLog : IDisposable
{
    private readonly FileStream file;
    private readonly Encoder encoder = new UTF8Encoding(false).GetEncoder();
    private readonly int max;
    private readonly Action<string>? lines;
    private readonly StringBuilder line = new();  // the last one, until it is whole
    private const int MaxLine = 64 * 1024;

    /// <param name="lines">Is given the lines too, before their personal details are covered.</param>
    public RunLog(string path, int max = 8 * 1024 * 1024, Action<string>? lines = null)
    {
        this.lines = lines;
        this.max = max;
        file = new FileStream(path, FileMode.Create, FileAccess.ReadWrite, FileShare.Read);
    }

    public async Task WriteAsync(ReadOnlyMemory<char> text)
    {
        line.Append(text.Span);
        var all = line.ToString();
        var whole = all.Length > MaxLine ? all.Length : all.LastIndexOf('\n') + 1;
        if (whole == 0) return;
        line.Clear().Append(all, whole, all.Length - whole);
        lines?.Invoke(all[..whole]);
        await WriteLinesAsync(LogPrivacy.MaskAll(all[..whole]).AsMemory());
    }

    private async Task WriteLinesAsync(ReadOnlyMemory<char> text)
    {
        var bytes = new byte[Encoding.UTF8.GetMaxByteCount(text.Length + 1)];
        var count = encoder.GetBytes(text.Span, bytes, flush: false);
        if (file.Length + count > max) await ShortenAsync();
        await file.WriteAsync(bytes.AsMemory(0, count));
        await file.FlushAsync();
    }

    /// <summary>Keeps the first eighth and the last half, both of whole lines.</summary>
    private async Task ShortenAsync()
    {
        var all = new byte[file.Length];
        file.Position = 0;
        await file.ReadExactlyAsync(all);
        var head = Array.LastIndexOf(all, (byte)'\n', Math.Min(all.Length - 1, max / 8)) + 1;
        var tail = Array.IndexOf(all, (byte)'\n', Math.Max(head, all.Length - max / 2)) + 1;
        if (tail == 0) tail = Math.Max(head, all.Length - max / 2);
        file.SetLength(head);
        file.Position = head;
        await file.WriteAsync(Encoding.UTF8.GetBytes("[AndroDos: a part of this log was omitted]\n"));
        await file.WriteAsync(all.AsMemory(tail));
    }

    public void Dispose()
    {
        try { if (line.Length > 0) file.Write(Encoding.UTF8.GetBytes(LogPrivacy.Mask(line.ToString()))); }
        catch (IOException) { /* the disk is full: the lines before are there */ }
        file.Dispose();
    }
}
