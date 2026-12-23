using System.Net.Http.Headers;

namespace AndroDos.Core;

/// <summary>The form a problem report is sent in: "meta" (JSON) and "report" (the ZIP).</summary>
public static class ReportForm
{
    /// <summary>The names stand in quotes: .NET writes them without by default, and the report service's
    /// form reader refuses the whole form then (every report of the betas before 0.2.0-beta.11).</summary>
    public static MultipartFormDataContent Create(string meta, byte[] zip) => new()
    {
        Part(new StringContent(meta), "meta"),
        Part(new ByteArrayContent(zip) { Headers = { ContentType = new("application/zip") } }, "report", "report.zip"),
    };

    static HttpContent Part(HttpContent content, string name, string? file = null)
    {
        content.Headers.ContentDisposition = new ContentDispositionHeaderValue("form-data") { Name = $"\"{name}\"" };
        if (file is not null) content.Headers.ContentDisposition.FileName = $"\"{file}\"";
        return content;
    }
}
