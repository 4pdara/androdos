using System.IO;
using System.Net.Http;
using System.Text;

namespace AndroDos.Desktop.Services;

/// <summary>The AndroDos report relay (services/report-relay): problem reports, "works" reports and the
/// compatibility list. Nothing is sent without the user's click, except the list download and
/// the daily update check (AndroDos.Core UpdateClient), which the user can turn off in Settings and which send nothing
/// about the user or the apps.</summary>
public static class RelayEndpoints
{
    public const string Base = "https://androdos-report-relay.androdos.workers.dev";
    public const string Report = Base + "/v1/report";
    public const string Works = Base + "/v1/works";
    public const string Compat = Base + "/v1/compat";

    /// <summary>GET /v1/compat, at most <see cref="AndroDos.Core.CompatList.MaxBytes"/> bytes. Throws on any failure
    /// (the caller keeps its cache).</summary>
    public static async Task<string> DownloadCompatAsync(CancellationToken token)
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(20) };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos");
        using var response = await http.GetAsync(Compat, HttpCompletionOption.ResponseHeadersRead, token);
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(token);
        var buffer = new MemoryStream();
        var chunk = new byte[16384];
        int read;
        while ((read = await stream.ReadAsync(chunk, token)) > 0)
        {
            if (buffer.Length + read > AndroDos.Core.CompatList.MaxBytes) throw new InvalidDataException("The compatibility list is too large.");
            buffer.Write(chunk, 0, read);
        }
        return Encoding.UTF8.GetString(buffer.ToArray());
    }
}
