package com.androdos.appsfixture;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapRegionDecoder;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.Rect;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.system.Os;
import android.system.OsConstants;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;

/**
 * Pictures decoded from an app's own open file, as picture libraries read their
 * caches (Coil 3 in Metrolist showed none): every way that takes a descriptor.
 * Null when right.
 */
final class Pictures {
    private Pictures() {
    }

    /** Half red, half blue; the size tells the pictures apart. */
    private static byte[] png(int size) {
        Bitmap bitmap = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(Color.RED);
        for (int y = 0; y < size; y++) {
            for (int x = size / 2; x < size; x++) {
                bitmap.setPixel(x, y, Color.BLUE);
            }
        }
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        bitmap.compress(Bitmap.CompressFormat.PNG, 100, out);
        return out.toByteArray();
    }

    private static void look(StringBuilder wrong, String what, Bitmap got, int size) {
        if (got == null || got.getWidth() != size || got.getPixel(1, 1) != Color.RED || got.getPixel(size - 2, 1) != Color.BLUE) {
            wrong.append(what).append(": ").append(got == null ? "none" : got.getWidth() + " " + Integer.toHexString(got.getPixel(1, 1))).append("; ");
        }
    }

    private static Bitmap decode(ImageDecoder.Source source) throws IOException {
        return ImageDecoder.decodeBitmap(source, (decoder, info, from) -> decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE));
    }

    static String files(Context context) throws Exception {
        StringBuilder wrong = new StringBuilder();
        byte[] first = png(16), second = png(24);
        File one = new File(context.getCacheDir(), "picture"), two = new File(context.getCacheDir(), "pictures");
        try (FileOutputStream out = new FileOutputStream(one)) {
            out.write(first);
        }
        try (FileOutputStream out = new FileOutputStream(two)) {
            out.write(new byte[100]);
            out.write(first);
            out.write(second);
        }
        look(wrong, "file", decode(ImageDecoder.createSource(one)), 16);
        look(wrong, "address", decode(ImageDecoder.createSource(context.getContentResolver(), Uri.fromFile(one))), 16);
        int at = 100 + first.length;
        look(wrong, "part", decode(ImageDecoder.createSource(() ->
                new AssetFileDescriptor(ParcelFileDescriptor.open(two, ParcelFileDescriptor.MODE_READ_ONLY), at, second.length))), 24);
        try {
            // Its length ends the picture early: nothing is read beyond it.
            decode(ImageDecoder.createSource(() -> new AssetFileDescriptor(ParcelFileDescriptor.open(two, ParcelFileDescriptor.MODE_READ_ONLY), at, 20)));
            wrong.append("a cut picture was decoded; ");
        } catch (IOException expected) {
            // as on a device
        }
        try (FileInputStream in = new FileInputStream(two)) {
            Os.lseek(in.getFD(), 100, OsConstants.SEEK_SET);
            for (int time = 0; time < 2; time++) {
                look(wrong, "descriptor " + time, BitmapFactory.decodeFileDescriptor(in.getFD()), 16);
                if (Os.lseek(in.getFD(), 0, OsConstants.SEEK_CUR) != 100) {
                    wrong.append("the position moved; ");
                }
            }
            BitmapFactory.Options bounds = new BitmapFactory.Options();
            bounds.inJustDecodeBounds = true;
            BitmapFactory.decodeFileDescriptor(in.getFD(), null, bounds);
            if (bounds.outWidth != 16) {
                wrong.append("bounds ").append(bounds.outWidth).append("; ");
            }
        }
        try (FileInputStream in = new FileInputStream(one)) {
            BitmapRegionDecoder region = BitmapRegionDecoder.newInstance(in.getFD(), false);
            Bitmap part = region.decodeRegion(new Rect(8, 0, 16, 8), null);
            if (region.getWidth() != 16 || part.getWidth() != 8 || part.getPixel(1, 1) != Color.BLUE) {
                wrong.append("region ").append(region.getWidth()).append("; ");
            }
            region.recycle();
        }
        if (!one.delete() || !two.delete()) {
            wrong.append("a decoded file cannot be deleted; ");
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }
}
