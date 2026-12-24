using System.Buffers.Binary;

namespace AndroDos.Core;

/// <summary>
/// A picture of the user's in the webcam's place, for one app: DATA_ROOT\{app id}\camera-picture.bin, which the app cannot
/// write or read. "ADCP", width and height as 32-bit little-endian numbers, then rows of B, G, R, x from the top
/// (engine/src/camera_frame.h). While it is there the app's camera gives this picture and no webcam is opened; the user's
/// decision about the camera counts all the same. A running app gets a change within about a second.
/// </summary>
public static class CameraPicture
{
    /// <summary>The longest side the engine takes; the manager makes larger pictures smaller.</summary>
    public const int MaxSide = 1920;
    private const int Header = 12;

    public static bool IsSet(AppPaths paths, ManagedApp app) => File.Exists(paths.CameraPicture(app));

    public static void Set(AppPaths paths, ManagedApp app, int width, int height, ReadOnlySpan<byte> bgrx)
    {
        if (width is < 1 or > MaxSide || height is < 1 or > MaxSide || bgrx.Length != width * height * 4) throw new ArgumentException("A picture of up to 1920 x 1920 pixels, 32 bits each.");
        Directory.CreateDirectory(paths.Data(app));
        var file = paths.CameraPicture(app);
        var next = file + ".new";
        try
        {
            using (var stream = new FileStream(next, FileMode.Create, FileAccess.Write, FileShare.None))
            {
                Span<byte> header = stackalloc byte[Header];
                "ADCP"u8.CopyTo(header);
                BinaryPrimitives.WriteInt32LittleEndian(header[4..], width);
                BinaryPrimitives.WriteInt32LittleEndian(header[8..], height);
                stream.Write(header);
                stream.Write(bgrx);
            }
            File.Move(next, file, overwrite: true);  // the engine never sees half a picture
        }
        finally { File.Delete(next); }
    }

    /// <summary>The picture as it was kept; null when there is none, or a file the engine would not take.</summary>
    public static (int Width, int Height, byte[] Bgrx)? Read(AppPaths paths, ManagedApp app)
    {
        if (!IsSet(paths, app)) return null;
        using var stream = new FileStream(paths.CameraPicture(app), FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        if (stream.Length is < Header or > Header + (long)MaxSide * MaxSide * 4) return null;
        var data = new byte[stream.Length];
        stream.ReadExactly(data);
        int width = BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(4)), height = BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(8));
        if (!data.AsSpan(0, 4).SequenceEqual("ADCP"u8) || width is < 1 or > MaxSide || height is < 1 or > MaxSide || data.Length != Header + width * height * 4) return null;
        return (width, height, data[Header..]);
    }

    public static void Clear(AppPaths paths, ManagedApp app) => File.Delete(paths.CameraPicture(app));
}
