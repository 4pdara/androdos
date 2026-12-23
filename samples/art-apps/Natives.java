// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.ImageFormat;
import android.graphics.Paint;
import android.graphics.PaintFlagsDrawFilter;
import android.graphics.Rect;
import android.graphics.YuvImage;
import android.hardware.HardwareBuffer;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.MediaDrm;
import android.media.MediaMetadataRetriever;
import android.media.UnsupportedSchemeException;
import android.media.audiofx.Visualizer;
import android.os.Parcel;
import android.os.SystemClock;
import android.text.AndroidCharacter;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.AsynchronousSocketChannel;
import java.nio.file.FileSystems;
import java.util.Arrays;
import java.util.UUID;
import java.util.prefs.Preferences;

/**
 * Public APIs whose native methods nobody had registered before beta 11
 * (scripts/framework-natives-audit.py finds them): each answers as a device
 * does, or as one without the feature does. Null when right.
 */
@SuppressWarnings("deprecation")
final class Natives {
    private Natives() {
    }

    static String text() {
        char[] mirrored = "(a<".toCharArray();
        boolean changed = AndroidCharacter.mirror(mirrored, 0, 3);
        byte[] directions = new byte[2], widths = new byte[2];
        AndroidCharacter.getDirectionalities("a\u05D0".toCharArray(), directions, 2);
        AndroidCharacter.getEastAsianWidths("A\u4E2D".toCharArray(), 0, 2, widths);
        String got = AndroidCharacter.getMirror('(') + new String(mirrored) + changed + Arrays.toString(directions) + Arrays.toString(widths)
                + AndroidCharacter.getEastAsianWidth('\uFF21');
        return got.equals("))a>true[0, 1][4, 5]3") ? null : got;
    }

    static String drawing() throws IOException {
        byte[] yuv = new byte[16 * 16 * 3 / 2];
        Arrays.fill(yuv, (byte) 128);
        ByteArrayOutputStream jpeg = new ByteArrayOutputStream();
        boolean pressed = new YuvImage(yuv, ImageFormat.NV21, 16, 16, null).compressToJpeg(new Rect(0, 0, 16, 16), 90, jpeg);
        ByteBuffer read = ByteBuffer.wrap(jpeg.toByteArray()).asReadOnlyBuffer();  // no array: read through the buffer
        Bitmap grey = ImageDecoder.decodeBitmap(ImageDecoder.createSource(read), (decoder, info, source) -> decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE));
        int middle = Color.red(grey.getPixel(8, 8));
        Bitmap drawn = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(drawn);
        canvas.setDrawFilter(new PaintFlagsDrawFilter(Paint.ANTI_ALIAS_FLAG, 0));
        Paint blue = new Paint(Paint.ANTI_ALIAS_FLAG);
        blue.setColor(Color.BLUE);
        canvas.drawRect(1, 1, 7, 7, blue);
        return pressed && grey.getWidth() == 16 && Math.abs(middle - 128) < 4 && drawn.getPixel(4, 4) == Color.BLUE ? null
                : pressed + " " + grey.getWidth() + " " + middle + " " + Integer.toHexString(drawn.getPixel(4, 4));
    }

    static String absent(Context context) {
        StringBuilder wrong = new StringBuilder();
        UUID widevine = new UUID(0xEDEF8BA979D64ACEL, 0xA3C827DCD51D21EDL);
        if (MediaDrm.isCryptoSchemeSupported(widevine)) {
            wrong.append("a DRM scheme; ");
        }
        try {
            new MediaDrm(widevine);
            wrong.append("a MediaDrm; ");
        } catch (UnsupportedSchemeException expected) {
            // as on a device without it
        }
        try {
            new Visualizer(0);
            wrong.append("a Visualizer; ");
        } catch (RuntimeException expected) {
            // no effects in Windows' mixer
        }
        AudioFormat format = new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_MP3).setSampleRate(44100).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build();
        if (AudioManager.isOffloadedPlaybackSupported(format, new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build())) {
            wrong.append("offload; ");
        }
        if (AudioManager.isHapticPlaybackSupported()) {
            wrong.append("haptics; ");
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    static String parcels() {
        Parcel parcel = Parcel.obtain();
        long now = SystemClock.uptimeMillis();
        MotionEvent.obtain(now, now, MotionEvent.ACTION_MOVE, 12.5f, 34f, 0).writeToParcel(parcel, 0);
        KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD).writeToParcel(parcel, 0);
        parcel.writeParcelable(HardwareBuffer.create(20, 10, HardwareBuffer.RGBA_8888, 1, HardwareBuffer.USAGE_CPU_READ_OFTEN | HardwareBuffer.USAGE_CPU_WRITE_OFTEN), 0);
        parcel.setDataPosition(0);
        MotionEvent motion = MotionEvent.CREATOR.createFromParcel(parcel);
        KeyCharacterMap keys = KeyCharacterMap.CREATOR.createFromParcel(parcel);
        HardwareBuffer buffer = parcel.readParcelable(HardwareBuffer.class.getClassLoader());
        parcel.recycle();
        String got = motion.getAction() + " " + motion.getX() + " " + motion.getY() + " " + motion.getEventTime() + " " + (char) keys.get(KeyEvent.KEYCODE_A, 0)
                + " " + buffer.getWidth() + "x" + buffer.getHeight();
        return got.equals("2 12.5 34.0 " + now + " a 20x10") ? null : got;
    }

    static String libcore(Context context) throws Exception {
        StringBuilder wrong = new StringBuilder();
        if (System.console() != null) {
            wrong.append("a console; ");
        }
        // By default they belong in /.java (user.home is empty), which no app can write on a device either:
        // an app that uses them names a folder of its own first.
        File home = new File(context.getFilesDir(), "java preferences");
        home.mkdirs();
        System.setProperty("java.util.prefs.userRoot", home.getPath());
        Preferences preferences = Preferences.userRoot().node("androdos");
        preferences.put("key", "value");
        preferences.flush();
        if (!"value".equals(preferences.get("key", null)) || !new File(home, ".java/.userPrefs/androdos/prefs.xml").isFile()) {
            wrong.append("no preference; ");
        }
        try {
            FileSystems.getDefault().newWatchService().close();
            wrong.append("a watch service; ");
        } catch (IOException expected) {
            // no inotify
        }
        try {
            AsynchronousSocketChannel.open().close();
            wrong.append("an asynchronous socket; ");
        } catch (IOException expected) {
            // no epoll
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    /** One second of silence, 8 kHz, 16 bit mono, as a WAV file. */
    static String metadata(Context context) throws IOException {
        File file = new File(context.getCacheDir(), "second.wav");
        ByteBuffer wav = ByteBuffer.allocate(44 + 16000).order(ByteOrder.LITTLE_ENDIAN);
        wav.put("RIFF".getBytes()).putInt(36 + 16000).put("WAVEfmt ".getBytes()).putInt(16).putShort((short) 1).putShort((short) 1)
                .putInt(8000).putInt(16000).putShort((short) 2).putShort((short) 16).put("data".getBytes()).putInt(16000);
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(wav.array());
        }
        MediaMetadataRetriever retriever = new MediaMetadataRetriever();
        try {
            retriever.setDataSource(file.getPath());
            String got = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION) + " "
                    + retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_HAS_AUDIO) + " " + retriever.getFrameAtTime();
            return got.equals("1000 yes null") ? null : got;
        } finally {
            retriever.release();
        }
    }
}
