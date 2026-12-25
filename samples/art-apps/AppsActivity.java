// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapRegionDecoder;
import android.graphics.Camera;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.MediaStore;
import android.provider.Settings;
import android.system.Os;
import android.util.Xml;
import android.view.Gravity;
import android.view.View;
import android.widget.PopupWindow;
import android.widget.TextView;
import android.widget.Toast;

import org.xml.sax.Attributes;
import org.xml.sax.helpers.DefaultHandler;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.math.BigInteger;
import java.net.NetworkInterface;
import java.nio.MappedByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Things real apps do that failed in beta 5, one after the other; each writes
 * "name=ok" (or what went wrong) to files/apps.txt, the last line is end=1.
 * scripts/apps-windows-tests.py drives the parts that need the user (Back,
 * Windows' Save dialog, the question before a link opens).
 */
public class AppsActivity extends Activity {
    private static final int SAVE = 7;
    private final Handler main = new Handler(Looper.getMainLooper());
    private AlertDialog dialog;
    private int step = -1;

    static synchronized void record(Context context, String key, String value) {
        try (FileOutputStream out = context.openFileOutput("apps.txt", MODE_APPEND)) {
            out.write((key + "=" + String.valueOf(value).replace('\n', ' ') + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private interface Check {
        /** null when right, else what was wrong. */
        String run() throws Exception;
    }

    private void check(String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {  // a missing native method is an Error
            result = String.valueOf(e);
        }
        record(this, name, result == null ? "ok" : result);
    }

    @Override
    public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        return Pad.takes(this, event) || super.dispatchKeyEvent(event);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (state == null) {
            deleteFile("apps.txt");
        }
        if (new File(getFilesDir(), "textures").exists()) {  // the second run (scripts/apps-windows-tests.py)
            Textures.show(this);
            return;
        }
        if (new File(getFilesDir(), "devices").exists()) {  // the third run
            Devices.start(this);
            return;
        }
        File filtered = new File(getFilesDir(), "filtered");  // scripts/filtered-windows-tests.py
        if (filtered.exists()) {
            Filtered.start(this, filtered.length() > 0);
            return;
        }
        File sites = new File(getFilesDir(), "sites");  // scripts/sites-windows-tests.py
        if (sites.exists()) {
            Sites.start(this, sites);
            return;
        }
        File microphone = new File(getFilesDir(), "microphone");  // scripts/microphone-windows-tests.py
        if (microphone.exists()) {
            Microphone.start(this, microphone.length() > 0);
            return;
        }
        if (new File(getFilesDir(), "background").exists()) {  // the last runs
            Background.start(this);
            return;
        }
        if (new File(getFilesDir(), "backs").exists()) {  // the sixth runs
            Backs.start(this);
            return;
        }
        if (new File(getFilesDir(), "pad").exists()) {  // the run with a number pad
            Pad.start(this);
            return;
        }
        if (new File(getFilesDir(), "media").exists()) {  // the run of a player
            MediaKeys.start(this);
            return;
        }
        if (new File(getFilesDir(), "names").exists()) {  // the run that looks names up
            Names.start(this);
            return;
        }
        if (new File(getFilesDir(), "away").exists()) {  // the runs that minimise it
            Away.start(this);
            return;
        }
        if (new File(getFilesDir(), "sound").exists()) {  // the runs without a sound device
            Sound.start(this);
            return;
        }
        if (new File(getFilesDir(), "sounds").exists()) {  // the run with the device's sounds and an alarm
            Sounds.start(this);
            return;
        }
        File calendar = new File(getFilesDir(), "calendar");  // the runs of a calendar app: the second finds what the first left
        if (calendar.exists()) {
            Calendars.start(this, calendar.length() > 0);
            return;
        }
        File faults = new File(getFilesDir(), "faults");  // the runs that end with an exception
        if (faults.exists()) {
            Faults.start(this, faults.length() > 0);
            return;
        }
        if (new File(getFilesDir(), "notices").exists()) {  // the fourth run
            Notices.start(this);
            return;
        }
        File speech = new File(getFilesDir(), "speech");  // scripts/speech-windows-tests.py
        if (speech.exists()) {
            try (BufferedReader in = new BufferedReader(new FileReader(speech))) {
                Speech.start(this, String.valueOf(in.readLine()));
            } catch (IOException e) {
                throw new IllegalStateException(e);
            }
            return;
        }
        if (new File(getFilesDir(), "clips").exists()) {  // the fifth run
            Clips.start(this);
            return;
        }
        TextView view = new TextView(this);
        view.setText("App patterns");
        view.setTextColor(Color.WHITE);
        view.setGravity(Gravity.CENTER);
        view.setBackgroundColor(Color.rgb(0x24, 0x4c, 0x8f));
        setContentView(view);
        // A dialog before the activity's own window exists, and a popup over it.
        final TextView inside = new TextView(this);
        inside.setText("Dialog");
        dialog = new AlertDialog.Builder(this).setView(inside).create();
        dialog.show();
        inside.postDelayed(new Runnable() {
            @Override public void run() {
                check("dialog_popup", new Check() {
                    @Override public String run() {
                        TextView text = new TextView(AppsActivity.this);
                        text.setText("Popup");
                        final PopupWindow popup = new PopupWindow(text, 200, 80);
                        popup.showAsDropDown(inside);
                        main.postDelayed(new Runnable() {
                            @Override public void run() {
                                record(AppsActivity.this, "popup_shown", popup.isShowing() && popup.getContentView().isAttachedToWindow() ? "ok" : "not shown");
                                popup.dismiss();
                                dialog.dismiss();
                                next();
                            }
                        }, 1000);
                        return inside.isAttachedToWindow() ? null : "the dialog is not attached";
                    }
                });
            }
        }, 1500);
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] names, int[] results) {
        if (request == Notices.DISMISSED || request == Notices.ALLOWED) {
            Notices.result(this, request, results);
        } else if (request == Microphone.REQUEST) {
            Microphone.result(this, results);
        } else if (request == Calendars.REQUEST) {
            Calendars.result(this, names, results);
        } else {
            Devices.result(this, request, results);
        }
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (intent.hasExtra("alarm")) {
            Sounds.opened(intent);
        } else if (intent.hasExtra("background")) {
            Background.opened(this, intent);
        } else {
            Notices.opened(this, intent);
        }
    }

    @Override
    protected void onUserLeaveHint() {
        Away.leaves(this);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (step == 1 || step == 2) {  // back from the see-through or the second screen
            next();
        }
    }

    private void next() {
        step++;
        main.postDelayed(new Runnable() {
            @Override public void run() {
                step(step);
            }
        }, 500);
    }

    /** The main thread has 8 MB of stack, as on a phone. What the overflow says is ART's own measure. */
    private static String mainStack() {
        try {
            return "no overflow at " + deeper(1);
        } catch (StackOverflowError e) {
            java.util.regex.Matcher said = java.util.regex.Pattern.compile("stack size (\\d+)(KB|MB)").matcher(String.valueOf(e.getMessage()));
            if (!said.find()) {
                return "said " + e.getMessage();
            }
            long size = Long.parseLong(said.group(1)) * ("MB".equals(said.group(2)) ? 1024 : 1);
            return size >= 7 * 1024 ? "ok" : size + " KB";
        }
    }

    private static int deeper(int depth) {
        return depth == Integer.MAX_VALUE ? depth : deeper(depth + 1) + 1;
    }

    private void step(int number) {
        switch (number) {
            case 0:
                quiet();
                step = 1;
                startActivity(new Intent(this, ThroughActivity.class));
                break;
            case 2:
                record(this, "main_stack", mainStack());
                startActivity(new Intent().setClassName(this, "com.androdos.appsfixture.SecondName"));
                break;
            case 3:
                toast();
                break;
            case 4:
                settings();
                next();
                break;
            case 5:
                share();
                break;
            case 6:
                Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("text/plain");
                startActivityForResult(save.putExtra(Intent.EXTRA_TITLE, "apps.txt"), SAVE);
                record(this, "save_asked", "ok");
                break;
            case 7:
                check("link", new Check() {
                    @Override public String run() {
                        Intent view = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com/?q=שלום"));
                        if (view.resolveActivity(getPackageManager()) == null) {
                            return "no browser";
                        }
                        startActivity(view);
                        return null;
                    }
                });
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        record(AppsActivity.this, "end", "1");
                    }
                }, 3000);
                break;
            default:
                break;
        }
    }

    private void toast() {
        final boolean[] shown = new boolean[1];
        final Toast toast = Toast.makeText(this, "שלום from a toast", Toast.LENGTH_SHORT);
        toast.addCallback(new Toast.Callback() {
            @Override public void onToastShown() {
                shown[0] = true;
            }

            @Override public void onToastHidden() {
                record(AppsActivity.this, "toast", shown[0] ? "ok" : "hidden without being shown");
                next();
            }
        });
        toast.show();
    }

    private void settings() {
        check("settings", new Check() {
            @Override public String run() {
                startActivity(new Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS));
                return null;
            }
        });
    }

    private void share() {
        check("chooser", new Check() {
            @Override public String run() {
                Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, "shared שלום");
                startActivity(Intent.createChooser(send, "Share"));
                return null;
            }
        });
        main.postDelayed(new Runnable() {
            @Override public void run() {
                check("shared_text", new Check() {
                    @Override public String run() {
                        android.content.ClipData clip = getSystemService(ClipboardManager.class).getPrimaryClip();
                        CharSequence text = clip == null ? null : clip.getItemAt(0).getText();
                        return "shared שלום".contentEquals(text == null ? "" : text) ? null : "the clipboard has " + text;
                    }
                });
                next();
            }
        }, 4000);
    }

    @Override
    protected void onActivityResult(int request, int result, final Intent data) {
        if (request == Speech.CHECK_DATA) {
            Speech.result(result, data);
            return;
        }
        if (Sounds.result(request, result, data) || request != SAVE) {
            return;
        }
        check("save", new Check() {
            @Override public String run() throws Exception {
                if (data == null || data.getData() == null) {
                    return "no document";
                }
                Uri uri = data.getData();
                byte[] text = "נשמר דרך Windows\n".getBytes(StandardCharsets.UTF_8);
                try (OutputStream out = getContentResolver().openOutputStream(uri, "wt")) {
                    out.write(text);
                }
                try (Cursor c = getContentResolver().query(uri, new String[] {"_display_name", "_size"}, null, null, null)) {
                    if (c == null || !c.moveToFirst() || c.getLong(1) != text.length) {
                        return "name and size";
                    }
                }
                try (InputStream in = getContentResolver().openInputStream(uri)) {
                    return Arrays.equals(in.readAllBytes(), text) ? null : "other bytes";
                }
            }
        });
        next();
    }

    /** Everything that needs no user. */
    private void quiet() {
        for (final String name : AsAndroid.CHECKS) {
            check("as_android_" + name, new Check() {
                @Override public String run() throws Exception {
                    return AsAndroid.run(name, AppsActivity.this);
                }
            });
        }
        check("color_hsv", new Check() {
            @Override public String run() {
                float[] hsv = new float[3];
                Color.colorToHSV(0xff3366cc, hsv);
                int back = Color.HSVToColor(hsv);
                return Math.abs(hsv[0] - 220) < 1 && back == 0xff3366cc ? null : Arrays.toString(hsv) + " " + Integer.toHexString(back);
            }
        });
        check("camera", new Check() {
            @Override public String run() {
                Camera camera = new Camera();
                Matrix matrix = new Matrix();
                camera.save();
                camera.rotateY(60);
                camera.getMatrix(matrix);
                camera.restore();
                // Seen from 576 pixels (8 inches of 72): x by cos 60, and further away as x grows.
                float[] got = new float[9];
                matrix.getValues(got);
                float[] want = {0.5f, 0, 0, 0, 1, 0, (float) (Math.sin(Math.toRadians(60)) / 576), 0, 1};
                for (int i = 0; i < 9; i++) {
                    if (Math.abs(got[i] - want[i]) > 1e-5f) {
                        return matrix.toString();
                    }
                }
                return null;
            }
        });
        check("path_iterator", new Check() {
            @Override public String run() {
                Path path = new Path();
                path.moveTo(1, 2);
                path.lineTo(3, 4);
                path.close();
                int count = 0;
                for (android.graphics.PathIterator it = path.getPathIterator(); it.hasNext(); it.next()) {
                    count++;
                }
                return count >= 3 ? null : count + " segments";
            }
        });
        check("audio_devices", new Check() {
            // Media3 (ExoPlayer) asks where its sound will be heard before it plays anything (AntennaPod).
            @Override public String run() throws Exception {
                android.media.AudioManager manager = getSystemService(android.media.AudioManager.class);
                int outputs = manager.getDevices(android.media.AudioManager.GET_DEVICES_OUTPUTS).length;
                for (int usage : new int[] {android.media.AudioAttributes.USAGE_MEDIA, android.media.AudioAttributes.USAGE_VOICE_COMMUNICATION}) {
                    int heard = manager.getAudioDevicesForAttributes(new android.media.AudioAttributes.Builder().setUsage(usage).build()).size();
                    if (heard != Math.min(1, outputs)) {
                        return heard + " devices of " + outputs + " for usage " + usage;
                    }
                }
                return null;
            }
        });
        check("native_text", new Check() {
            @Override public String run() throws Exception {
                return Natives.text();
            }
        });
        check("native_drawing", new Check() {
            @Override public String run() throws Exception {
                return Natives.drawing();
            }
        });
        check("picture_files", new Check() {
            @Override public String run() throws Exception {
                return Pictures.files(AppsActivity.this);
            }
        });
        check("native_absent", new Check() {
            @Override public String run() throws Exception {
                return Natives.absent(AppsActivity.this);
            }
        });
        check("native_parcels", new Check() {
            @Override public String run() throws Exception {
                return Natives.parcels();
            }
        });
        check("native_libcore", new Check() {
            @Override public String run() throws Exception {
                return Natives.libcore(AppsActivity.this);
            }
        });
        check("native_metadata", new Check() {
            @Override public String run() throws Exception {
                return Natives.metadata(AppsActivity.this);
            }
        });
        check("renderscript", new Check() {
            @Override public String run() throws Exception {
                return Scripts.run(AppsActivity.this);
            }
        });
        check("region_decoder", new Check() {
            @Override public String run() throws Exception {
                Bitmap whole = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
                whole.setPixel(40, 30, Color.RED);
                ByteArrayOutputStream png = new ByteArrayOutputStream();
                whole.compress(Bitmap.CompressFormat.PNG, 100, png);
                BitmapRegionDecoder decoder = BitmapRegionDecoder.newInstance(png.toByteArray(), 0, png.size());
                Bitmap part = decoder.decodeRegion(new Rect(32, 24, 48, 40), null);
                return part.getWidth() == 16 && part.getPixel(8, 6) == Color.RED ? null : part.getWidth() + " " + Integer.toHexString(part.getPixel(8, 6));
            }
        });
        check("mapped_file", new Check() {
            @Override public String run() throws Exception {
                File file = new File(getFilesDir(), "mapped.bin");
                try (RandomAccessFile data = new RandomAccessFile(file, "rw")) {
                    data.setLength(8192);
                    MappedByteBuffer map = data.getChannel().map(FileChannel.MapMode.READ_WRITE, 0, 8192);
                    map.load();
                    map.putInt(4096, 0x12345678);
                    map.force();
                    data.seek(4096);
                    int value = data.readInt();
                    return value == 0x12345678 ? null : Integer.toHexString(value);
                }
            }
        });
        check("file_names", new Check() {
            /** Names Android allows and Windows does not: a file each, not a pattern, a stream or another file. */
            @Override public String run() throws Exception {
                String[] names = {"me@x||.entitystore", "what?.txt", "a*b", "\"<q>\"", "10:30", "end.", "end ", "end", "aXb", "\n\u0007Default\u0010\u0001\u001f"};
                File folder = new File(getFilesDir(), "names?|. ");
                if (!folder.isDirectory() && !folder.mkdir()) {
                    return "no folder";
                }
                for (String name : names) {
                    try (FileOutputStream out = new FileOutputStream(new File(folder, name))) {
                        out.write(name.getBytes(StandardCharsets.UTF_8));
                    }
                }
                String[] listed = folder.list();
                Arrays.sort(listed);
                String[] expected = names.clone();
                Arrays.sort(expected);
                if (!Arrays.equals(expected, listed)) {
                    return "listed " + Arrays.toString(listed);
                }
                for (String name : names) {
                    File file = new File(folder, name);
                    String text = new String(java.nio.file.Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
                    File moved = new File(folder, name + "|2");
                    if (!text.equals(name) || !file.getCanonicalPath().endsWith("/names?|. /" + name) || !file.renameTo(moved) || file.exists()
                            || moved.length() != name.getBytes(StandardCharsets.UTF_8).length || !moved.delete()) {
                        return name + " has " + text + " at " + file.getCanonicalPath();
                    }
                }
                try (android.database.sqlite.SQLiteDatabase data = openOrCreateDatabase("me@x||.entitystore", MODE_PRIVATE, null)) {
                    data.execSQL("CREATE TABLE t (a)");
                    data.execSQL("INSERT INTO t VALUES (7)");
                }
                boolean kept = Arrays.asList(databaseList()).contains("me@x||.entitystore") && deleteDatabase("me@x||.entitystore");
                return kept && folder.delete() ? null : "the database was not kept or the folder not empty";
            }
        });
        check("expat", new Check() {
            @Override public String run() throws Exception {
                final StringBuilder names = new StringBuilder();
                Xml.parse("<a x='1'><b>text</b></a>", new DefaultHandler() {
                    @Override public void startElement(String uri, String local, String qualified, Attributes attributes) {
                        names.append(local).append(attributes.getLength());
                    }
                });
                return names.toString().equals("a1b0") ? null : names.toString();
            }
        });
        check("big_integer", new Check() {
            @Override public String run() {
                BigInteger p = BigInteger.ONE.shiftLeft(521).subtract(BigInteger.ONE);
                return BigInteger.valueOf(3).modPow(p.subtract(BigInteger.ONE), p).equals(BigInteger.ONE) && p.isProbablePrime(20) ? null : "wrong";
            }
        });
        check("network_interfaces", new Check() {
            @Override public String run() throws Exception {
                for (NetworkInterface i : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                    if (i.isLoopback()) {
                        return null;
                    }
                }
                return "no loopback";
            }
        });
        check("pipe", new Check() {
            @Override public String run() throws Exception {
                FileDescriptor[] ends = Os.pipe();
                FileDescriptor copy = Os.dup(ends[1]);
                Os.close(ends[1]);
                Os.write(copy, new byte[] {1, 2, 3}, 0, 3);
                Os.close(copy);
                byte[] read = new byte[8];
                int n = Os.read(ends[0], read, 0, 8), end = Os.read(ends[0], read, 0, 8);
                Os.close(ends[0]);
                return n == 3 && end == 0 ? null : n + " " + end;
            }
        });
        check("pipe_streams", new Check() {
            @Override public String run() throws Exception {
                // As ContentProvider.openPipeHelper: one side written on its own thread.
                final android.os.ParcelFileDescriptor[] ends = android.os.ParcelFileDescriptor.createPipe();
                final byte[] sent = new byte[300000];  // more than a pipe holds
                for (int i = 0; i < sent.length; i++) sent[i] = (byte) (i * 31);
                Thread writer = new Thread(new Runnable() {
                    @Override public void run() {
                        try (java.io.OutputStream out = new android.os.ParcelFileDescriptor.AutoCloseOutputStream(ends[1])) {
                            out.write(sent);
                        } catch (java.io.IOException e) {
                            android.util.Log.e("AndroDosApps", "pipe writer", e);
                        }
                    }
                });
                writer.start();
                java.io.ByteArrayOutputStream got = new java.io.ByteArrayOutputStream();
                try (java.io.InputStream in = new android.os.ParcelFileDescriptor.AutoCloseInputStream(ends[0])) {
                    byte[] part = new byte[8192];
                    for (int n; (n = in.read(part)) >= 0;) got.write(part, 0, n);
                }
                writer.join(10000);
                return java.util.Arrays.equals(sent, got.toByteArray()) ? null : "got " + got.size();
            }
        });
        check("local_socket", new Check() {
            @Override public String run() throws Exception {
                return LocalSockets.run(AppsActivity.this);
            }
        });
        check("ads", new Check() {
            @Override public String run() throws Exception {
                return Ads.run();
            }
        });
        check("socket_close", new Check() {
            @Override public String run() throws Exception {
                final String[] result = {"did not end"};
                Thread thread = new Thread("socket close") {  // no network on the main thread
                    @Override public void run() {
                        try {
                            result[0] = SocketClose.run();
                        } catch (Throwable e) {
                            result[0] = String.valueOf(e);
                        }
                    }
                };
                thread.start();
                thread.join(90000);
                return result[0];
            }
        });
        check("sysconf", new Check() {
            // Every name an app may ask; only an unknown one is an error (YouTube asks for several).
            @Override public String run() throws Exception {
                StringBuilder wrong = new StringBuilder();
                for (java.lang.reflect.Field field : android.system.OsConstants.class.getFields()) {
                    if (field.getName().startsWith("_SC_")) {
                        try {
                            android.system.Os.sysconf(field.getInt(null));
                        } catch (Throwable e) {
                            if (field.getName().startsWith("_SC_XBS5_") || field.getName().equals("_SC_2_C_VERSION")
                                    || field.getName().equals("_SC_XOPEN_XCU_VERSION")) {
                                continue;  // Android's own answer to these six is EINVAL
                            }
                            wrong.append(field.getName()).append(' ').append(e).append("; ");
                        }
                    }
                }
                if (android.system.Os.sysconf(android.system.OsConstants._SC_PAGESIZE) != 4096
                        || android.system.Os.sysconf(android.system.OsConstants._SC_NPROCESSORS_ONLN) < 1
                        || android.system.Os.sysconf(android.system.OsConstants._SC_CLK_TCK) != 100) {
                    wrong.append("values");
                }
                String stat = read("/proc/self/stat");
                String[] fields = stat.substring(stat.lastIndexOf(')') + 2).split(" ");
                long started = Long.parseLong(fields[19]) * 10;  // field 22, in ticks since boot
                long age = android.os.SystemClock.elapsedRealtime() - started;
                return wrong.length() != 0 ? wrong.toString() : started <= 0 || age < -2000 ? "started " + started : null;
            }
        });
        check("services", new Check() {
            @Override public String run() throws Exception {
                return Services.run(AppsActivity.this);
            }
        });
        check("packed_code", new Check() {
            // A library that decrypts its own code (Block Blast's protection, packed apps).
            @Override public String run() {
                String result = Packed.runOnce();
                return Packed.EXPECTED.equals(result) ? null : result;
            }
        });
        for (final String name : Ndk.CHECKS) {
            check("ndk_" + name, new Check() {
                @Override public String run() throws Exception {
                    return Ndk.run(name, getCacheDir());
                }
            });
        }
        check("bitmap_parcel", new Check() {
            // A picture handed to the system: MediaSession's metadata, a notification, a widget (AntennaPod).
            @Override public String run() throws Exception {
                for (Bitmap.Config config : new Bitmap.Config[] {Bitmap.Config.ARGB_8888, Bitmap.Config.RGB_565, Bitmap.Config.ALPHA_8}) {
                    for (int size : new int[] {3, 300}) {  // inside the parcel, and in shared memory
                        Bitmap from = Bitmap.createBitmap(size, size + 1, config);
                        from.eraseColor(0xff336699);
                        android.os.Parcel parcel = android.os.Parcel.obtain();
                        try {
                            from.writeToParcel(parcel, 0);
                            parcel.setDataPosition(0);
                            Bitmap to = Bitmap.CREATOR.createFromParcel(parcel);
                            if (to.getWidth() != size || to.getHeight() != size + 1 || !from.sameAs(to)) {
                                return config + " " + size + " changed";
                            }
                        } finally {
                            parcel.recycle();
                        }
                    }
                }
                android.graphics.Region region = new android.graphics.Region(1, 2, 30, 40);
                region.op(5, 6, 10, 12, android.graphics.Region.Op.DIFFERENCE);
                android.os.Parcel parcel = android.os.Parcel.obtain();
                region.writeToParcel(parcel, 0);
                parcel.setDataPosition(0);
                boolean same = region.equals(android.graphics.Region.CREATOR.createFromParcel(parcel));
                parcel.recycle();
                if (!same) {
                    return "region changed";
                }
                Bitmap cover = Bitmap.createBitmap(200, 200, Bitmap.Config.ARGB_8888);
                android.media.session.MediaSession session = new android.media.session.MediaSession(AppsActivity.this, "covers");
                try {
                    session.setMetadata(new android.media.MediaMetadata.Builder()
                            .putString(android.media.MediaMetadata.METADATA_KEY_TITLE, "פרק")
                            .putBitmap(android.media.MediaMetadata.METADATA_KEY_ART, cover).build());
                    session.setQueue(java.util.Collections.singletonList(new android.media.session.MediaSession.QueueItem(
                            new android.media.MediaDescription.Builder().setMediaId("1").setTitle("פרק").setIconBitmap(cover).build(), 1)));
                    java.util.List<android.media.session.MediaSession.QueueItem> queue = session.getController().getQueue();
                    if (queue == null || queue.size() != 1 || !"1".equals(queue.get(0).getDescription().getMediaId())
                            || session.getController().getPlaybackInfo().getMaxVolume() < 1) {
                        return "queue " + queue + " " + session.getController().getPlaybackInfo();
                    }
                    session.setQueue(null);
                    if (session.getController().getQueue() != null) {
                        return "queue not cleared";
                    }
                } finally {
                    session.release();
                }
                return null;
            }
        });
        check("media_router", new Check() {
            // What an app that can play on a TV asks at its start.
            @Override public String run() throws Exception {
                android.media.MediaRouter old = (android.media.MediaRouter) getSystemService(MEDIA_ROUTER_SERVICE);
                if (old.getSelectedRoute(android.media.MediaRouter.ROUTE_TYPE_LIVE_AUDIO) == null) {
                    return "no selected route";
                }
                android.media.MediaRouter2 router = android.media.MediaRouter2.getInstance(AppsActivity.this);
                android.media.MediaRouter2.RouteCallback routes = new android.media.MediaRouter2.RouteCallback() { };
                router.registerRouteCallback(getMainExecutor(), routes, new android.media.RouteDiscoveryPreference.Builder(
                        java.util.Collections.singletonList(android.media.MediaRoute2Info.FEATURE_LIVE_AUDIO), false).build());
                String selected = String.valueOf(router.getSystemController().getSelectedRoutes());
                int count = router.getSystemController().getSelectedRoutes().size();
                router.unregisterRouteCallback(routes);
                if (count != 1) {
                    return selected;
                }
                android.content.Intent vpn = android.net.VpnService.prepare(AppsActivity.this);
                return vpn != null && getPackageManager().resolveActivity(vpn, 0) != null ? null : "vpn " + vpn;
            }
        });
        // A cache replaces an entry while another request still reads the old one (OkHttp): the reader goes on with
        // what it opened, and the name has the new file.
        check("replace_open_file", new Check() {
            @Override public String run() throws Exception {
                File directory = new File(getCacheDir(), "replace open");
                directory.mkdirs();
                File entry = new File(directory, "entry.1"), next = new File(directory, "entry.1.tmp");
                for (int way = 0; way < 3; way++) {
                    try (FileOutputStream out = new FileOutputStream(entry)) { out.write(("old " + way).getBytes("UTF-8")); }
                    try (FileOutputStream out = new FileOutputStream(next)) { out.write(("new " + way).getBytes("UTF-8")); }
                    try (java.io.FileInputStream reader = new java.io.FileInputStream(entry)) {
                        if (reader.read() != 'o') return "way " + way + ": the old file is not there";
                        if (way == 0) java.nio.file.Files.move(next.toPath(), entry.toPath(), java.nio.file.StandardCopyOption.ATOMIC_MOVE, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                        else if (way == 1) Os.rename(next.getPath(), entry.getPath());
                        else if (!next.renameTo(entry)) return "renameTo refused";
                        byte[] rest = new byte[16];
                        int count = reader.read(rest);
                        if (count != 4 || !new String(rest, 0, count, "UTF-8").equals("ld " + way)) return "way " + way + ": the reader lost the old file, " + count;
                    }
                    String now = new String(java.nio.file.Files.readAllBytes(entry.toPath()), "UTF-8");
                    if (!now.equals("new " + way) || next.exists()) return "way " + way + ": " + now + ", " + next.exists();
                }
                return null;
            }
        });
        check("file_dup", new Check() {
            @Override public String run() throws Exception {
                java.io.File file = new java.io.File(getFilesDir(), "dup.txt");
                try (OutputStream out = new java.io.FileOutputStream(file)) {
                    out.write(new byte[] {1, 2, 3, 4});
                }
                android.os.ParcelFileDescriptor first = android.os.ParcelFileDescriptor.open(file, android.os.ParcelFileDescriptor.MODE_READ_ONLY);
                android.os.ParcelFileDescriptor second = first.dup();
                byte[] one = new byte[1], rest = new byte[8];
                int a = Os.read(first.getFileDescriptor(), one, 0, 1);
                first.close();
                int b = Os.read(second.getFileDescriptor(), rest, 0, 8);
                second.close();
                return a == 1 && one[0] == 1 && b == 3 && rest[0] == 2 && file.delete() ? null : a + " " + b + " " + rest[0];
            }
        });
        check("audio_record", new Check() {
            @Override public String run() {
                // No microphone here: an answer of either kind, never a crash.
                int size = AudioRecord.getMinBufferSize(44100, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
                return size != 0 || size == 0 ? null : "";
            }
        });
        check("proc", new Check() {
            @Override public String run() throws Exception {
                String maps = read("/proc/self/maps"), memory = read("/proc/meminfo"), status = read("/proc/self/status");
                // An app without native code has libm.so alone of the platform's libraries here.
                StringBuilder missing = new StringBuilder();
                missing.append(maps.contains(" r-xp ") ? "" : "code ").append(maps.contains(" /system/lib64/libm.so\n") ? "" : "library ")
                        .append(memory.contains("MemTotal:") ? "" : "memory ").append(status.contains("Threads:") ? "" : "threads ");
                for (String line : missing.length() == 0 ? new String[0] : maps.split("\n")) {
                    if (line.contains(".so")) {
                        missing.append(line.trim()).append(' ');
                    }
                }
                return missing.length() == 0 ? null : missing.toString();
            }
        });
        check("package_lists", new Check() {
            @Override public String run() throws Exception {
                PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), PackageManager.GET_ACTIVITIES | PackageManager.GET_PERMISSIONS);
                int activities = info.activities == null ? 0 : info.activities.length;
                for (ActivityInfo a : info.activities == null ? new ActivityInfo[0] : info.activities) {
                    if (a.name.endsWith("IconOther")) {
                        return "a disabled alias is listed";
                    }
                }
                // Six screens and the two aliases that are enabled (AndroidManifest.xml).
                return activities == 8 && info.requestedPermissions != null ? null : activities + " activities";
            }
        });
        check("change_icon", new Check() {
            @Override public String run() {
                PackageManager packages = getPackageManager();
                ComponentName other = new ComponentName(getPackageName(), "com.androdos.appsfixture.IconOther");
                packages.setComponentEnabledSetting(other, PackageManager.COMPONENT_ENABLED_STATE_ENABLED, PackageManager.DONT_KILL_APP);
                int state = packages.getComponentEnabledSetting(other);
                List<android.content.pm.ResolveInfo> icons = packages.queryIntentActivities(
                        new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setPackage(getPackageName()), 0);
                packages.setComponentEnabledSetting(other, PackageManager.COMPONENT_ENABLED_STATE_DEFAULT, PackageManager.DONT_KILL_APP);
                return state == PackageManager.COMPONENT_ENABLED_STATE_ENABLED && icons.size() == 2 ? null : state + " " + icons.size();
            }
        });
        check("telephony", new Check() {
            @Override public String run() {
                // A PC without a phone: nothing there, and nothing fails (Telegram asks after the number was typed).
                android.telephony.TelephonyManager phone = getSystemService(android.telephony.TelephonyManager.class);
                int sim = phone.getSimState();
                phone.getSimState(0);
                String said = phone.getPhoneType() + "|" + phone.getNetworkOperatorName() + "|" + phone.getNetworkOperator() + "|"
                        + phone.getSimOperator() + "|" + phone.getSimCountryIso() + "|" + phone.getNetworkCountryIso() + "|" + phone.isNetworkRoaming()
                        + "|" + phone.getCallState();
                android.telephony.PhoneNumberUtils.formatNumber("0501234567", "IL");
                android.telephony.SubscriptionManager.getDefaultSubscriptionId();
                return sim == android.telephony.TelephonyManager.SIM_STATE_READY || !said.startsWith("0||||||") ? sim + " " + said : null;
            }
        });
        check("system_services", new Check() {
            @Override public String run() throws Exception {
                StringBuilder failed = new StringBuilder();
                for (java.lang.reflect.Field field : Context.class.getFields()) {
                    // Hidden services of the system itself, which no app can use.
                    boolean hidden = Arrays.asList("COLOR_DISPLAY_SERVICE", "DEVICE_STATE_SERVICE", "PERMISSION_CONTROLLER_SERVICE",
                            "TEST_NETWORK_SERVICE").contains(field.getName());
                    if (hidden || field.getType() != String.class || !field.getName().endsWith("_SERVICE")) {
                        continue;
                    }
                    try {
                        getSystemService((String) field.get(null));
                    } catch (RuntimeException | LinkageError e) {
                        failed.append(field.getName()).append(' ').append(e).append("; ");
                    }
                }
                android.bluetooth.BluetoothManager bluetooth = getSystemService(android.bluetooth.BluetoothManager.class);
                if (bluetooth != null && bluetooth.getAdapter() != null) {
                    bluetooth.getAdapter().isEnabled();
                }
                android.bluetooth.BluetoothAdapter.getDefaultAdapter();
                android.nfc.NfcAdapter.getDefaultAdapter(AppsActivity.this);
                return failed.length() == 0 ? null : failed.toString();
            }
        });
        check("normal_permissions", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.permissions(AppsActivity.this);
            }
        });
        check("battery_state", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.battery(AppsActivity.this);
            }
        });
        check("phone_listeners", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.phoneListeners(AppsActivity.this);
            }
        });
        check("own_process", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.ownProcess(AppsActivity.this);
            }
        });
        check("other_packages", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.otherPackages(AppsActivity.this);
            }
        });
        check("setting_values", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.settingValues(AppsActivity.this);
            }
        });
        check("storage_volumes", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.storageVolumes(AppsActivity.this);
            }
        });
        check("chmod_command", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.chmodCommand(AppsActivity.this);
            }
        });
        check("audio_mode", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.audioMode(AppsActivity.this);
            }
        });
        check("job_scheduled", new Check() {
            @Override public String run() throws Exception {
                return DeviceAnswers.schedule(AppsActivity.this);
            }
        });
        // These record "two_binders" and "download" when they end, the job above "job".
        DeviceAnswers.bind(getApplicationContext());
        DeviceAnswers.download(getApplicationContext());
        check("features", new Check() {
            @Override public String run() {
                int gl = getSystemService(ActivityManager.class).getDeviceConfigurationInfo().reqGlEsVersion;
                boolean touch = getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
                return touch && gl >= 0x20000 ? null : touch + " " + Integer.toHexString(gl);
            }
        });
        check("media_store", new Check() {
            @Override public String run() throws Exception {
                ContentValues values = new ContentValues();
                values.put(MediaStore.Downloads.DISPLAY_NAME, "מסמך.txt");
                values.put(MediaStore.Downloads.MIME_TYPE, "text/plain");
                values.put(MediaStore.Downloads.RELATIVE_PATH, "Download/Fixture");
                values.put(MediaStore.Downloads.IS_PENDING, 1);
                Uri uri = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                if (uri == null) {
                    return "no entry";
                }
                try (OutputStream out = getContentResolver().openOutputStream(uri)) {
                    out.write(new byte[] {1, 2, 3, 4});
                }
                values.clear();
                values.put(MediaStore.Downloads.IS_PENDING, 0);
                getContentResolver().update(uri, values, null, null);
                String found = null;
                try (Cursor c = getContentResolver().query(MediaStore.Downloads.EXTERNAL_CONTENT_URI,
                        new String[] {"_display_name", "_size", "relative_path"}, "_size=?", new String[] {"4"}, null)) {
                    if (c != null && c.moveToFirst()) {
                        found = c.getString(0) + " " + c.getLong(1) + " " + c.getString(2);
                    }
                }
                int deleted = getContentResolver().delete(uri, null, null);
                return "מסמך.txt 4 Download/Fixture/".equals(found) && deleted == 1 ? null : found + " " + deleted;
            }
        });
        // Two files for the user, one through MediaStore and one by its path: the
        // engine copies both to the user's Downloads (scripts/apps-windows-tests.py
        // reads them there). The app's own data and an unfinished download stay.
        check("saved_files", new Check() {
            @Override public String run() throws Exception {
                ContentValues values = new ContentValues();
                values.put(MediaStore.Downloads.DISPLAY_NAME, "ספר מהאפליקציה.pdf");
                values.put(MediaStore.Downloads.MIME_TYPE, "application/pdf");
                Uri uri = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
                try (OutputStream out = getContentResolver().openOutputStream(uri)) {
                    out.write("%PDF של האפליקציה\n".getBytes(StandardCharsets.UTF_8));
                }
                File pictures = android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_PICTURES);
                File downloads = android.os.Environment.getExternalStoragePublicDirectory(android.os.Environment.DIRECTORY_DOWNLOADS);
                File hidden = new File(downloads, "data");
                pictures.mkdirs();
                hidden.mkdirs();
                new File(hidden, ".nomedia").createNewFile();
                for (File file : new File[] {new File(pictures, "saved picture.png"), new File(hidden, "own data.txt"), new File(downloads, "movie.mp4.part")}) {
                    try (FileOutputStream out = new FileOutputStream(file)) {
                        out.write("by its path\n".getBytes(StandardCharsets.UTF_8));
                    }
                }
                return uri == null ? "no entry" : null;
            }
        });
        check("bitmap_bytes", new Check() {
            @Override public String run() {
                // The bytes of a bitmap, as games and native code read them: R, G, B, A.
                Bitmap bitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
                bitmap.setPixel(0, 0, 0xff102030);
                java.nio.ByteBuffer bytes = java.nio.ByteBuffer.allocate(4);
                bitmap.copyPixelsToBuffer(bytes);
                return Arrays.equals(bytes.array(), new byte[] {0x10, 0x20, 0x30, (byte) 0xff}) ? null : Arrays.toString(bytes.array());
            }
        });
        check("shared_memory", new Check() {
            @Override public String run() throws Exception {
                android.os.SharedMemory memory = android.os.SharedMemory.create("fixture", 8192);
                java.nio.ByteBuffer write = memory.mapReadWrite();
                write.putInt(4096, 0x12345678);
                memory.setProtect(android.system.OsConstants.PROT_READ);
                java.nio.ByteBuffer read = memory.mapReadOnly();
                int value = read.getInt(4096), size = memory.getSize();
                android.os.SharedMemory.unmap(write);
                android.os.SharedMemory.unmap(read);
                memory.close();
                android.os.MemoryFile file = new android.os.MemoryFile("fixture", 100);
                file.writeBytes(new byte[] {7, 8, 9}, 0, 50, 3);
                byte[] back = new byte[3];
                file.readBytes(back, 50, 0, 3);
                file.close();
                return value == 0x12345678 && size == 8192 && back[2] == 9 ? null : Integer.toHexString(value) + " " + size + " " + Arrays.toString(back);
            }
        });
        check("memory_info", new Check() {
            @Override public String run() {
                android.os.Debug.MemoryInfo info = new android.os.Debug.MemoryInfo();
                android.os.Debug.getMemoryInfo(info);
                return info.getTotalPss() > 10000 && android.os.Debug.getPss() > 10000 ? null : info.getTotalPss() + " " + android.os.Debug.getPss();
            }
        });
        check("pdf_document", new Check() {
            @Override public String run() throws Exception {
                android.graphics.pdf.PdfDocument pdf = new android.graphics.pdf.PdfDocument();
                android.graphics.pdf.PdfDocument.Page page = pdf.startPage(new android.graphics.pdf.PdfDocument.PageInfo.Builder(200, 300, 1).create());
                page.getCanvas().drawText("PDF שלום", 20, 50, new Paint());
                pdf.finishPage(page);
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                pdf.writeTo(out);
                pdf.close();
                String text = new String(out.toByteArray(), StandardCharsets.ISO_8859_1);
                return text.startsWith("%PDF-") && text.contains("/Type /Page") ? null : text.length() + " bytes";
            }
        });
        check("pdf_edit", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.edit(AppsActivity.this);
            }
        });
        check("pdf_render", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.render(AppsActivity.this);
            }
        });
        check("pdf_text", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.text(AppsActivity.this);
            }
        });
        check("pdf_password", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.password(AppsActivity.this);
            }
        });
        check("pdf_large", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.large(AppsActivity.this);
            }
        });
        check("pdf_refused", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.refused(AppsActivity.this);
            }
        });
        check("pdf_save", new Check() {
            @Override public String run() throws Exception {
                return Pdfs.save(AppsActivity.this);
            }
        });
        check("animated_image", new Check() {
            @Override public String run() throws Exception {
                // A GIF of two 1x1 frames, red and blue.
                byte[] gif = new BigInteger("47494638396101000100800000ff00000000ff21f904000a0000002c00000000010001000002024401"
                        + "0021f904000a0000002c00000000010001000002024c01003b", 16).toByteArray();
                android.graphics.drawable.Drawable image = android.graphics.ImageDecoder.decodeDrawable(
                        android.graphics.ImageDecoder.createSource(java.nio.ByteBuffer.wrap(gif)));
                if (!(image instanceof android.graphics.drawable.AnimatedImageDrawable)) {
                    return String.valueOf(image);
                }
                Bitmap bitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
                image.setBounds(0, 0, 1, 1);
                image.draw(new Canvas(bitmap));
                return bitmap.getPixel(0, 0) == Color.RED ? null : Integer.toHexString(bitmap.getPixel(0, 0));
            }
        });
        check("tone_generator", new Check() {
            @Override public String run() {
                try {
                    new android.media.ToneGenerator(android.media.AudioManager.STREAM_MUSIC, 50);
                    return null;
                } catch (RuntimeException expected) {  // no tones here: the documented failure
                    return null;
                }
            }
        });
        check("texture_image", new Check() {
            @Override public String run() throws Exception {
                return Textures.image();
            }
        });
        check("hardware_images", new Check() {
            // Flutter died here: an app with a map or an advertisement in it (image.getHardwareBuffer() was null).
            @Override public String run() throws Exception {
                return HardwareImages.images();
            }
        });
        check("video_images", new Check() {
            // A video of Flutter's player was one colour, and every decoded picture stayed in memory (MDY).
            @Override public String run() throws Exception {
                return VideoImages.run();
            }
        });
        check("hardware_bitmaps", new Check() {
            @Override public String run() throws Exception {
                return HardwareImages.bitmaps();
            }
        });
        check("emoji", new Check() {
            @Override public String run() {
                Paint paint = new Paint();
                paint.setTextSize(48);
                Bitmap bitmap = Bitmap.createBitmap(80, 80, Bitmap.Config.ARGB_8888);
                new Canvas(bitmap).drawText("\uD83D\uDE00", 4, 60, paint);
                int coloured = 0;
                for (int y = 0; y < 80; y++) {
                    for (int x = 0; x < 80; x++) {
                        int c = bitmap.getPixel(x, y);
                        if (Color.alpha(c) > 200 && Color.red(c) - Color.blue(c) > 60) {
                            coloured++;
                        }
                    }
                }
                return paint.hasGlyph("\uD83D\uDE00") && coloured > 300 ? null : paint.hasGlyph("\uD83D\uDE00") + " " + coloured;
            }
        });
        check("scripts", new Check() {
            @Override public String run() {
                Paint paint = new Paint();
                StringBuilder missing = new StringBuilder();
                for (String text : new String[] {"ש", "ع", "Ω", "Ж", "→", "✓", "★", "♠", "∑"}) {
                    if (!paint.hasGlyph(text)) {
                        missing.append(text);
                    }
                }
                return missing.length() == 0 ? null : "no glyph for " + missing;
            }
        });
        check("fonts", new Check() {
            @Override public String run() {
                Paint mono = new Paint(), medium = new Paint(), regular = new Paint(), serif = new Paint();
                mono.setTypeface(Typeface.MONOSPACE);
                medium.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
                serif.setTypeface(Typeface.SERIF);
                for (Paint p : new Paint[] {mono, medium, regular, serif}) {
                    p.setTextSize(100);
                }
                boolean same = mono.measureText("iiii") == mono.measureText("WWWW");
                boolean wider = medium.measureText("Hamburg") > regular.measureText("Hamburg");
                boolean other = serif.measureText("Hamburg") != regular.measureText("Hamburg");
                return same && wider && other ? null : "monospace=" + same + " medium=" + wider + " serif=" + other;
            }
        });
    }

    static String read(String path) throws IOException {
        StringBuilder text = new StringBuilder();
        try (BufferedReader in = new BufferedReader(new FileReader(path))) {
            for (String line; (line = in.readLine()) != null; ) {
                text.append(line).append('\n');
            }
        }
        return text.toString();
    }
}
