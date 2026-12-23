using System.IO;
using System.Net.Http;
using System.Text;

namespace AndroDos.Desktop.Services;

/// <summary>The AndroDos report relay (services/report-relay): problem reports, the user's marks and the
/// compatibility list. A problem report is sent only by a click. Marks are sent by themselves once the user agreed
/// (<see cref="AndroDos.Core.MarkReports"/>). The list download and the daily update check (AndroDos.Core UpdateClient)
/// send nothing about the user or the apps. Settings turns each of them off.</summary>
public static class RelayEndpoints
{
    public const string Base = "https://androdos-report-relay.androdos.workers.dev";
    public const string Report = Base + "/v1/report";
    public const string Works = Base + "/v1/works";
    public const string Compat = Base + "/v1/compat";

    /// <summary>POST /v1/works with one mark. An answer that is not a success throws <see cref="InvalidOperationException"/> when
    /// <paramref name="strict"/> (the user is waiting for it).</summary>
    public static async Task<AndroDos.Core.MarkPost> PostMarkAsync(string json, bool strict, CancellationToken token)
    {
        using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(30) };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos");
        using var body = new StringContent(json, Encoding.UTF8, "application/json");
        using var response = await http.PostAsync(Works, body, token);
        if (response.IsSuccessStatusCode) return AndroDos.Core.MarkPost.Sent;
        if (strict)
        {
            var text = await response.Content.ReadAsStringAsync(token);
            throw new InvalidOperationException("HTTP " + (int)response.StatusCode + (text.Length > 200 ? "" : ": " + text));
        }
        return (int)response.StatusCode switch { 400 => AndroDos.Core.MarkPost.Refused, 429 => AndroDos.Core.MarkPost.TooMany, _ => AndroDos.Core.MarkPost.Failed };
    }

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
