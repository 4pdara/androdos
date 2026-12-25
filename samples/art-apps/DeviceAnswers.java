// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.Manifest;
import android.app.ActivityManager;
import android.app.DownloadManager;
import android.app.Service;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PermissionInfo;
import android.database.Cursor;
import android.media.AudioManager;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Binder;
import android.os.Build;
import android.os.Debug;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.storage.StorageManager;
import android.provider.Settings;
import android.telephony.PhoneStateListener;
import android.telephony.SubscriptionManager;
import android.telephony.TelephonyCallback;
import android.telephony.TelephonyManager;

import java.io.IOException;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.List;

/**
 * What every phone answers and apps use without a check: permissions granted at
 * installation, the battery, the app's own process and task, the Home screen,
 * settings. Each method gives null when right, else what was wrong; the ones
 * that end later (jobs, a download, a service's binders) record themselves.
 */
final class DeviceAnswers {
    private DeviceAnswers() {}

    private static boolean held(Context context, String permission) {
        return context.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    static String permissions(Context context) throws Exception {
        PackageManager packages = context.getPackageManager();
        StringBuilder wrong = new StringBuilder();
        for (String normal : new String[] {Manifest.permission.INTERNET, Manifest.permission.ACCESS_NETWORK_STATE, Manifest.permission.WAKE_LOCK,
                Manifest.permission.VIBRATE, Manifest.permission.FOREGROUND_SERVICE}) {
            wrong.append(held(context, normal) ? "" : normal + " denied; ");
        }
        wrong.append(held(context, Manifest.permission.READ_CONTACTS) ? "contacts held; " : "");
        wrong.append(held(context, Manifest.permission.BLUETOOTH) ? "one that was not requested; " : "");
        PermissionInfo camera = packages.getPermissionInfo(Manifest.permission.CAMERA, 0);
        PermissionInfo network = packages.getPermissionInfo(Manifest.permission.ACCESS_NETWORK_STATE, 0);
        if (camera.getProtection() != PermissionInfo.PROTECTION_DANGEROUS || network.getProtection() != PermissionInfo.PROTECTION_NORMAL) {
            wrong.append("levels ").append(camera.getProtection()).append(' ').append(network.getProtection()).append("; ");
        }
        packages.getPermissionGroupInfo(Manifest.permission_group.CAMERA, 0);
        PackageInfo own = packages.getPackageInfo(context.getPackageName(), PackageManager.GET_PERMISSIONS);
        for (int i = 0; i < own.requestedPermissions.length; i++) {
            boolean granted = (own.requestedPermissionsFlags[i] & PackageInfo.REQUESTED_PERMISSION_GRANTED) != 0;
            if (granted != held(context, own.requestedPermissions[i])) {
                wrong.append("flags of ").append(own.requestedPermissions[i]).append("; ");
            }
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    static String battery(Context context) {
        Intent state = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (state == null) {
            return "no battery state";
        }
        int level = state.getIntExtra(BatteryManager.EXTRA_LEVEL, -1), scale = state.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
        BatteryManager battery = context.getSystemService(BatteryManager.class);
        int capacity = battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        boolean plugged = state.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0;
        return scale > 0 && level >= 0 && level <= scale && capacity == level * 100 / scale && battery.isCharging() == plugged
                && context.getSystemService(PowerManager.class).isInteractive() ? null
                : level + " of " + scale + " capacity " + capacity + " plugged " + plugged + " charging " + battery.isCharging();
    }

    @SuppressWarnings("deprecation")
    static String phoneListeners(Context context) {
        // As media players do to pause for a call; there is no phone, and no exception.
        TelephonyManager phone = context.getSystemService(TelephonyManager.class);
        PhoneStateListener old = new PhoneStateListener();
        phone.listen(old, PhoneStateListener.LISTEN_CALL_STATE);
        phone.listen(old, PhoneStateListener.LISTEN_NONE);
        if (Build.VERSION.SDK_INT >= 31) {
            TelephonyCallback callback = new CallState();
            phone.registerTelephonyCallback(context.getMainExecutor(), callback);
            phone.unregisterTelephonyCallback(callback);
        }
        SubscriptionManager.OnSubscriptionsChangedListener changed = new SubscriptionManager.OnSubscriptionsChangedListener();
        SubscriptionManager subscriptions = context.getSystemService(SubscriptionManager.class);
        subscriptions.addOnSubscriptionsChangedListener(changed);
        subscriptions.removeOnSubscriptionsChangedListener(changed);
        return null;
    }

    private static final class CallState extends TelephonyCallback implements TelephonyCallback.CallStateListener {
        @Override public void onCallStateChanged(int state) {}
    }

    @SuppressWarnings("deprecation")
    static String ownProcess(Context context) {
        ActivityManager activities = context.getSystemService(ActivityManager.class);
        String name = null;
        for (ActivityManager.RunningAppProcessInfo process : activities.getRunningAppProcesses()) {
            name = process.pid == android.os.Process.myPid() ? process.processName : name;
        }
        ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
        activities.getMemoryInfo(memory);
        Debug.MemoryInfo[] used = activities.getProcessMemoryInfo(new int[] {android.os.Process.myPid()});
        List<ActivityManager.AppTask> tasks = activities.getAppTasks();
        StringBuilder wrong = new StringBuilder();
        wrong.append(context.getPackageName().equals(name) ? "" : "process " + name + "; ");
        wrong.append(memory.totalMem > memory.availMem && memory.availMem > 0 && memory.threshold > 0 ? "" : "memory " + memory.availMem + " of " + memory.totalMem + "; ");
        wrong.append(used.length == 1 && used[0].getTotalPss() > 0 ? "" : "used; ");
        wrong.append(activities.getMemoryClass() >= 64 ? "" : "memory class " + activities.getMemoryClass() + "; ");
        wrong.append(tasks.size() == 1 && tasks.get(0).getTaskInfo().numActivities > 0 && activities.getRunningTasks(1).size() == 1 ? "" : "tasks " + tasks.size() + "; ");
        wrong.append(activities.getRunningServices(10) != null ? "" : "services; ");
        return wrong.length() == 0 ? null : wrong.toString();
    }

    static String otherPackages(Context context) throws Exception {
        PackageManager packages = context.getPackageManager();
        StringBuilder wrong = new StringBuilder();
        wrong.append(packages.getPackageInstaller().getMySessions().isEmpty() ? "" : "sessions; ");
        wrong.append(packages.getApplicationInfo("android", 0).uid == android.os.Process.SYSTEM_UID ? "" : "android; ");
        PackageInfo own = packages.getPackageInfo(context.getPackageName(), 0);
        long now = System.currentTimeMillis();
        wrong.append(own.firstInstallTime > 0 && own.firstInstallTime <= own.lastUpdateTime && own.lastUpdateTime <= now + 2000 ? ""
                : "installed " + own.firstInstallTime + " " + own.lastUpdateTime + "; ");
        boolean listed = false;
        for (PackageInfo each : packages.getInstalledPackages(0)) {
            listed |= each.packageName.equals(context.getPackageName());
        }
        wrong.append(listed ? "" : "not in the list; ");
        Intent home = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME);
        wrong.append(packages.resolveActivity(home, PackageManager.MATCH_DEFAULT_ONLY) != null ? "" : "no home; ");
        context.startActivity(home.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK));  // nothing leaves the window
        try {
            packages.getPackageInfo("com.example.absent", 0);
            wrong.append("an absent package; ");
        } catch (PackageManager.NameNotFoundException expected) {
            // as on a device
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    static String settingValues(Context context) throws Exception {
        android.content.ContentResolver resolver = context.getContentResolver();
        StringBuilder wrong = new StringBuilder();
        // The getters without a default throw when a setting is unset.
        wrong.append(Settings.Global.getInt(resolver, Settings.Global.AIRPLANE_MODE_ON) == 0 ? "" : "airplane; ");
        wrong.append(Settings.Global.getInt(resolver, Settings.Global.ADB_ENABLED) == 0 ? "" : "adb; ");
        wrong.append(Settings.Global.getInt(resolver, Settings.Global.AUTO_TIME) == 1 ? "" : "time; ");
        wrong.append(Settings.Secure.getInt(resolver, Settings.Secure.ACCESSIBILITY_ENABLED) == 0 ? "" : "accessibility; ");
        wrong.append(Settings.System.getInt(resolver, Settings.System.SCREEN_OFF_TIMEOUT) > 0 ? "" : "screen; ");
        // The product says what it is, and no other maker's device.
        wrong.append("AndroDos".equals(Build.MANUFACTURER) && "AndroDos".equals(Build.BRAND) && "AndroDos".equals(Build.MODEL) ? ""
                : "product " + Build.MANUFACTURER + " " + Build.MODEL + "; ");
        try {
            Build.getSerial();
            wrong.append("serial; ");
        } catch (SecurityException expected) {
            // as on a device since Android 10
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    static String storageVolumes(Context context) throws Exception {
        StorageManager storage = context.getSystemService(StorageManager.class);
        java.util.UUID data = storage.getUuidForPath(context.getFilesDir()), shared = storage.getUuidForPath(context.getExternalFilesDir(null));
        long free = storage.getAllocatableBytes(data);
        return StorageManager.UUID_DEFAULT.equals(data) && StorageManager.UUID_DEFAULT.equals(shared) && free > 0 && storage.getCacheQuotaBytes(data) > 0
                ? null : data + " " + shared + " " + free;
    }

    private static String command(String... words) throws Exception {
        Process process = Runtime.getRuntime().exec(words);
        java.io.ByteArrayOutputStream text = new java.io.ByteArrayOutputStream();
        for (java.io.InputStream in : new java.io.InputStream[] {process.getInputStream(), process.getErrorStream()}) {
            for (int c; (c = in.read()) >= 0;) text.write(c);
        }
        return process.waitFor() + ":" + text.toString("UTF-8");
    }

    /** The command chmod on the app's own file, on a missing one, and a command no device has. */
    static String chmodCommand(Context context) throws Exception {
        java.io.File file = new java.io.File(context.getFilesDir(), "chmod תו.sh");
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(file)) {
            out.write(65);
        }
        String good = command("chmod", "755", file.getPath()), words = command("/system/bin/chmod", "-R", "u+x,go-w", file.getPath());
        String missing = command("chmod", "755", file.getPath() + ".none"), mode = command("chmod", "9", file.getPath());
        String other;
        try {
            other = command("androdos-no-such-command");
        } catch (IOException e) {
            other = "refused";
        }
        return good.equals("0:") && words.equals("0:") && missing.startsWith("1:chmod: ") && missing.contains("No such file or directory")
                && mode.startsWith("1:chmod: bad mode") && other.equals("refused") && file.length() == 1
                ? null : good + "|" + words + "|" + missing + "|" + mode + "|" + other;
    }

    static String audioMode(Context context) {
        AudioManager audio = context.getSystemService(AudioManager.class);
        audio.setMode(AudioManager.MODE_IN_COMMUNICATION);
        int mode = audio.getMode();
        audio.setMode(AudioManager.MODE_NORMAL);
        return mode == AudioManager.MODE_IN_COMMUNICATION && audio.getMode() == AudioManager.MODE_NORMAL && audio.getActivePlaybackConfigurations() != null
                && audio.getAvailableCommunicationDevices() != null ? null : "mode " + mode;
    }

    // ---- What ends later.

    /** A job runs: once for a due one, with its extras. */
    public static final class Job extends JobService {
        @Override
        public boolean onStartJob(JobParameters parameters) {
            AppsActivity.record(this, "job", parameters.getJobId() == 4711 && parameters.getExtras().getInt("n") == 5 ? "ok" : "another job " + parameters.getJobId());
            return false;
        }

        @Override
        public boolean onStopJob(JobParameters parameters) {
            return false;
        }
    }

    static String schedule(Context context) {
        android.os.PersistableBundle extras = new android.os.PersistableBundle();
        extras.putInt("n", 5);
        int result = context.getSystemService(JobScheduler.class).schedule(new JobInfo.Builder(4711, new ComponentName(context, Job.class))
                .setExtras(extras).setMinimumLatency(500).setOverrideDeadline(3000).build());
        return result == JobScheduler.RESULT_SUCCESS ? null : "refused";
    }

    /** A service with a binder for each action, as media apps have. */
    public static final class Binders extends Service {
        static final class Named extends Binder {
            final String action;

            Named(String action) {
                this.action = action;
            }
        }

        @Override
        public IBinder onBind(Intent intent) {
            return new Named(intent.getAction());
        }
    }

    static void bind(final Context context) {
        final StringBuilder got = new StringBuilder();
        for (final String action : new String[] {"one", "two"}) {
            boolean bound = context.bindService(new Intent(action).setClass(context, Binders.class), new ServiceConnection() {
                @Override public void onServiceConnected(ComponentName name, IBinder service) {
                    got.append(action).append('=').append(((Binders.Named) service).action).append(' ');
                    context.unbindService(this);
                    if (got.toString().split(" ").length == 2) {
                        AppsActivity.record(context, "two_binders", "one=one two=two ".contentEquals(got) ? "ok" : got.toString());
                    }
                }

                @Override public void onServiceDisconnected(ComponentName name) {}
            }, Context.BIND_AUTO_CREATE);
            if (!bound) {
                AppsActivity.record(context, "two_binders", "not bound");
            }
        }
    }

    private static final byte[] BODY = "a downloaded file".getBytes(StandardCharsets.UTF_8);

    /** DownloadManager, from a server in this process. */
    static void download(final Context context) {
        final DownloadManager downloads = context.getSystemService(DownloadManager.class);
        new Thread("download server") {
            @Override public void run() {
                try (ServerSocket server = new ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))) {
                    final long id = downloads.enqueue(new DownloadManager.Request(Uri.parse("http://127.0.0.1:" + server.getLocalPort() + "/file"))
                            .setMimeType("application/x-fixture").setDestinationInExternalFilesDir(context, null, "downloaded.bin"));
                    context.registerReceiver(new BroadcastReceiver() {
                        @Override public void onReceive(Context from, Intent intent) {
                            context.unregisterReceiver(this);
                            String wrong = intent.getLongExtra(DownloadManager.EXTRA_DOWNLOAD_ID, -1) == id ? downloaded(downloads, id) : "another id";
                            AppsActivity.record(context, "download", wrong == null ? "ok" : wrong);
                        }
                    }, new IntentFilter(DownloadManager.ACTION_DOWNLOAD_COMPLETE), Context.RECEIVER_EXPORTED);
                    server.setSoTimeout(60000);
                    try (Socket client = server.accept()) {
                        client.getInputStream().read(new byte[4096]);
                        client.getOutputStream().write(("HTTP/1.1 200 OK\r\nContent-Length: " + BODY.length + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.UTF_8));
                        client.getOutputStream().write(BODY);
                    }
                } catch (IOException | RuntimeException e) {
                    AppsActivity.record(context, "download", String.valueOf(e));
                }
            }
        }.start();
    }

    private static String downloaded(DownloadManager downloads, long id) {
        try (Cursor row = downloads.query(new DownloadManager.Query().setFilterById(id))) {
            if (!row.moveToFirst()) {
                return "no row";
            }
            int status = row.getInt(row.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS));
            long size = row.getLong(row.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES));
            byte[] bytes = new byte[BODY.length + 1];
            int length;
            try (java.io.InputStream in = new android.os.ParcelFileDescriptor.AutoCloseInputStream(downloads.openDownloadedFile(id))) {
                length = in.read(bytes);
            }
            boolean same = length == BODY.length && java.util.Arrays.equals(java.util.Arrays.copyOf(bytes, length), BODY);
            return status == DownloadManager.STATUS_SUCCESSFUL && size == BODY.length && same && downloads.remove(id) == 1 ? null
                    : "status " + status + " reason " + row.getInt(row.getColumnIndexOrThrow(DownloadManager.COLUMN_REASON)) + " size " + size + " read " + length;
        } catch (IOException | RuntimeException e) {
            return String.valueOf(e);
        }
    }
}
