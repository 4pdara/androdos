using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>A picture file of the user's as pixels: turned as it was taken, and no larger than the engine takes.</summary>
public static class PictureFile
{
    private const long LargestFile = 100L * 1024 * 1024;
    private const int LargestSide = 20000;

    public static (int Width, int Height, byte[] Bgrx) Load(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (stream.Length > LargestFile) throw new InvalidDataException("The file is larger than 100 MB.");
        // What Windows cannot decode comes as one of several exceptions.
        try
        {
            var frame = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat | BitmapCreateOptions.DelayCreation, BitmapCacheOption.None).Frames[0];
            if (frame.PixelWidth is < 1 or > LargestSide || frame.PixelHeight is < 1 or > LargestSide) throw new InvalidDataException("The picture's size is not supported.");
            var (turn, mirror) = Orientation(frame);
            var scale = Math.Min(1.0, (double)CameraPicture.MaxSide / Math.Max(frame.PixelWidth, frame.PixelHeight));
            var changes = new TransformGroup();
            changes.Children.Add(new ScaleTransform(mirror ? -scale : scale, scale));
            changes.Children.Add(new RotateTransform(turn));
            // See-through parts are white, as on paper.
            BitmapSource picture = new FormatConvertedBitmap(new TransformedBitmap(frame, changes), PixelFormats.Pbgra32, null, 0);
            int width = Math.Min(picture.PixelWidth, CameraPicture.MaxSide), height = Math.Min(picture.PixelHeight, CameraPicture.MaxSide);
            var pixels = new byte[width * height * 4];
            picture.CopyPixels(new Int32Rect(0, 0, width, height), pixels, width * 4, 0);
            for (var i = 0; i < pixels.Length; i += 4)
            {
                var white = 255 - pixels[i + 3];
                for (var c = 0; c < 3; c++) pixels[i + c] = (byte)Math.Min(255, pixels[i + c] + white);
                pixels[i + 3] = 255;
            }
            return (width, height, pixels);
        }
        catch (Exception error) when (error is NotSupportedException or FileFormatException or OverflowException or ArgumentException or System.Runtime.InteropServices.COMException)
        {
            throw new InvalidDataException("Windows cannot read this picture.", error);
        }
    }

    /// <summary>How a camera was held (EXIF): degrees clockwise, after a mirroring from left to right.</summary>
    private static (int Turn, bool Mirror) Orientation(BitmapFrame frame)
    {
        object? value = null;
        try
        {
            if (frame.Metadata is BitmapMetadata metadata)
                value = metadata.GetQuery("/app1/ifd/{ushort=274}") ?? metadata.GetQuery("/ifd/{ushort=274}");
        }
        catch (Exception error) when (error is NotSupportedException or InvalidOperationException or ArgumentException or IOException or System.Runtime.InteropServices.COMException) { }
        return value is not ushort way ? (0, false) : way switch
        {
            2 => (0, true), 3 => (180, false), 4 => (180, true), 5 => (270, true), 6 => (90, false), 7 => (90, true), 8 => (270, false), _ => (0, false)
        };
    }

    /// <summary>For the smoke run: what Load makes of a picture held sideways, a see-through one, a large one and a file that is none.</summary>
    public static string SelfCheck(string file)
    {
        static string At((int Width, int Height, byte[] Bgrx) p, int x, int y) => string.Concat(new[] { 2, 1, 0 }.Select(c => p.Bgrx[(y * p.Width + x) * 4 + c] > 127 ? '1' : '0'));
        void Save(BitmapEncoder encoder, int width, int height, Func<int, uint> colour, BitmapMetadata? metadata = null)
        {
            var pixels = new uint[width * height];
            for (var i = 0; i < pixels.Length; i++) pixels[i] = colour(i % width);
            encoder.Frames.Add(BitmapFrame.Create(BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, width * 4), null, metadata, null));
            using var stream = File.Create(file);
            encoder.Save(stream);
        }
        try
        {
            // Red at the left and blue at the right, held so that the left is up (orientation 6).
            var held = new BitmapMetadata("jpg");
            held.SetQuery("/app1/ifd/{ushort=274}", (ushort)6);
            Save(new JpegBitmapEncoder { QualityLevel = 100 }, 64, 32, x => x < 32 ? 0xFFFF0000 : 0xFF0000FF, held);
            var turned = Load(file);
            var text = $"turned {turned.Width}x{turned.Height} {At(turned, 16, 8)} {At(turned, 16, 56)}";
            Save(new PngBitmapEncoder(), 8, 8, x => x < 4 ? 0x00000000u : 0xFF008000);
            var clear = Load(file);
            text += $"; clear {At(clear, 1, 4)} {At(clear, 6, 4)}";
            Save(new PngBitmapEncoder(), 4000, 1000, _ => 0xFFFFFFFF);
            var large = Load(file);
            text += $"; large {large.Width}x{large.Height}";
            File.WriteAllText(file, "not a picture");
            try { Load(file); text += "; read a text"; } catch (InvalidDataException) { text += "; refused"; }
            return text;
        }
        catch (Exception error) { return error.GetType().Name + ": " + error.Message; }
        finally { File.Delete(file); }
    }

    public static BitmapSource Shown(int width, int height, byte[] bgrx)
    {
        var picture = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgr32, null, bgrx, width * 4);
        picture.Freeze();
        return picture;
    }
}
