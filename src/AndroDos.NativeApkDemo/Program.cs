using System.Diagnostics;
using System.Buffers.Binary;
using System.Text;
using System.Text.Json;

namespace AndroDos.NativeApkDemo;

internal static class Program
{
    private static void ValidateEngine(JsonElement root, string abi)
    {
        long Number(string name) => root.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetInt64(out var n)
            ? n : throw new InvalidDataException("Missing numeric engine result: " + name);
        ulong Unsigned(string name) => root.TryGetProperty(name, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetUInt64(out var n)
            ? n : throw new InvalidDataException("Missing unsigned engine result: " + name);
        bool Boolean(string name) => root.TryGetProperty(name, out var v) && v.ValueKind is JsonValueKind.True or JsonValueKind.False
            ? v.GetBoolean() : throw new InvalidDataException("Missing boolean engine result: " + name);
        if (root.ValueKind != JsonValueKind.Object || Number("protocol") != 1 || Number("appcontainer") != 1 ||
            Number("sid_match") != 1 || !Boolean("native_activity") || !Boolean("guest_executed") || Boolean("art") || Boolean("jni") ||
            !Boolean("passed") || !Boolean("profiles_removed") || !Boolean("workspace_removed") || Number("api_errors") != 0 ||
            Number("frames") < 1 || Number("callbacks") < 2 || Number("log_calls") < 1 || Unsigned("frame_checksum") == 0 ||
            Number("width") != 256 || Number("height") != 192 || Number("machine") != (abi == "x86_64" ? 62 : 183) ||
            Number("host_read") != -5 || Number("peer_read") != -5)
            throw new InvalidDataException("Engine result did not prove the required isolated NativeActivity acceptance conditions");
    }

    private static void ValidateFrame(string file, string variant)
    {
        using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (stream.Length is < 54 or > 1024 * 1024) throw new InvalidDataException("Invalid bounded frame screenshot");
        byte[] data = new byte[checked((int)stream.Length)]; stream.ReadExactly(data);
        uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(at, 4));
        ushort U16(int at) => BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(at, 2));
        uint offset = U32(10);
        if (data[0] != 'B' || data[1] != 'M' || U32(14) < 40 || U32(18) != 256 || U32(22) != 192 ||
            U16(26) != 1 || U16(28) != 32 || U32(30) != 0 || offset < 54 || offset > data.Length ||
            256 * 192 * 4 > data.Length - offset || variant is not ("a" or "b"))
            throw new InvalidDataException("Expected 256x192 bottom-up BGRA client-surface BMP");
        byte red = variant == "a" ? (byte)0x20 : (byte)0xd0;
        byte blue = variant == "a" ? (byte)0xd0 : (byte)0x20;
        for (int y = 0; y < 192; ++y)
            for (int x = 0; x < 256; ++x)
            {
                int at = checked((int)offset + (191 - y) * 256 * 4 + x * 4);
                // Alpha from actual GDI surface readback is unspecified; RGB must all match the guest program.
                if (data[at] != blue || data[at + 1] != ((x + y) & 255) || data[at + 2] != red)
                    throw new InvalidDataException("Captured surface does not match the selected APK's native RGB program");
            }
    }
    private static async Task<(string Text, bool Overflow)> Drain(StreamReader reader)
    {
        const int limit = 1024 * 1024;
        var result = new StringBuilder();
        var buffer = new char[4096];
        bool overflow = false;
        int count;
        while ((count = await reader.ReadAsync(buffer)) != 0)
        {
            int take = Math.Min(count, limit - result.Length);
            if (take != count) overflow = true;
            if (take > 0) result.Append(buffer, 0, take);
        }
        return (result.ToString(), overflow);
    }

    public static async Task<int> Main(string[] args)
    {
        string? staging = null;
        bool engineInvoked = false;
        try
        {
            if (args.Length != 7 || args[1] != "--engine" || args[3] != "--abi" || args[5] != "--output")
                throw new ArgumentException("Usage: AndroDos.NativeApkDemo APK --engine ENGINE --abi x86_64|arm64-v8a --output FRESH_DIRECTORY");
            var prepared = NativeApk.Prepare(Path.GetFullPath(args[0]), args[4], NativeApkTrust.Entries);
            var output = Path.GetFullPath(args[6]);
            if (Directory.Exists(output) || File.Exists(output)) throw new IOException("Output must be a fresh directory");
            var parent = Directory.GetParent(output)?.FullName ?? throw new IOException("Output has no parent");
            Directory.CreateDirectory(parent);
            staging = Path.Combine(parent, ".androdos-native-stage-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(staging);
            var library = Path.Combine(staging, "activity.so");
            await File.WriteAllBytesAsync(library, prepared.Library);
            // Retain a read-only sharing handle through engine exit: mutation/deletion cannot race staging.
            await using var hold = new FileStream(library, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (Convert.ToHexStringLower(await System.Security.Cryptography.SHA256.HashDataAsync(hold)) != prepared.LibrarySha256)
                throw new InvalidDataException("Staged native library changed");
            string engine = Path.GetFullPath(args[2]);
            if (!File.Exists(engine)) throw new FileNotFoundException("Native engine executable missing");
            var start = new ProcessStartInfo(engine) { UseShellExecute = false, RedirectStandardOutput = true,
                RedirectStandardError = true, CreateNoWindow = true };
            start.ArgumentList.Add("native-activity");
            start.ArgumentList.Add(library);
            start.ArgumentList.Add(output);
            using var process = Process.Start(start) ?? throw new IOException("Cannot start native engine");
            engineInvoked = true;
            var stdoutTask = Drain(process.StandardOutput);
            var stderrTask = Drain(process.StandardError);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(45));
            try { await Task.WhenAll(process.WaitForExitAsync(), stdoutTask, stderrTask).WaitAsync(timeout.Token); }
            catch (OperationCanceledException)
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree: true); } catch (InvalidOperationException) { }
                process.StandardOutput.Dispose(); process.StandardError.Dispose();
                try { await Task.WhenAll(stdoutTask, stderrTask).WaitAsync(TimeSpan.FromSeconds(2)); } catch (Exception) { }
                throw new TimeoutException("Native acceptance process/output deadline exceeded");
            }
            var stdout = await stdoutTask;
            var stderr = await stderrTask;
            if (stdout.Overflow || stderr.Overflow) throw new InvalidDataException("Engine output exceeded bounded report capacity");
            if (process.ExitCode != 0) throw new IOException("Native engine failed: " + stderr.Text + stdout.Text);
            using var document = JsonDocument.Parse(stdout.Text);
            ValidateEngine(document.RootElement, args[4]);
            ValidateFrame(Path.Combine(output, "frame.bmp"), prepared.Trust.Variant);
            var response = new {
                kind = "Signed native-only APK development-fixture execution",
                package = prepared.Manifest.Package, activity = prepared.Manifest.Activity,
                library_entry = prepared.Entry, apk_sha256 = prepared.ApkSha256, library_sha256 = prepared.LibrarySha256,
                signer_certificate_sha256 = prepared.Trust.CertificateSha256, variant = prepared.Trust.Variant,
                build_approved_signature_verified_fixture = true, engine_invoked = true,
                java_art_supported = false, jni_supported = false,
                scope = "Only compiled-in official-apksigner-verified NativeActivity fixtures; VM/JNI fields unavailable",
                engine = document.RootElement.Clone()
            };
            Directory.CreateDirectory(output);
            string report = JsonSerializer.Serialize(response, new JsonSerializerOptions { WriteIndented = true });
            await File.WriteAllTextAsync(Path.Combine(output, "apk-execution.json"), report);
            Console.WriteLine(JsonSerializer.Serialize(response));
            return 0;
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(JsonSerializer.Serialize(new { status = "rejected", engine_invoked = engineInvoked,
                error = error.Message, java_art_supported = false }));
            return 1;
        }
        finally
        {
            if (staging is not null) { try { Directory.Delete(staging, recursive: true); } catch (IOException) { } catch (UnauthorizedAccessException) { } }
        }
    }
}
