// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityThread;
import android.app.Application;
import android.app.IApplicationThread;
import android.app.WindowConfiguration;
import android.app.servertransaction.ClientTransaction;
import android.app.servertransaction.ClientTransactionItem;
import android.app.servertransaction.DestroyActivityItem;
import android.app.servertransaction.LaunchActivityItem;
import android.app.servertransaction.PauseActivityItem;
import android.app.servertransaction.ResumeActivityItem;
import android.app.servertransaction.StopActivityItem;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageParser;
import android.content.pm.ProviderInfoList;
import android.content.pm.pkg.FrameworkPackageUserState;
import android.content.res.CompatibilityInfo;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Binder;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.window.ActivityWindowInfo;

import com.android.internal.os.ApplicationSharedMemory;

import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * The system side of one app launch (A1 step 3, art/framework/ACTIVITY-HOST.md).
 *
 * <p>The engine constructs the original {@code ActivityThread} and calls its
 * original {@code attach(false, seq)}. That calls
 * {@link HostActivityManager#attachApplication}, which arrives here: the host
 * then calls the original {@code IApplicationThread.bindApplication} with facts
 * the original {@code PackageParser} read from the APK, and after
 * {@code finishAttachApplication} schedules original {@code ClientTransaction}s
 * (launch+resume, then pause, stop and destroy) as the app reports each state
 * through {@link HostActivityClientController}. Nothing here calls an Activity
 * lifecycle method directly.
 */
public final class HostActivityLauncher {
    static {
        // Report and marker lines reach standard error whole (HostLineOutput).
        HostLineOutput.install();
    }
    private static final long TIMEOUT_MS = 60_000;
    private static final Object LOCK = new Object();
    private static volatile ApplicationInfo application;
    private static HostPackageManager packages;
    private static ActivityInfo activity;
    private static Configuration configuration;
    private static IApplicationThread thread;
    private static IBinder token;
    private static Handler main;
    // System side of ApplicationSharedMemory, kept for the life of the process.
    private static ApplicationSharedMemory sharedMemory;
    private static String state = "new";
    private static String failure;
    private static boolean finished;
    private static final List<String> callbacks = new ArrayList<>();
    private static final List<String> contextFacts = new ArrayList<>();
    private static String apk;
    private static int applications;
    // A2: windows get a layer and are presented; off for the A1 lifecycle gate.
    private static boolean windows;
    private static boolean drawn;
    private static boolean pauseAfterDraw;
    private static int[] firstFrame;
    private static int[] firstWindow;
    private static Activity resumedActivity;
    private static android.view.SurfaceControl firstLayer;
    private static String expectedCounter;
    private static long framesBeforeClick;
    private static DrawnFrame clickDrawn;
    private static int clickPolls;
    private static int[] clickFrame;
    private static int[] clickWindow;
    private static long[] clickInput;
    private static String clickText;
    // A2 text: Hebrew typed into the activity's EditText through the window.
    static final String TYPED = "\u05e9\u05dc\u05d5\u05dd AndroDos";  // "שלום AndroDos"
    private static DrawnFrame typedDrawn;
    private static int typePolls;
    private static boolean typeSent;
    private static String typedText;
    private static int[] typedFrame;
    private static int[] typedWindow;
    // Product mode: the user runs the app; no checks, no time limit, the
    // desktop's close ends it.
    private static boolean interactive;
    private static boolean startHidden;
    // A3: the second run of the same app checks the state the first saved.
    private static boolean restoreCheck;
    private static boolean restoredOk;
    private static String restored;

    private HostActivityLauncher() {}

    /**
     * Parses the APK with the original {@code PackageParser}, picks its launcher
     * Activity and registers {@code permissionmgr}, {@code package},
     * {@code activity_task} and {@code display}. Must run on the main thread with the main Looper prepared.
     */
    /**
     * Extracts {@code lib/<abi>/*.so} of the app's APKs for the first supported
     * ABI any of them has (the device's primary ABI first) into
     * {@code directory}, as the package installer does for apps that extract
     * native libraries: NativeLibraryHelper picks one ABI over the base and
     * every split (an app bundle's native code is in its ABI split,
     * split_config.x86_64.apk) and copies that ABI's libraries from each APK.
     * Plain file names only; what an earlier start unpacked stays when it is the same ({@link HostNativeLibraries}).
     *
     * @return the ABI chosen, or null when no APK has native libraries for one the device runs.
     */
    static String extractNativeLibraries(String owner, List<String> apkPaths, String directory) throws java.io.IOException {
        String[] abis = HostAppAbi.wanted();
        List<java.util.zip.ZipFile> zips = new ArrayList<>();
        try {
            for (String apkPath : apkPaths) {
                zips.add(new java.util.zip.ZipFile(apkPath));
            }
            for (String abi : abis) {
                String prefix = "lib/" + abi + "/";
                List<java.util.zip.ZipFile> from = new ArrayList<>();
                List<java.util.zip.ZipEntry> found = new ArrayList<>();
                for (java.util.zip.ZipFile zip : zips) {
                    for (java.util.Enumeration<? extends java.util.zip.ZipEntry> e = zip.entries(); e.hasMoreElements(); ) {
                        java.util.zip.ZipEntry entry = e.nextElement();
                        String name = entry.getName();
                        if (!entry.isDirectory() && name.startsWith(prefix) && name.endsWith(".so")
                                && name.indexOf('/', prefix.length()) < 0 && name.length() > prefix.length() + 3) {
                            from.add(zip);
                            found.add(entry);
                        }
                    }
                }
                if (found.isEmpty()) {
                    continue;
                }
                File target = new File(directory);
                try {
                    android.system.Os.mkdir(target.getPath(), 0700);
                } catch (android.system.ErrnoException e) {
                    if (e.errno != android.system.OsConstants.EEXIST) {
                        throw new java.io.IOException("Cannot create " + target, e);
                    }
                }
                boolean there = HostNativeLibraries.place(owner, prefix, from, found, target);
                HostLog.record("installer.nativeLibraries " + abi + " " + found.size() + (there ? " unchanged" : " unpacked"));
                HostAppAbi.chosen(abi);
                return abi;
            }
            return null;
        } finally {
            for (java.util.zip.ZipFile zip : zips) {
                zip.close();
            }
        }
    }

    /**
     * The guest name of a directory under ANDROID_DATA (the /data mount):
     * "/data/..." for it, the directory itself otherwise.
     */
    private static String guestDataPath(String directory) {
        String root = System.getenv("ANDROID_DATA");
        if (root == null || root.isEmpty()) {
            return directory;
        }
        String d = directory.replace('\\', '/');
        String r = root.replace('\\', '/');
        while (r.endsWith("/")) {
            r = r.substring(0, r.length() - 1);
        }
        if (d.equals(r)) {
            return "/data";
        }
        return d.startsWith(r + "/") ? "/data" + d.substring(r.length()) : directory;
    }

    /**
     * Diagnostics for a user's machine: if the app has not drawn its first
     * frame 20 s after start (and again at 60 s), every thread's stack and
     * the latest host calls go to the engine log (ANDRODOS_STALL lines), so a
     * hang shows where it waits. Only reads state; changes nothing.
     */
    private static void startStallWatch() {
        Thread watch = new Thread(new Runnable() {
            @Override public void run() {
                long[] waits = {20_000, 40_000};
                for (long wait : waits) {
                    try {
                        Thread.sleep(wait);
                    } catch (InterruptedException e) {
                        return;
                    }
                    synchronized (LOCK) {
                        if (drawn || finished || startHidden) {
                            return;
                        }
                    }
                    dumpStall();
                }
            }
        }, "androdos-stall-watch");
        watch.setDaemon(true);
        watch.start();
    }

    private static void dumpStall() {
        StringBuilder out = new StringBuilder();
        out.append("ANDRODOS_STALL no first frame yet; state=").append(state).append('\n');
        for (java.util.Map.Entry<Thread, StackTraceElement[]> e : Thread.getAllStackTraces().entrySet()) {
            Thread t = e.getKey();
            out.append("ANDRODOS_STALL thread=\"").append(t.getName()).append("\" state=").append(t.getState())
                    .append(t.isDaemon() ? " daemon" : "").append('\n');
            StackTraceElement[] stack = e.getValue();
            for (int i = 0; i < Math.min(stack.length, 30); i++) {
                out.append("ANDRODOS_STALL   at ").append(stack[i]).append('\n');
            }
        }
        List<String> calls = HostLog.calls();
        int from = Math.max(0, calls.size() - 40);
        for (int i = from; i < calls.size(); i++) {
            out.append("ANDRODOS_STALL host ").append(calls.get(i)).append('\n');
        }
        System.err.print(out);
        System.err.flush();
    }

    public static void prepare(String apkPath, String dataDirectory, boolean presentWindows) throws Exception {
        boolean watch;
        synchronized (LOCK) {
            watch = interactive;
        }
        // A system app's process (art/framework/SYSTEM-APPS.md "Processes of
        // their own"): its main package comes from /system, and no activity of
        // it starts until something asks for one.
        final boolean system = HostRemote.user() != 0;
        if (watch && !system) {
            startStallWatch();
        }
        synchronized (LOCK) {
            windows = presentWindows;
            if (!"new".equals(state)) {
                throw new IllegalStateException("AndroDos activity host already prepared");
            }
            HostProcessStart.apply();
            // The modules' service managers (telephony, media, Bluetooth, NFC and so on), which
            // ActivityThread.main sets before the process attaches; the host drives
            // ActivityThread itself. Without them their classes end in a
            // NullPointerException instead of finding no service (Telegram asking for the
            // SIM's state; Auxio and Transistor for media sessions).
            ActivityThread.initializeMainlineModules();
            // The original PackageParser consults permissionmgr while it reads the manifest.
            HostServiceManager.register("permissionmgr", new HostPermissionManager().asBinder());
            // The installer's part (art/framework/SPLIT-APK.md): one APK, or
            // base.apk with its splits validated as PackageManager does.
            HostSystemApps.Listed main = system ? HostSystemApps.main() : null;
            if (system && main == null) {
                throw new IllegalStateException("The system apps' manifest names no user " + HostRemote.user());
            }
            HostPackageInstaller.Installed installed = system ? HostPackageInstaller.installSystem(new File(main.directory))
                    : HostPackageInstaller.install(apkPath);
            if (system && !HostSystemApps.matches(main, installed.parsed)) {
                throw new IllegalStateException("ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=" + main.directory
                        + " message=Not the package or user the manifest names: " + installed.parsed.packageName);
            }
            PackageParser.Package parsed = installed.parsed;
            ApplicationInfo app = PackageParser.generateApplicationInfo(parsed, 0, FrameworkPackageUserState.DEFAULT, 0);
            if (app == null) {
                throw new IllegalStateException("PackageParser produced no ApplicationInfo");
            }
            app.uid = android.os.Process.myUid();
            if (system) {
                app.flags |= ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_INSTALLED;
                if (main.directory.startsWith("/system/priv-app/")) {
                    app.privateFlags |= ApplicationInfo.PRIVATE_FLAG_PRIVILEGED;
                }
            }
            apk = installed.baseCodePath;
            app.sourceDir = installed.baseCodePath;
            app.publicSourceDir = installed.baseCodePath;
            app.dataDir = dataDirectory;
            app.credentialProtectedDataDir = dataDirectory;
            app.deviceProtectedDataDir = dataDirectory;
            // An absolute guest path (/data/...), as on a device: the class
            // loader's library search joins relative directories to itself.
            app.nativeLibraryDir = guestDataPath(dataDirectory) + "/lib";
            HostSharedLibraries.add(parsed, app);
            if (app.processName == null) {
                app.processName = app.packageName;
            }
            ActivityInfo launcher = HostPackageManager.launcher(parsed);
            if (system) {
                launcher = null;
            } else if (launcher == null) {
                throw new IllegalStateException("APK has no launcher Activity");
            } else {
                launcher.applicationInfo = app;
            }
            // installd's part: the app's private data directory exists before
            // the app starts; vold's: the emulated storage behind
            // /storage/emulated/0 (ANDROID_DATA/media/0, the app's own).
            // With guest paths (the product run: /data/user/0/<id>) the storage
            // is /data/media/0, as on a device.
            File media = dataDirectory.startsWith("/data/") ? new File("/data/media/0")
                    : new File(new File(dataDirectory).getParentFile(), "media/0");
            for (File directory : new File[] {new File(dataDirectory), media.getParentFile(), media}) {
                try {
                    android.system.Os.mkdir(directory.getPath(), 0700);
                } catch (android.system.ErrnoException e) {
                    if (e.errno != android.system.OsConstants.EEXIST) {
                        throw new IllegalStateException("Cannot create " + directory, e);
                    }
                }
            }
            HostBrowserProcess.prepare(parsed);
            // The installer's part (A4, art/windows/NDK-HOST.md): the APK's
            // native libraries for this machine's ABI go to nativeLibraryDir.
            // PackageManager's record of the ABI it chose: null for an app without native code.
            app.primaryCpuAbi = extractNativeLibraries(app.packageName, installed.codePaths, app.nativeLibraryDir);
            // A5 (art/framework/GPU-HOST.md): with ANDRODOS_GPU and HWUI's GPU
            // renderer installed, windows are drawn by the original
            // ThreadedRenderer (HWUI's RenderThread, SkiaOpenGLPipeline over
            // ANGLE). Otherwise no hardware renderer: the original Framework
            // draws windows in software through Surface.lockCanvas, as on
            // devices without accelerated rendering. (Without presented windows
            // the compositor's natives are not registered: no renderer.)
            android.view.ThreadedRenderer.sRendererEnabled = presentWindows && HostCompositor.hardwareRenderer();
            application = app;
            activity = launcher;
            // The display and the system languages come from Windows (the
            // monitor's scale, the user's display languages); the display's
            // size from the window mode run-app was given (automatic: from
            // the launcher activity's orientation and the app's screens).
            HostDisplayManager.start(launcher, app);
            configuration = configuration();
            HostActivityLauncher.main = new Handler(Looper.getMainLooper());
            // System apps from the pinned folder the engine staged at /system
            // (art/framework/SYSTEM-APPS.md): installed before the app's own
            // permissions, which may name permissions they define.
            HostSystemApps.install(app.packageName, app.uid, dataDirectory, system ? installed : null);
            HostPermissions.install(parsed, app.uid);
            // WebView (art/framework/WEBVIEW-HOST.md): the provider package the
            // runtime preinstalls, the webviewupdate service the original
            // WebViewFactory asks, and the zygote's preparation of the
            // provider's library loader (WebViewFactory.prepareWebViewInZygote).
            HostWebViewProvider webview = HostWebViewProvider.load(app);
            packages = new HostPackageManager(parsed, app, webview);
            HostServiceManager.register("package", packages.asBinder());
            HostServiceManager.register(HostWebViewUpdateService.SERVICE, new HostWebViewUpdateService(webview).asBinder());
            if (webview != null) {
                android.webkit.WebViewFactory.prepareWebViewInZygote();
            }
            HostServiceManager.register("activity_task", new HostActivityTaskManager().asBinder());
            HostServiceManager.register("display", new HostDisplayManager().asBinder());
            HostServiceManager.register("user", new HostUserManager().asBinder());
            HostServiceManager.register("window", new HostWindowManager().asBinder());
            HostServiceManager.register("input_method", new HostInputMethodManager().asBinder());
            HostServiceManager.register("audio", new HostAudioService().asBinder());
            HostServiceManager.register("content", new HostContentService().asBinder());
            HostServiceManager.register("input", new HostInputManager().asBinder());
            HostAppOpsService ops = new HostAppOpsService(app.packageName);
            HostServiceManager.register("appops", ops.asBinder());
            HostServiceManager.register("permission_checker", new HostPermissionChecker(ops).asBinder());
            HostServiceManager.register("trust", new HostTrustManager().asBinder());
            // AndroidKeyStore: the app's own software keystore (keystore2), and
            // the gatekeeper and biometric services that say nothing can
            // authenticate the user (no lock screen credential, no sensor).
            HostServiceManager.register(HostKeystore.SERVICE, new HostKeystore(app.packageName).asBinder());
            HostServiceManager.register(HostGateKeeper.SERVICE, new HostGateKeeper().asBinder());
            HostServiceManager.register(HostAuthService.SERVICE, new HostAuthService().asBinder());
            HostServiceManager.register("uri_grants", new HostUriGrants().asBinder());
            HostServiceManager.register("alarm", new HostAlarmManager().asBinder());
            HostServiceManager.register(HostPlatformCompat.SERVICE, new HostPlatformCompat.Service().asBinder());
            HostNotifications.install(app.targetSdkVersion);
            HostServiceManager.register("notification", new HostNotificationManager().asBinder());
            // M3 app matrix (docs/APP-COMPATIBILITY.md): services real apps ask
            // for at start whose manager is null without them (each measured in
            // the matrix: art/framework/app-matrix.lock.json).
            HostServiceManager.register(HostShortcutService.SERVICE,
                    new HostShortcutService(app.packageName, new android.content.ComponentName(app.packageName, launcher == null ? "none" : launcher.name)).asBinder());
            HostServiceManager.register(HostClipboard.SERVICE, new HostClipboard(app.packageName).asBinder());
            HostServiceManager.register(HostTextServices.SERVICE, new HostTextServices().asBinder());
            HostServiceManager.register(HostSearchManager.SERVICE, new HostSearchManager().asBinder());
            HostServiceManager.register(HostJobScheduler.SERVICE, new HostJobScheduler(app.packageName).asBinder());
            HostServiceManager.register(HostPowerManager.SERVICE, new HostPowerManager().asBinder());
            // PowerManager exists only when thermalservice is published too (SystemServiceRegistry).
            HostServiceManager.register(HostThermalService.SERVICE, new HostThermalService().asBinder());
            HostServiceManager.register(HostLauncherApps.SERVICE, new HostLauncherApps(app.packageName).asBinder());
            // Services every device has whose missing manager ended apps (Gmail, YouTube on beta 7).
            HostServiceManager.register(HostNetworkStats.SERVICE, new HostNetworkStats(app.uid).asBinder());
            HostServiceManager.register(HostUsageStats.SERVICE, new HostUsageStats(app.packageName).asBinder());
            HostServiceManager.register(HostStorageStats.SERVICE, new HostStorageStats(app).asBinder());
            HostServiceManager.register(HostGameManager.SERVICE, new HostGameManager(app).asBinder());
            HostSmallServices.register();
            HostServiceManager.register(HostBatteryStats.SERVICE, new HostBatteryStats().asBinder());
            HostServiceManager.register(HostBatteryStats.Properties.SERVICE, new HostBatteryStats.Properties().asBinder());
            HostServiceManager.register(HostAccountManager.SERVICE, new HostAccountManager().asBinder());
            HostServiceManager.register(HostDeviceIdle.SERVICE, new HostDeviceIdle(app.packageName).asBinder());
            HostServiceManager.register(HostWallpaperManager.SERVICE, new HostWallpaperManager().asBinder());
            // LocaleManager (Read You's per-app language support, matrix run 49607919329).
            HostServiceManager.register(HostLocaleManager.SERVICE, new HostLocaleManager(app.packageName).asBinder());
            // With a non-null ConnectivityManager the Framework's proxy lookup loads
            // framework-connectivity-jni (NetworkUtils): the original JNI, built by
            // scripts/connectivity-windows-build.py (matrix run 49169219781 had no
            // such library and every app failed).
            HostServiceManager.register(HostConnectivityManager.SERVICE, new HostConnectivityManager().asBinder());
            HostServiceManager.register(HostAppWidgetService.SERVICE, new HostAppWidgetService().asBinder());
            HostServiceManager.register(HostRoleManager.SERVICE, new HostRoleManager().asBinder());
            HostServiceManager.register(HostUiModeManager.SERVICE, new HostUiModeManager().asBinder());
            HostServiceManager.register(HostRestrictionsManager.SERVICE, new HostRestrictionsManager().asBinder());
            HostServiceManager.register(HostDevicePolicyManager.SERVICE, new HostDevicePolicyManager().asBinder());
            // MediaSession (Auxio's and Transistor's playback services, matrix run 49278704350).
            HostServiceManager.register(HostMediaSessionService.SERVICE, new HostMediaSessionService().asBinder());
            // MediaRouter and MediaRouter2 (what apps that cast to a TV open with): the PC's sound only.
            HostServiceManager.register(HostMediaRouterService.SERVICE, new HostMediaRouterService().asBinder());
            HostServiceManager.register(HostVpnManager.SERVICE, new HostVpnManager().asBinder());
            // Text to speech with Windows' voices (art/framework/SPEECH-HOST.md).
            HostServiceManager.register(HostTextToSpeech.SERVICE, new HostTextToSpeech().asBinder());
            // LocationManager (Organic Maps' application, matrix run 49305481314): the PC's location, through the engine.
            HostServiceManager.register(HostLocationManager.SERVICE, new HostLocationManager().asBinder());
            // CameraManager: the PC's webcam, through the engine (art/framework/CAMERA-HOST.md).
            HostServiceManager.register(HostCameraService.SERVICE, new HostCameraService().asBinder());
            // WifiManager (ConnectBot's terminal service, matrix run 49369399500): Wi-Fi turned off.
            HostServiceManager.register(HostWifiManager.SERVICE, new HostWifiManager().asBinder());
            // NsdManager (Meshtastic, once its arm64 library runs): nothing is found on the local network.
            HostServiceManager.register(HostNsdManager.SERVICE, new HostNsdManager().asBinder());
            // Apps see the volume where Android has it; the guest mount
            // /storage/emulated/0 resolves to the directory created above.
            HostServiceManager.register("mount", new HostStorageManager(new File("/storage/emulated/0")).asBinder());
            state = "prepared";
            HostPeer.connect();
            if (!interactive) {
                HostActivityLauncher.main.postDelayed(new Runnable() {
                    @Override public void run() {
                        fail("timeout in state " + currentState());
                    }
                }, TIMEOUT_MS);
            }
        }
    }

    /**
     * One display, sized and dense like {@link HostDisplayManager} (the
     * Windows monitor's scale), with the Windows user's display languages
     * ({@link HostLocaleManager#systemLocales}); the layout direction is
     * the first language's, as Configuration.setLocales sets it.
     */
    private static Configuration configuration() {
        Configuration config = new Configuration();
        config.setToDefaults();
        config.setLocales(HostLocaleManager.systemLocales());
        displaySize(config);
        config.touchscreen = Configuration.TOUCHSCREEN_FINGER;
        config.keyboard = Configuration.KEYBOARD_QWERTY;
        config.keyboardHidden = Configuration.KEYBOARDHIDDEN_NO;
        config.hardKeyboardHidden = Configuration.HARDKEYBOARDHIDDEN_NO;
        config.navigation = Configuration.NAVIGATION_NONAV;
        config.uiMode = Configuration.UI_MODE_TYPE_NORMAL | Configuration.UI_MODE_NIGHT_NO;
        config.fontScale = 1f;
        Rect bounds = new Rect(0, 0, HostDisplayManager.width(), HostDisplayManager.height());
        config.windowConfiguration.setBounds(bounds);
        config.windowConfiguration.setAppBounds(bounds);
        config.windowConfiguration.setMaxBounds(bounds);
        config.windowConfiguration.setWindowingMode(WindowConfiguration.WINDOWING_MODE_FULLSCREEN);
        return config;
    }

    static boolean presentWindows() {
        synchronized (LOCK) {
            return windows;
        }
    }

    /** The display's density and its size in dp (the configuration's display fields). */
    private static void displaySize(Configuration config) {
        config.densityDpi = HostDisplayManager.density();
        float scale = config.densityDpi / 160f;
        config.screenWidthDp = (int) (HostDisplayManager.width() / scale);
        config.screenHeightDp = (int) (HostDisplayManager.height() / scale);
        config.smallestScreenWidthDp = Math.min(config.screenWidthDp, config.screenHeightDp);
        screenShape(config, HostDisplayManager.width(), HostDisplayManager.height());
    }

    /**
     * The orientation and screen layout (size class, long) of a screen of
     * {@code width} x {@code height} pixels with the configuration's dp
     * sizes, as the window manager computes them (DisplayContent: the
     * orientation from the shape, computeScreenLayout through the original
     * Configuration.resetScreenLayout and reduceScreenLayout). The layout
     * direction bits are kept.
     */
    private static void screenShape(Configuration config, int width, int height) {
        config.orientation = width >= height ? Configuration.ORIENTATION_LANDSCAPE : Configuration.ORIENTATION_PORTRAIT;
        config.screenLayout = Configuration.reduceScreenLayout(Configuration.resetScreenLayout(config.screenLayout),
                Math.max(config.screenWidthDp, config.screenHeightDp), Math.min(config.screenWidthDp, config.screenHeightDp));
    }

    /**
     * The configuration of a window of {@code width} x {@code height} pixels
     * on the AndroDos display (the window's bounds, sizes in dp, orientation).
     */
    static Configuration windowConfiguration(int width, int height) {
        Configuration config = currentConfiguration();
        float scale = config.densityDpi / 160f;
        config.screenWidthDp = (int) (width / scale);
        config.screenHeightDp = (int) (height / scale);
        config.smallestScreenWidthDp = Math.min(config.screenWidthDp, config.screenHeightDp);
        screenShape(config, width, height);
        Rect bounds = new Rect(0, 0, width, height);
        config.windowConfiguration.setBounds(bounds);
        config.windowConfiguration.setAppBounds(bounds);
        return config;
    }

    /** Runs on the activity's main thread. */
    static void post(Runnable task) {
        main.post(task);
    }

    static void postDelayed(Runnable task, long milliseconds) {
        main.postDelayed(task, milliseconds);
    }

    static Configuration currentConfiguration() {
        synchronized (LOCK) {
            return new Configuration(configuration);
        }
    }

    /**
     * Main thread: a window moved to a monitor with another DPI (or the
     * monitor's scale changed). As the system does when the display density
     * changes: the process gets the new global configuration
     * (ConfigurationChangeItem: Resources, DisplayMetrics, Application and
     * component callbacks), then each activity is relaunched to inflate its
     * views at the new density unless it declares it handles the change
     * (android:configChanges), which gets ActivityConfigurationChangeItem and
     * onConfigurationChanged. The Win32 window is the display, so a relaunch
     * keeps the activity's window (as for a resize).
     */
    static void densityChanged(int windowsDpi) {
        Configuration old;
        Configuration updated;
        IApplicationThread client;
        synchronized (LOCK) {
            if (configuration == null || !HostDisplayManager.setWindowsDpi(windowsDpi)) {
                return;
            }
            old = new Configuration(configuration);
            displaySize(configuration);
            updated = new Configuration(configuration);
            client = thread;
        }
        int changes = old.diff(updated);
        System.err.print("ANDRODOS_DISPLAY_CHANGED windows_dpi=" + windowsDpi + " density=" + updated.densityDpi
                + " screen_dp=" + updated.screenWidthDp + "x" + updated.screenHeightDp + " changes=0x" + Integer.toHexString(changes) + "\n");  // one write
        if (client == null || changes == 0) {
            return;
        }
        schedule(new android.app.servertransaction.ConfigurationChangeItem(new Configuration(updated), 0));
        if (interactive()) {
            HostTask.configurationChanged(changes, updated);
        } else {
            IBinder launched;
            synchronized (LOCK) {
                launched = "launching".equals(state) ? token : null;
            }
            if (launched != null) {
                schedule(new android.app.servertransaction.ActivityConfigurationChangeItem(launched, new Configuration(updated),
                        activityWindowInfo()));
            }
        }
    }

    /** The window an activity has: the whole display. */
    static ActivityWindowInfo activityWindowInfo() {
        Rect bounds = new Rect(0, 0, HostDisplayManager.width(), HostDisplayManager.height());
        ActivityWindowInfo window = new ActivityWindowInfo();
        window.set(false, bounds, bounds);
        return window;
    }

    static void attached(IApplicationThread client, long startSeq) throws RemoteException {
        FileDescriptor sharedReadOnly;
        synchronized (LOCK) {
            require("prepared");
            thread = client;
            state = "binding";
            // As system_server does: create the region, pass the app a read-only descriptor.
            sharedMemory = ApplicationSharedMemory.create();
            try {
                sharedReadOnly = sharedMemory.getReadOnlyFileDescriptor();
            } catch (IOException e) {
                throw new IllegalStateException("ApplicationSharedMemory descriptor", e);
            }
        }
        // The system apps' default grants (DefaultPermissionGrantPolicy asks the package service).
        HostSystemApps.grantDefaultPermissions();
        Bundle coreSettings = new Bundle();
        // ActivityManagerService.attachApplicationLocked: PlatformCompat's
        // disabled and loggable changes for the app (its target SDK).
        HostPlatformCompat.Changes compat;
        try {
            compat = HostPlatformCompat.forApplication(new ApplicationInfo(application));
        } catch (RuntimeException e) {
            // Loud, and the product run's test requires the config line; the app
            // still starts with no disabled change, as before the config was read.
            System.err.println("ANDRODOS_APP_COMPAT_CONFIG error=" + e);
            System.err.flush();
            compat = new HostPlatformCompat.Changes(new long[0], new long[0]);
        }
        client.bindApplication(application.processName, new ApplicationInfo(application), null, null, false,
                ProviderInfoList.fromList(packages.processProviders()), null, null, null, null, null,
                0, false, false, false, false, new Configuration(configuration),
                CompatibilityInfo.DEFAULT_COMPATIBILITY_INFO, null, coreSettings, "unknown", null, null,
                compat.disabled, compat.loggable, null, sharedReadOnly, 0L, 0L);
    }

    static void applicationBound(long startSeq) {
        synchronized (LOCK) {
            require("binding");
            state = "launching";
            token = new Binder();
        }
        Application app = ActivityThread.currentApplication();
        if (app == null) {
            fail("no Application after bindApplication");
            return;
        }
        synchronized (LOCK) {
            applications++;
        }
        app.registerActivityLifecycleCallbacks(new Recorder());
        recordSecurity();
        HostRemote.setReady();
        if (HostRemote.user() != 0) {
            HostSystemApps.started();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
                .setComponent(new ComponentName(activity.packageName, activity.name));
        boolean woken;
        synchronized (LOCK) {
            woken = interactive && startHidden;
        }
        if (woken) {
            HostTask.startHidden(activity);  // before the engine can say that the user opened it
        }
        HostBackground.start();
        HostCalendar.started();
        if (woken) {
            HostPublicFiles.start();
            HostBackground.woken();
            return;
        }
        if (interactive()) {
            // Product run: the app's task (back stack, results, close) drives it.
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            HostPublicFiles.start();
            HostTask.start(activity, intent);
            return;
        }
        Rect bounds = new Rect(0, 0, HostDisplayManager.width(), HostDisplayManager.height());
        ActivityWindowInfo window = new ActivityWindowInfo();
        window.set(false, bounds, bounds);
        LaunchActivityItem launch = new LaunchActivityItem(token, intent, 1, activity,
                configuration, new Configuration(), 0, null, null, ActivityManager.PROCESS_STATE_TOP,
                null, null, null, null, null, true, null, new Binder(),
                activityClient(), new Binder(), false, null, new Binder(), window);
        schedule(launch, new ResumeActivityItem(token, true, false));
    }

    /**
     * The platform security providers as the app sees them, how they were
     * installed (HostSecurity), and the SecureRandom an app gets.
     */
    private static void recordSecurity() {
        StringBuilder providers = new StringBuilder();
        for (java.security.Provider p : java.security.Security.getProviders()) {
            providers.append(p.getName()).append(' ');
        }
        String conscrypt = HostSecurity.state();
        String random;
        try {
            java.security.SecureRandom r = new java.security.SecureRandom();
            random = r.getAlgorithm() + "/" + r.getProvider().getName();
        } catch (RuntimeException e) {
            random = String.valueOf(e);
        }
        HostLog.record("security providers=[" + providers.toString().trim() + "] conscrypt=" + conscrypt
                + " secureRandom=" + random);
    }

    static android.app.IActivityClientController activityClient() {
        try {
            return android.app.ActivityTaskManager.getService().getActivityClientController();
        } catch (RemoteException e) {
            throw e.rethrowFromSystemServer();
        }
    }

    /** Lifecycle reports from the app, through the original ActivityClient. */
    static void reported(String what, IBinder reportedToken) {
        synchronized (LOCK) {
            if (finished) {
                return;
            }
            if (reportedToken != token) {
                fail("report " + what + " for an unknown token");
                return;
            }
        }
        if ("resumed".equals(what)) {
            final android.view.SurfaceControl layer;
            synchronized (LOCK) {
                if (windows && !drawn) {
                    // A2: keep the activity resumed until its window has drawn a
                    // frame (IWindowSession.finishDrawing); see windowDrawn().
                    pauseAfterDraw = true;
                    return;
                }
                layer = windows ? firstLayer : null;
            }
            if (layer != null) {
                // The window drew before the activity reported resumed.
                main.post(new Runnable() {
                    @Override public void run() {
                        afterFirstFrame(layer);
                    }
                });
                return;
            }
            pause();
        } else if ("paused".equals(what)) {
            advance("pausing", "stopping", new StopActivityItem(token));
        } else if ("stopped".equals(what)) {
            // The host finishes the activity: handleDestroyActivity reports
            // activityDestroyed only for a finishing activity.
            advance("stopping", "destroying", new DestroyActivityItem(token, true));
        } else if ("destroyed".equals(what)) {
            synchronized (LOCK) {
                require("destroying");
                state = "destroyed";
                finished = true;
            }
        }
    }

    private static void pause() {
        // As ActivityTaskManager pauses an activity the user leaves: the app
        // reports activityPaused (the one-argument constructor does not report).
        advance("launching", "pausing", new PauseActivityItem(token, false, true, false, false));
    }

    /**
     * The window finished drawing its first frame (HostWindowSession.finishDrawing);
     * {@code frame} is what its layer shows (HostCompositor.capture) and
     * {@code shown} what its Win32 window shows (HostCompositor.readWindow), or null.
     */
    static void windowDrawn(int[] frame, int[] shown, final android.view.SurfaceControl layer) {
        boolean clickNow;
        synchronized (LOCK) {
            if (drawn) {
                return;
            }
            drawn = true;
            firstFrame = frame;
            firstWindow = shown;
            firstLayer = layer;
            clickNow = pauseAfterDraw && !finished;
            pauseAfterDraw = false;
        }
        HostLog.record("launcher.windowDrawn");
        if (android.view.ThreadedRenderer.sRendererEnabled) {
            // Which renderer drew the window: ViewRootImpl's hardware renderer.
            Activity a;
            synchronized (LOCK) {
                a = resumedActivity;
            }
            android.view.View decor = a != null && a.getWindow() != null ? a.getWindow().peekDecorView() : null;
            android.view.ViewRootImpl root = decor != null ? decor.getViewRootImpl() : null;
            System.err.println("ANDRODOS_GPU_HWUI_VIEW=hardware-accelerated=" + (decor != null && decor.isHardwareAccelerated())
                    + " renderer=" + (root != null && root.isHardwareEnabled()));
            if (decor != null) {
                printRendererRegions(decor);
            }
        }
        // Time to the first frame, on the same clock as ANDRODOS_CLOCKS.
        System.err.println("ANDRODOS_FIRST_FRAME uptime_ms=" + android.os.SystemClock.uptimeMillis());
        if (clickNow) {
            // Posted: the click starts after the draw that reported this frame.
            main.post(new Runnable() {
                @Override public void run() {
                    afterFirstFrame(layer);
                }
            });
        }
    }

    /**
     * The window regions Android itself draws differently under the hardware
     * renderer, from the view tree as drawn (window coordinates): the shadow of
     * each raised view (elevation; only RenderNodes cast shadows), each
     * EditText, and each vertical scrollbar track. The shadow outset follows
     * HWUI's shadow geometry: ambient blur Z/2, spot shadow cast from the
     * theme's light (R.styleable.Lighting) by Z/(lightZ - Z).
     */
    private static void printRendererRegions(android.view.View decor) {
        android.content.res.TypedArray lighting = decor.getContext().obtainStyledAttributes(
                null, com.android.internal.R.styleable.Lighting, 0, 0);
        float lightY = lighting.getDimension(com.android.internal.R.styleable.Lighting_lightY, 0);
        float lightZ = lighting.getDimension(com.android.internal.R.styleable.Lighting_lightZ, 0);
        float lightRadius = lighting.getDimension(com.android.internal.R.styleable.Lighting_lightRadius, 0);
        lighting.recycle();
        float lightX = decor.getWidth() / 2f;
        java.util.ArrayDeque<android.view.View> pending = new java.util.ArrayDeque<>();
        pending.add(decor);
        int[] at = new int[2];
        while (!pending.isEmpty()) {
            android.view.View view = pending.poll();
            if (view.getVisibility() != android.view.View.VISIBLE) {
                continue;
            }
            view.getLocationInWindow(at);
            int left = at[0], top = at[1], right = left + view.getWidth(), bottom = top + view.getHeight();
            float z = view.getZ();
            if (z > 0 && lightZ > z) {
                float scale = z / (lightZ - z);
                float spot = lightRadius * scale;
                float dx = ((left + right) / 2f - lightX) * scale, dy = ((top + bottom) / 2f - lightY) * scale;
                float ambient = z / 2f;
                int outLeft = (int) Math.ceil(Math.max(ambient, spot - dx)) + 1;
                int outRight = (int) Math.ceil(Math.max(ambient, spot + dx)) + 1;
                int outTop = (int) Math.ceil(Math.max(ambient, spot - dy)) + 1;
                int outBottom = (int) Math.ceil(Math.max(ambient, spot + dy)) + 1;
                printRegion("elevation-shadow", view, left - outLeft, top - outTop, right + outRight, bottom + outBottom, z);
            }
            if (view instanceof android.widget.EditText) {
                printRegion("edittext", view, left, top, right, bottom, z);
            }
            if (view.isVerticalScrollBarEnabled() && (view.canScrollVertically(1) || view.canScrollVertically(-1)
                    || view instanceof android.widget.ScrollView)) {
                int width = view.getVerticalScrollbarWidth();
                printRegion("scrollbar", view, right - width, top, right, bottom, z);
                printScrollBarState(view);
            }
            if (view instanceof android.view.ViewGroup) {
                android.view.ViewGroup group = (android.view.ViewGroup) view;
                for (int i = 0; i < group.getChildCount(); i++) {
                    pending.add(group.getChildAt(i));
                }
            }
        }
    }

    /** The scrollbar's fade state (View.mScrollCache) when the frame was reported. */
    private static void printScrollBarState(android.view.View view) {
        String state = "unknown";
        try {
            java.lang.reflect.Field cacheField = android.view.View.class.getDeclaredField("mScrollCache");
            cacheField.setAccessible(true);
            Object cache = cacheField.get(view);
            if (cache != null) {
                java.lang.reflect.Field stateField = cache.getClass().getDeclaredField("state");
                java.lang.reflect.Field fadeField = cache.getClass().getDeclaredField("fadeStartTime");
                stateField.setAccessible(true);
                fadeField.setAccessible(true);
                state = "state=" + stateField.getInt(cache) + " fade_start_ms=" + fadeField.getLong(cache);
            } else {
                state = "no-cache";
            }
        } catch (ReflectiveOperationException | RuntimeException e) {
            state = "unreadable " + e.getClass().getSimpleName();
        }
        System.err.println("ANDRODOS_GPU_HWUI_SCROLLBAR=" + state + " now_ms="
                + android.view.animation.AnimationUtils.currentAnimationTimeMillis()
                + " delay_ms=" + view.getScrollBarDefaultDelayBeforeFade() + " fade_ms=" + view.getScrollBarFadeDuration());
    }

    private static void printRegion(String kind, android.view.View view, int left, int top, int right, int bottom, float z) {
        // Only the part inside the window is drawn (a full-width view's shadow
        // reaches past the window's sides).
        android.view.View root = view.getRootView();
        left = Math.max(0, left);
        top = Math.max(0, top);
        right = Math.min(root.getWidth(), right);
        bottom = Math.min(root.getHeight(), bottom);
        if (right <= left || bottom <= top) {
            return;
        }
        System.err.println("ANDRODOS_GPU_HWUI_REGION=" + kind + " " + view.getClass().getName() + " " + left + " " + top + " "
                + right + " " + bottom + " z=" + z);
    }

    /** Product mode: run the app for the user (no checks, no time limit). Before prepare. */
    public static void setInteractive(boolean value) {
        synchronized (LOCK) {
            interactive = value;
        }
    }

    /** True when the app ran and was closed (product mode). */
    /** Product run: something was sent to the app, which did not run (HostBackground "woken"): no activity starts. */
    public static void setStartHidden() {
        synchronized (LOCK) {
            startHidden = true;
        }
    }

    /** The app's main thread threw: true when the user had closed the app, whose run then ends as closed (HostTask.endAfterFailure). */
    public static boolean endAfterFailure() {
        synchronized (LOCK) {
            if (!interactive || finished || failure != null) {
                return false;
            }
        }
        if (!HostTask.endAfterFailure()) {
            return false;
        }
        HostBackground.ending();
        taskEnded();
        return true;
    }

    public static boolean ranAndClosed() {
        synchronized (LOCK) {
            return interactive && finished && failure == null && "destroyed".equals(state);
        }
    }

    /**
     * The app's native code ended the process (exit_group with this status),
     * as an Android app may once its activity is being destroyed (SDL apps
     * call exit() at the end of their main, while onDestroy waits for them).
     * It ran and was closed if it exited with 0 after the user closed its
     * task (HostTask.closeAll: the activities are finishing) or the task
     * ended, and nothing failed. Neither lock is held while a lifecycle
     * transaction runs (both post them).
     */
    public static boolean ranAndClosedAtExit(int status) {
        synchronized (LOCK) {
            if (status != 0 || !interactive || failure != null) {
                return false;
            }
            // An Exit button (System.exit(0), Process.killProcess(myPid())):
            // the app ran and ended itself, which Android shows as closing.
            if (!"new".equals(state) && !"prepared".equals(state) && !"binding".equals(state)) {
                return true;
            }
        }
        return HostTask.closedOrEnded();
    }

    /** Selects the restore check (A3, second run) instead of the input checks. */
    public static void setRestoreCheck(boolean check) {
        synchronized (LOCK) {
            restoreCheck = check;
        }
    }

    private static void afterFirstFrame(android.view.SurfaceControl layer) {
        boolean restore;
        synchronized (LOCK) {
            if (interactive) {
                return;  // the user drives the app
            }
            restore = restoreCheck;
        }
        if (restore) {
            verifyRestored();
        } else {
            click(layer);
        }
    }

    /**
     * A3: the app, started again with the same data, shows the click count
     * the previous run saved: its greeting, its SharedPreferences and its
     * private file, read through the app's own context.
     */
    private static void verifyRestored() {
        Activity a;
        synchronized (LOCK) {
            a = resumedActivity;
        }
        String pkg = a.getPackageName();
        int greetingId = a.getResources().getIdentifier("greeting", "id", pkg);
        int counterId = a.getResources().getIdentifier("counter", "string", pkg);
        android.view.View view = greetingId != 0 ? a.findViewById(greetingId) : null;
        String text = view instanceof android.widget.TextView ? String.valueOf(((android.widget.TextView) view).getText()) : null;
        int prefs = a.getSharedPreferences("state", android.content.Context.MODE_PRIVATE).getInt("clicks", -1);
        String file;
        try (java.io.FileInputStream in = a.openFileInput("clicks.txt")) {
            file = new String(in.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8);
        } catch (java.io.IOException e) {
            file = "error: " + e;
        }
        // The app's SQLite database (original SQLiteDatabase over the original
        // SQLite JNI): one row per click.
        String database;
        long rows = -1;
        try (android.database.sqlite.SQLiteDatabase db = a.openOrCreateDatabase("state.db", android.content.Context.MODE_PRIVATE, null);
             android.database.Cursor cursor = db.rawQuery("SELECT COUNT(*), MAX(clicks) FROM clicks", null)) {
            cursor.moveToFirst();
            rows = cursor.getLong(0);
            database = "rows=" + rows + " max=" + cursor.getInt(1);
        } catch (RuntimeException e) {
            database = "error: " + e;
        }
        String expected = counterId != 0 ? a.getString(counterId, 1) : null;
        synchronized (LOCK) {
            restored = "text=" + text + " prefs=" + prefs + " file=" + file + " db=" + database;
            restoredOk = expected != null && expected.equals(text) && prefs == 1 && "clicks=1".equals(file)
                    && "rows=1 max=1".equals(database);
        }
        HostLog.record("launcher.restored " + restored);
        pause();
    }

    /** A3 acceptance: the restored state matched what the first run saved. */
    public static boolean restoreVerified() {
        synchronized (LOCK) {
            return restoreCheck && restoredOk && finished && failure == null && "destroyed".equals(state);
        }
    }

    /**
     * A2 input: click the activity's button where it is drawn, through the
     * Win32 window (a posted left-button press and release), then wait until
     * the original OnClickListener has changed the greeting and a new frame
     * shows it. The activity is paused afterwards.
     */
    private static void click(final android.view.SurfaceControl layer) {
        Activity a;
        synchronized (LOCK) {
            a = resumedActivity;
        }
        if (a == null || layer == null) {
            fail("click: no resumed activity or window layer");
            return;
        }
        String pkg = a.getPackageName();
        int buttonId = a.getResources().getIdentifier("increment", "id", pkg);
        int counterId = a.getResources().getIdentifier("counter", "string", pkg);
        android.view.View button = buttonId != 0 ? a.findViewById(buttonId) : null;
        if (button == null || counterId == 0) {
            fail("click: button or counter resource not found");
            return;
        }
        int[] at = new int[2];
        button.getLocationInWindow(at);
        int x = at[0] + button.getWidth() / 2;
        int y = at[1] + button.getHeight() / 2;
        int greetingId = a.getResources().getIdentifier("greeting", "id", pkg);
        final android.view.View greeting = greetingId != 0 ? a.findViewById(greetingId) : null;
        final String counter = a.getString(counterId, 1);
        synchronized (LOCK) {
            expectedCounter = counter;
            framesBeforeClick = HostCompositor.frames(layer);
            clickDrawn = new DrawnFrame(button.getRootView(), layer, new java.util.function.BooleanSupplier() {
                @Override public boolean getAsBoolean() {
                    return greeting instanceof android.widget.TextView
                            && counter.equals(String.valueOf(((android.widget.TextView) greeting).getText()));
                }
            });
        }
        HostLog.record("launcher.click " + x + "," + y);
        if (!HostCompositor.click(layer, x, y)) {
            fail("click: the window did not take the input");
            return;
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {
                checkClick(layer, this);
            }
        }, 16);
    }

    private static void checkClick(android.view.SurfaceControl layer, Runnable again) {
        Activity a;
        String expected;
        long before;
        synchronized (LOCK) {
            if (finished) {
                return;
            }
            a = resumedActivity;
            expected = expectedCounter;
            before = framesBeforeClick;
            ++clickPolls;
        }
        int greetingId = a.getResources().getIdentifier("greeting", "id", a.getPackageName());
        android.view.View view = greetingId != 0 ? a.findViewById(greetingId) : null;
        String text = view instanceof android.widget.TextView
                ? String.valueOf(((android.widget.TextView) view).getText()) : null;
        long frames = HostCompositor.frames(layer);
        DrawnFrame drawn;
        synchronized (LOCK) {
            drawn = clickDrawn;
        }
        // The frame of the first traversal after the listener changed the
        // text, committed (DrawnFrame): it shows the counter.
        if (expected.equals(text) && drawn.shown(frames) && frames > before) {
            int[] frame = HostCompositor.capture(layer);
            int[] shown = HostCompositor.readWindow(layer);
            long[] input = HostCompositor.inputCounts(layer);
            synchronized (LOCK) {
                clickText = text;
                clickFrame = frame;
                clickWindow = shown;
                clickInput = input;
            }
            HostLog.record("launcher.clicked text=" + text + " frame=" + (frame != null ? frame[2] : -1) + " drawnAfter=" + drawn.framesAtDraw()
                    + " input=" + java.util.Arrays.toString(input) + " window=" + java.util.Arrays.toString(shown));
            type(layer);
            return;
        }
        if (clickPolls % 60 == 0) {
            HostLog.record("launcher.clickWait text=" + text + " frames=" + HostCompositor.frames(layer)
                    + " input=" + java.util.Arrays.toString(HostCompositor.inputCounts(layer)));
        }
        main.postDelayed(again, 16);
    }

    /**
     * The window's frame drawn from a state the condition holds in: the first
     * traversal whose pre-draw finds it true draws that state; once its frame
     * is committed to the window's layer, the layer's latest frame shows it.
     * With HWUI the frame is drawn on the RenderThread after the UI thread
     * has moved on, and a frame recorded before the change can still be
     * committed after it (GPU window stress, run 49234391147: the frame taken
     * after a click was the one drawn before the listener, identical to the
     * first frame), so the frame counter alone does not say which state a
     * frame shows. Hardware: the traversal's frame commit callback
     * (ViewTreeObserver.registerFrameCommitCallback, invoked after the swap,
     * which commits the frame to the layer here); software: a message after
     * the traversal (unlockCanvasAndPost committed it during the draw).
     * Used on the main thread.
     */
    private static final class DrawnFrame implements android.view.ViewTreeObserver.OnPreDrawListener {
        private final android.view.View root;
        private final android.view.SurfaceControl layer;
        private final java.util.function.BooleanSupplier condition;
        private long framesAtDraw = -1;
        private boolean committed;

        DrawnFrame(android.view.View root, android.view.SurfaceControl layer, java.util.function.BooleanSupplier condition) {
            this.root = root;
            this.layer = layer;
            this.condition = condition;
            root.getViewTreeObserver().addOnPreDrawListener(this);
        }

        @Override public boolean onPreDraw() {
            if (framesAtDraw >= 0 || !condition.getAsBoolean()) {
                return true;
            }
            framesAtDraw = HostCompositor.frames(layer);
            Runnable done = new Runnable() {
                @Override public void run() {
                    committed = true;
                }
            };
            android.view.ViewTreeObserver observer = root.getViewTreeObserver();
            if (root.isHardwareAccelerated()) {
                observer.registerFrameCommitCallback(done);
            } else {
                main.post(done);
            }
            observer.removeOnPreDrawListener(this);
            return true;
        }

        /** The frame drawn from the state is committed and is the layer's latest or older. */
        boolean shown(long frames) {
            return committed && frames > framesAtDraw;
        }

        long framesAtDraw() {
            return framesAtDraw;
        }
    }

    static boolean windowWasDrawn() {
        synchronized (LOCK) {
            return drawn;
        }
    }

    private static void advance(String from, String to, final ClientTransactionItem next) {
        synchronized (LOCK) {
            require(from);
            state = to;
        }
        // Post, so the next transaction starts after the current one returns,
        // as it would after a round trip to system_server.
        main.post(new Runnable() {
            @Override public void run() {
                schedule(next);
            }
        });
    }

    /** Product run: HostTask's transactions (on the main thread). */
    static void scheduleItems(ClientTransactionItem... items) {
        schedule(items);
    }

    static IApplicationThread applicationThread() {
        synchronized (LOCK) {
            return thread;
        }
    }

    static String packageName() {
        synchronized (LOCK) {
            return application != null ? application.packageName : null;
        }
    }

    /** The app's ApplicationInfo once prepare has built it, or null; read without LOCK. */
    static ApplicationInfo applicationInfo() {
        return application;
    }

    static HostPackageManager packages() {
        synchronized (LOCK) {
            return packages;
        }
    }

    static boolean interactive() {
        synchronized (LOCK) {
            return interactive;
        }
    }

    /** Product run: the task's last activity was destroyed. */
    static void taskEnded() {
        synchronized (LOCK) {
            if (!finished) {
                state = "destroyed";
                finished = true;
            }
        }
        // An app that runs its own Looper.loop on the main thread (SimpleX, to
        // catch every exception there) never returns to the engine's loop,
        // which would see that the task ended: the process ends from here.
        for (StackTraceElement frame : Thread.currentThread().getStackTrace()) {
            if ("loop".equals(frame.getMethodName()) && "android.os.Looper".equals(frame.getClassName())) {
                System.err.println("ANDRODOS_MAIN_LOOP=app");
                System.exit(0);
            }
        }
    }

    /** The engine ends this system app's process: its loop returns. */
    static void endSystemProcess() {
        taskEnded();
        Handler loop = main;
        if (loop != null) {
            loop.post(new Runnable() {
                @Override public void run() {}
            });
        }
    }

    private static void schedule(ClientTransactionItem... items) {
        ClientTransaction transaction = new ClientTransaction(thread);
        for (ClientTransactionItem item : items) {
            transaction.addTransactionItem(item);
        }
        try {
            thread.scheduleTransaction(transaction);
        } catch (RemoteException e) {
            fail("scheduleTransaction: " + e);
        }
    }

    private static void require(String expected) {
        if (!expected.equals(state)) {
            throw new IllegalStateException("AndroDos activity host in state " + state + ", expected " + expected);
        }
    }

    static void fail(String reason) {
        synchronized (LOCK) {
            if (!finished) {
                failure = reason;
                finished = true;
            }
        }
    }

    static String currentState() {
        synchronized (LOCK) {
            return state;
        }
    }

    /** Polled by the engine between original {@code Looper.loopOnce} calls. */
    public static boolean finished() {
        synchronized (LOCK) {
            return finished;
        }
    }

    /** {@code passed}, or the failure; plus the observed callbacks. */
    public static String result() {
        synchronized (LOCK) {
            return (failure == null ? (finished ? "passed" : "running") : "failed: " + failure)
                    + " state=" + state + " applications=" + applications + " callbacks=" + callbacks
                    + " context=" + contextFacts;
        }
    }

    /**
     * A1 acceptance: one Application, the exact original callback order of the
     * launched activity, and its context (package, APK, a resource string in the
     * host locale he-IL, the files directory).
     */
    public static boolean lifecycleVerified(String expectedGreeting) {
        synchronized (LOCK) {
            if (!finished || failure != null || !"destroyed".equals(state) || applications != 1) {
                return false;
            }
            String a = activity.name;
            List<String> expected = java.util.Arrays.asList("onCreate:" + a, "onStart:" + a, "onResume:" + a,
                    "onPause:" + a, "onStop:" + a, "onSaveInstanceState:" + a, "onDestroy:" + a);
            List<String> facts = java.util.Arrays.asList("package=" + application.packageName, "sourceDir=" + apk,
                    "greeting=" + expectedGreeting, "filesDir=true");
            return callbacks.equals(expected) && contextFacts.equals(facts);
        }
    }

    /**
     * A2 acceptance (first steps): with windows presented, the activity's first
     * frame reached its layer at the display size, drawn (more than one color);
     * its visible Win32 window showed exactly that frame; the lifecycle then
     * completed and no window was left.
     */
    public static boolean windowFrameVerified() {
        synchronized (LOCK) {
            int pixels = HostDisplayManager.width() * HostDisplayManager.height();
            return windows && finished && failure == null && "destroyed".equals(state) && firstFrame != null
                    && firstFrame[0] == HostDisplayManager.width() && firstFrame[1] == HostDisplayManager.height()
                    && firstFrame[2] >= 1 && firstFrame[3] > 1 && (firstFrame[5] & 1) == 0
                    && firstWindow != null && firstWindow[0] == HostDisplayManager.width()
                    && firstWindow[1] == HostDisplayManager.height() && firstWindow[2] == pixels && firstWindow[3] == 1
                    && HostCompositor.windows() == 0;
        }
    }

    /**
     * A2 text: click the activity's EditText (focus and input start through
     * the original InputMethodManager), type Hebrew into the Win32 window as
     * keyboard characters, and wait until the editor holds the text and a
     * frame drawn after that shows it. The activity is paused afterwards.
     */
    private static void type(final android.view.SurfaceControl layer) {
        Activity a;
        synchronized (LOCK) {
            a = resumedActivity;
        }
        int entryId = a.getResources().getIdentifier("entry", "id", a.getPackageName());
        android.view.View entry = entryId != 0 ? a.findViewById(entryId) : null;
        if (!(entry instanceof android.widget.EditText)) {
            fail("type: no EditText");
            return;
        }
        int[] at = new int[2];
        entry.getLocationInWindow(at);
        int x = at[0] + entry.getWidth() / 2;
        int y = at[1] + entry.getHeight() / 2;
        final android.widget.EditText editor = (android.widget.EditText) entry;
        synchronized (LOCK) {
            typedDrawn = new DrawnFrame(entry.getRootView(), layer, new java.util.function.BooleanSupplier() {
                @Override public boolean getAsBoolean() {
                    return TYPED.equals(String.valueOf(editor.getText()));
                }
            });
        }
        HostLog.record("launcher.focusEntry " + x + "," + y);
        if (!HostCompositor.click(layer, x, y)) {
            fail("type: the window did not take the input");
            return;
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {
                checkTyped(layer, (android.widget.EditText) entry, this);
            }
        }, 16);
    }

    private static void checkTyped(android.view.SurfaceControl layer, android.widget.EditText entry, Runnable again) {
        boolean send;
        synchronized (LOCK) {
            if (finished) {
                return;
            }
            ++typePolls;
            send = !typeSent && entry.isFocused() && HostInputMethodManager.hasEditor();
            if (send) {
                typeSent = true;
            }
        }
        if (send) {
            HostLog.record("launcher.type");
            if (!HostCompositor.type(layer, TYPED)) {
                fail("type: the window did not take the text");
                return;
            }
        }
        String text = String.valueOf(entry.getText());
        long frames = HostCompositor.frames(layer);
        DrawnFrame drawn;
        synchronized (LOCK) {
            drawn = typedDrawn;
        }
        if (TYPED.equals(text) && drawn.shown(frames)) {
            int[] frame = HostCompositor.capture(layer);
            int[] shown = HostCompositor.readWindow(layer);
            synchronized (LOCK) {
                typedText = text;
                typedFrame = frame;
                typedWindow = shown;
            }
            HostLog.record("launcher.typed text=" + text + " frame=" + (frame != null ? frame[2] : -1) + " drawnAfter=" + drawn.framesAtDraw()
                    + " window=" + java.util.Arrays.toString(shown));
            keys(layer, entry);
            return;
        }
        if (typePolls > 300) {
            // Not verified within about five seconds: record it and let the
            // lifecycle complete (windowTextVerified stays false).
            HostLog.record("launcher.typeTimeout focused=" + entry.isFocused() + " editor=" + HostInputMethodManager.hasEditor()
                    + " sent=" + typeSent + " text=" + text);
            pause();
            return;
        }
        if (typePolls % 60 == 0) {
            HostLog.record("launcher.typeWait focused=" + entry.isFocused() + " editor=" + HostInputMethodManager.hasEditor()
                    + " sent=" + typeSent + " text=" + text + " frames=" + frames);
        }
        main.postDelayed(again, 16);
    }

    // A2 keys: Backspace from the window, as key events.
    static final String AFTER_KEYS = "\u05e9\u05dc\u05d5\u05dd";  // "שלום"
    private static final int VK_BACK = 0x08;
    private static DrawnFrame keysDrawn;
    private static int keyPolls;
    private static String keyedText;
    private static int[] keyedFrame;
    private static int[] keyedWindow;

    /**
     * Presses Backspace in the window once for each character after the
     * Hebrew word (" AndroDos"), then waits for the editor to hold only the
     * word and for a frame drawn after that.
     */
    private static void keys(final android.view.SurfaceControl layer, final android.widget.EditText entry) {
        int presses = TYPED.length() - AFTER_KEYS.length();
        synchronized (LOCK) {
            keysDrawn = new DrawnFrame(entry.getRootView(), layer, new java.util.function.BooleanSupplier() {
                @Override public boolean getAsBoolean() {
                    return AFTER_KEYS.equals(String.valueOf(entry.getText()));
                }
            });
        }
        HostLog.record("launcher.keys " + presses);
        for (int i = 0; i < presses; i++) {
            if (!HostCompositor.key(layer, VK_BACK)) {
                fail("keys: the window did not take the key");
                return;
            }
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {
                checkKeys(layer, entry, this);
            }
        }, 16);
    }

    private static void checkKeys(android.view.SurfaceControl layer, android.widget.EditText entry, Runnable again) {
        synchronized (LOCK) {
            if (finished) {
                return;
            }
            ++keyPolls;
        }
        String text = String.valueOf(entry.getText());
        long frames = HostCompositor.frames(layer);
        DrawnFrame drawn;
        synchronized (LOCK) {
            drawn = keysDrawn;
        }
        if (AFTER_KEYS.equals(text) && drawn.shown(frames)) {
            int[] frame = HostCompositor.capture(layer);
            int[] shown = HostCompositor.readWindow(layer);
            synchronized (LOCK) {
                keyedText = text;
                keyedFrame = frame;
                keyedWindow = shown;
            }
            HostLog.record("launcher.keyed text=" + text + " frame=" + (frame != null ? frame[2] : -1) + " drawnAfter=" + drawn.framesAtDraw()
                    + " window=" + java.util.Arrays.toString(shown));
            resize(layer);
            return;
        }
        if (keyPolls > 300) {
            HostLog.record("launcher.keysTimeout text=" + text + " input=" + java.util.Arrays.toString(HostCompositor.inputCounts(layer)));
            resize(layer);
            return;
        }
        main.postDelayed(again, 16);
    }

    // A2 resize: the desktop sizes the window; the app relayouts and draws at the new size.
    static final int RESIZED_WIDTH = 960, RESIZED_HEIGHT = 600;
    private static int resizePolls;
    private static int[] resizedWindow;

    private static void resize(final android.view.SurfaceControl layer) {
        HostLog.record("launcher.resize " + RESIZED_WIDTH + "x" + RESIZED_HEIGHT);
        if (!HostCompositor.resize(layer, RESIZED_WIDTH, RESIZED_HEIGHT)) {
            pointer(layer);
            return;
        }
        main.postDelayed(new Runnable() {
            @Override public void run() {
                int[] size = HostCompositor.frameSize(layer);
                int polls;
                synchronized (LOCK) {
                    if (finished) {
                        return;
                    }
                    polls = ++resizePolls;
                }
                if (size != null && size[0] == RESIZED_WIDTH && size[1] == RESIZED_HEIGHT) {
                    int[] shown = HostCompositor.readWindow(layer);
                    synchronized (LOCK) {
                        resizedWindow = shown;
                    }
                    HostLog.record("launcher.resized window=" + java.util.Arrays.toString(shown));
                    pointer(layer);
                    return;
                }
                if (polls > 300) {
                    HostLog.record("launcher.resizeTimeout frame=" + java.util.Arrays.toString(size));
                    pointer(layer);
                    return;
                }
                main.postDelayed(this, 16);
            }
        }, 16);
    }

    /** A2 resize acceptance: the app drew at the new size and the window shows that frame. */
    public static boolean windowResizeVerified() {
        synchronized (LOCK) {
            return windowFrameVerified() && resizedWindow != null && resizedWindow[0] == RESIZED_WIDTH
                    && resizedWindow[1] == RESIZED_HEIGHT && resizedWindow[2] == RESIZED_WIDTH * RESIZED_HEIGHT && resizedWindow[3] == 1;
        }
    }

    // A2 pointer: hover, wheel and close through the window.
    private static int pointerPolls;
    private static boolean hovered;
    private static boolean hoverDelivered;
    private static int scrolledY;
    private static boolean closeRequested;

    /**
     * Moves the mouse over the button (hover), turns the wheel over the
     * scroll view, then closes the window from the desktop; the close must
     * finish the activity through the original pause, stop and destroy.
     */
    private static void pointer(final android.view.SurfaceControl layer) {
        Activity a;
        synchronized (LOCK) {
            a = resumedActivity;
        }
        String pkg = a.getPackageName();
        final android.view.View button = a.findViewById(a.getResources().getIdentifier("increment", "id", pkg));
        final android.view.View scroll = a.findViewById(a.getResources().getIdentifier("scroll", "id", pkg));
        if (button == null || scroll == null) {
            fail("pointer: views not found");
            return;
        }
        // The desktop's cursor is not over the window on a test machine, so
        // Windows reports leaving right after the synthetic move: record the
        // hover events the original dispatch delivers to the button (the
        // listener returns false, so the button handles them as usual).
        button.setOnHoverListener(new android.view.View.OnHoverListener() {
            @Override public boolean onHover(android.view.View v, android.view.MotionEvent e) {
                int action = e.getActionMasked();
                if (action == android.view.MotionEvent.ACTION_HOVER_ENTER || action == android.view.MotionEvent.ACTION_HOVER_MOVE) {
                    synchronized (LOCK) {
                        hoverDelivered = true;
                    }
                }
                return false;
            }
        });
        int[] at = new int[2];
        button.getLocationInWindow(at);
        HostCompositor.hover(layer, at[0] + button.getWidth() / 2, at[1] + button.getHeight() / 2);
        main.postDelayed(new Runnable() {
            @Override public void run() {
                checkPointer(layer, button, scroll, this);
            }
        }, 16);
    }

    private static void checkPointer(android.view.SurfaceControl layer, android.view.View button, android.view.View scroll, Runnable again) {
        int polls;
        synchronized (LOCK) {
            if (finished) {
                return;
            }
            polls = ++pointerPolls;
        }
        boolean wheelSent;
        synchronized (LOCK) {
            if (!hovered && (button.isHovered() || hoverDelivered)) {
                hovered = true;
            }
            wheelSent = scrolledY < 0;
        }
        if (hovered && !wheelSent) {
            int[] at = new int[2];
            scroll.getLocationInWindow(at);
            HostLog.record("launcher.hovered; wheel");
            synchronized (LOCK) {
                scrolledY = -1;
            }
            HostCompositor.wheel(layer, at[0] + scroll.getWidth() / 2, at[1] + scroll.getHeight() / 2, -360);
        } else if (wheelSent && scroll.getScrollY() > 0) {
            synchronized (LOCK) {
                scrolledY = scroll.getScrollY();
            }
            HostLog.record("launcher.scrolled y=" + scroll.getScrollY() + "; close");
            HostCompositor.close(layer);
            return;
        }
        if (polls > 300) {
            HostLog.record("launcher.pointerTimeout hovered=" + hovered + " scrollY=" + scroll.getScrollY());
            pause();
            return;
        }
        main.postDelayed(again, 16);
    }

    /** The desktop closed the window (WM_CLOSE): the app goes to the background, or its activities finish. */
    public static void windowCloseRequested() {
        if (interactive()) {
            if (!HostBackground.closeRequested()) {
                HostTask.closeAll();
            }
            return;
        }
        main.post(new Runnable() {
            @Override public void run() {
                synchronized (LOCK) {
                    if (finished || !"launching".equals(state)) {
                        return;
                    }
                    closeRequested = true;
                }
                HostLog.record("launcher.closeRequested");
                pause();
            }
        });
    }

    /** A2 pointer acceptance: hover reached the button, the wheel scrolled the view, the close finished the activity. */
    public static boolean windowPointerVerified() {
        synchronized (LOCK) {
            return windowFrameVerified() && hovered && scrolledY > 0;
        }
    }

    public static boolean windowCloseVerified() {
        synchronized (LOCK) {
            return windowFrameVerified() && closeRequested;
        }
    }

    /** A2 keys acceptance: the Backspace key events edited the text and the window shows it. */
    public static boolean windowKeysVerified() {
        synchronized (LOCK) {
            int pixels = HostDisplayManager.width() * HostDisplayManager.height();
            return windowTextVerified() && AFTER_KEYS.equals(keyedText)
                    && keyedFrame != null && typedFrame != null && keyedFrame[2] > typedFrame[2]
                    && keyedFrame[6] != typedFrame[6]
                    && keyedWindow != null && keyedWindow[2] == pixels && keyedWindow[3] == 1;
        }
    }

    /**
     * A2 text acceptance: Hebrew typed into the Win32 window reached the
     * focused EditText through the input method (commitText on the editor's
     * original input connection), and a later frame, identical in the window,
     * shows it.
     */
    public static boolean windowTextVerified() {
        synchronized (LOCK) {
            int pixels = HostDisplayManager.width() * HostDisplayManager.height();
            return windowClickVerified() && TYPED.equals(typedText)
                    && typedFrame != null && clickFrame != null && typedFrame[2] > clickFrame[2]
                    && typedFrame[6] != clickFrame[6]
                    && typedWindow != null && typedWindow[2] == pixels && typedWindow[3] == 1;
        }
    }

    /**
     * A2 input acceptance: the click through the Win32 window reached the
     * original button (press and release delivered and finished, at least one
     * handled), its OnClickListener changed the greeting to the counter text,
     * and a later frame, identical in the window, was drawn.
     */
    public static boolean windowClickVerified() {
        synchronized (LOCK) {
            int pixels = HostDisplayManager.width() * HostDisplayManager.height();
            return windowFrameVerified() && clickText != null && clickText.equals(expectedCounter)
                    && clickInput != null && clickInput[0] >= 2 && clickInput[1] == clickInput[0] && clickInput[2] >= 1
                    && clickFrame != null && firstFrame != null && clickFrame[2] > firstFrame[2]
                    && clickFrame[6] != firstFrame[6]
                    && clickWindow != null && clickWindow[2] == pixels && clickWindow[3] == 1;
        }
    }

    /**
     * Process shutdown before the VM is destroyed (an Android process is killed
     * instead): quits every other Looper thread the Framework started (for
     * example SurfaceSyncGroup's timer HandlerThread) and returns the names of
     * non-daemon threads still alive, which would keep DestroyJavaVM waiting.
     */
    public static List<String> shutdownThreads() throws InterruptedException {
        List<String> left = new ArrayList<>();
        Thread self = Thread.currentThread();
        HostNetwork.stop();
        for (Thread t : Thread.getAllStackTraces().keySet()) {
            if (t != self && t instanceof android.os.HandlerThread) {
                ((android.os.HandlerThread) t).quitSafely();
                t.join(2000);
            }
        }
        // AsyncTask's shared pool keeps a core thread for the life of the
        // process: shut the original executor down (idle workers end now,
        // running tasks finish), then wait for non-daemon threads.
        if (android.os.AsyncTask.THREAD_POOL_EXECUTOR instanceof java.util.concurrent.ExecutorService) {
            java.util.concurrent.ExecutorService pool = (java.util.concurrent.ExecutorService) android.os.AsyncTask.THREAD_POOL_EXECUTOR;
            pool.shutdown();
            pool.awaitTermination(10, java.util.concurrent.TimeUnit.SECONDS);
        }
        restPreferences();
        awaitWork(self);
        for (Thread t : Thread.getAllStackTraces().keySet()) {
            if (t != self && t.isAlive() && !t.isDaemon()) {
                left.add(t.getName());
            }
        }
        synchronized (LOCK) {
            threadsLeft = left.size();
        }
        HostLog.record("launcher.shutdownThreads left=" + left);
        return left;
    }

    /** The framework's thread that reads preferences stays 10 seconds for the next file; without one it ends now. The pool goes on. */
    private static void restPreferences() {
        try {
            java.lang.reflect.Field pool = Class.forName("android.app.SharedPreferencesImpl").getDeclaredField("sLoadExecutor");
            pool.setAccessible(true);
            ((java.util.concurrent.ThreadPoolExecutor) pool.get(null)).setKeepAliveTime(0, java.util.concurrent.TimeUnit.SECONDS);
        } catch (ReflectiveOperationException e) {
            HostLog.record("launcher.restPreferences " + e);
        }
    }

    /** How long the app's own threads may go on after its last activity, and how long they must all rest before it ends sooner. */
    private static final long WORK_MILLIS = 20_000;
    private static final long REST_MILLIS = 1_000;

    /**
     * Until the app's own threads ended, or none of them works any more: a pool's idle workers wait
     * for a task for good, and Android would not wait for them either. A thread rests while it is in
     * the same place, asleep or waiting; one that saves something moves on, and keeps the app here.
     */
    private static void awaitWork(Thread self) throws InterruptedException {
        long now = android.os.SystemClock.uptimeMillis();
        long end = now + WORK_MILLIS;
        long still = now;
        java.util.Map<Thread, StackTraceElement[]> before = working(self);
        while (!before.isEmpty() && now < end && now - still < REST_MILLIS) {
            Thread.sleep(100);
            java.util.Map<Thread, StackTraceElement[]> after = working(self);
            now = android.os.SystemClock.uptimeMillis();
            if (!resting(before, after)) {
                still = now;
            }
            before = after;
        }
        for (java.util.Map.Entry<Thread, StackTraceElement[]> e : before.entrySet()) {
            // Reported after the host-call list, so straight to the diagnostics.
            System.err.println("ANDRODOS_ACTIVITY_THREAD_WAIT=" + e.getKey().getName() + " at "
                    + java.util.Arrays.toString(e.getValue()));
        }
    }

    private static java.util.Map<Thread, StackTraceElement[]> working(Thread self) {
        java.util.Map<Thread, StackTraceElement[]> found = new java.util.HashMap<>();
        for (java.util.Map.Entry<Thread, StackTraceElement[]> e : Thread.getAllStackTraces().entrySet()) {
            Thread t = e.getKey();
            if (t != self && t.isAlive() && !t.isDaemon()) {
                found.put(t, e.getValue());
            }
        }
        return found;
    }

    /** Whether no thread of the second look moved since the first; a new one did. */
    private static boolean resting(java.util.Map<Thread, StackTraceElement[]> before, java.util.Map<Thread, StackTraceElement[]> after) {
        for (java.util.Map.Entry<Thread, StackTraceElement[]> e : after.entrySet()) {
            Thread.State state = e.getKey().getState();
            StackTraceElement[] then = before.get(e.getKey());
            StackTraceElement[] now = e.getValue();
            // In native code (no wait that Java knows of): at rest too, when it stays in the same call.
            boolean waits = state == Thread.State.WAITING || state == Thread.State.TIMED_WAITING || state == Thread.State.BLOCKED
                    || now.length == 0 || now[0].isNativeMethod();
            if (!waits || then == null || !java.util.Arrays.equals(then, now)) {
                return false;
            }
        }
        return true;
    }

    private static int threadsLeft;

    /**
     * A5 milestone 3 (art/framework/GPU-HOST.md "Device loss"): the GPU was
     * lost while HWUI drew the app's windows (called once, on HWUI's
     * RenderThread, which this must not block). As on a device without
     * accelerated rendering, from now on every window draws in software:
     * new windows get no hardware renderer, and each existing window's
     * renderer is switched off (neither enabled nor requested, so
     * ViewRootImpl.draw takes drawSoftware and does not initialize it again)
     * and the window is redrawn in full on the main thread.
     */
    public static void gpuLost(String signal) {
        android.view.ThreadedRenderer.sRendererEnabled = false;
        System.err.print("ANDRODOS_GPU_LOST_JAVA=renderer-disabled signal=" + signal + "\n");  // one write: native lines go to the same stream
        Handler handler;
        synchronized (LOCK) {
            handler = main;
        }
        if (handler == null) {
            return;
        }
        handler.post(new Runnable() {
            @Override public void run() {
                int switched = 0;
                String failure = null;
                try {
                    switched = drawWindowsInSoftware();
                } catch (ReflectiveOperationException | RuntimeException e) {
                    failure = e.toString();
                }
                System.err.print("ANDRODOS_GPU_LOST_SOFTWARE=" + (failure == null ? "windows=" + switched : "failed " + failure) + "\n");
                if (failure != null) {
                    // At minimum the app ends cleanly, saying why.
                    HostLog.record("launcher.gpuLostFinish");
                    finishAfterGpuLoss();
                }
            }
        });
    }

    private static int drawWindowsInSoftware() throws ReflectiveOperationException {
        android.view.WindowManagerGlobal global = android.view.WindowManagerGlobal.getInstance();
        java.lang.reflect.Field rootsField = android.view.WindowManagerGlobal.class.getDeclaredField("mRoots");
        java.lang.reflect.Field lockField = android.view.WindowManagerGlobal.class.getDeclaredField("mLock");
        rootsField.setAccessible(true);
        lockField.setAccessible(true);
        java.util.List<android.view.ViewRootImpl> roots;
        synchronized (lockField.get(global)) {
            @SuppressWarnings("unchecked")
            java.util.List<android.view.ViewRootImpl> all = (java.util.List<android.view.ViewRootImpl>) rootsField.get(global);
            roots = new ArrayList<>(all);
        }
        java.lang.reflect.Field attachInfoField = android.view.ViewRootImpl.class.getDeclaredField("mAttachInfo");
        java.lang.reflect.Field fullRedrawField = android.view.ViewRootImpl.class.getDeclaredField("mFullRedrawNeeded");
        Class<?> attachInfoClass = Class.forName("android.view.View$AttachInfo");
        java.lang.reflect.Field rendererField = attachInfoClass.getDeclaredField("mThreadedRenderer");
        java.lang.reflect.Field acceleratedField = attachInfoClass.getDeclaredField("mHardwareAccelerated");
        java.lang.reflect.Method setEnabled = android.view.ThreadedRenderer.class.getDeclaredMethod("setEnabled", boolean.class);
        java.lang.reflect.Method setRequested = android.view.ThreadedRenderer.class.getDeclaredMethod("setRequested", boolean.class);
        for (java.lang.reflect.AccessibleObject member : new java.lang.reflect.AccessibleObject[] {
                attachInfoField, fullRedrawField, rendererField, acceleratedField, setEnabled, setRequested}) {
            member.setAccessible(true);
        }
        int switched = 0;
        for (android.view.ViewRootImpl root : roots) {
            Object info = attachInfoField.get(root);
            Object renderer = rendererField.get(info);
            if (renderer != null) {
                setEnabled.invoke(renderer, false);
                setRequested.invoke(renderer, false);
            }
            acceleratedField.setBoolean(info, false);
            fullRedrawField.setBoolean(root, true);
            android.view.View view = root.getView();
            if (view != null) {
                view.invalidate();
            }
            switched++;
        }
        return switched;
    }

    /** The windows could not be switched to software: the app closes as when its window is closed. */
    private static void finishAfterGpuLoss() {
        System.err.print("ANDRODOS_APP_END=gpu-lost-without-software-fallback\n");
        if (interactive()) {
            HostTask.closeAll();
        } else {
            windowCloseRequested();
        }
    }

    /**
     * Non-daemon threads still running now (after the app closed and the
     * Framework's and host's threads were ended), each reported by name.
     * Android kills a finished app's process without waiting for its
     * threads; run-app ends the process the same way.
     */
    public static int threadsLeft() {
        Thread self = Thread.currentThread();
        List<String> left = new ArrayList<>();
        for (Thread t : Thread.getAllStackTraces().keySet()) {
            if (t != self && t.isAlive() && !t.isDaemon()) {
                left.add(t.getName());
            }
        }
        synchronized (LOCK) {
            threadsLeft = left.size();
        }
        if (!left.isEmpty()) {
            System.err.println("ANDRODOS_APP_THREADS_LEFT=" + left);
        }
        return left.size();
    }

    public static List<String> contextFacts() {
        synchronized (LOCK) {
            return Collections.unmodifiableList(new ArrayList<>(contextFacts));
        }
    }

    public static List<String> callbacks() {
        synchronized (LOCK) {
            return Collections.unmodifiableList(new ArrayList<>(callbacks));
        }
    }

    private static boolean pathsReported;
    /**
     * The paths the app sees for itself (art/framework/ACTIVITY-HOST.md "Guest
     * paths"), once per product run: its ApplicationInfo directories and its
     * context's directories, absolute and canonical. The product run requires
     * them to be guest paths that name neither the Windows user nor the host
     * data root (scripts/framework-windows-tests.py, app-windows-run.py).
     */
    private static void reportPaths(Activity a) {
        synchronized (LOCK) {
            if (pathsReported || !interactive) {
                return;
            }
            pathsReported = true;
        }
        StringBuilder line = new StringBuilder("ANDRODOS_APP_PATHS");
        android.content.pm.ApplicationInfo info = a.getApplicationInfo();
        String[][] values = {{"sourceDir", info.sourceDir}, {"publicSourceDir", info.publicSourceDir},
                {"dataDir", info.dataDir}, {"nativeLibraryDir", info.nativeLibraryDir}};
        for (String[] value : values) {
            line.append(' ').append(value[0]).append('=').append(value[1]);
        }
        java.io.File[] directories = {a.getFilesDir(), a.getCacheDir(), a.getCodeCacheDir(), a.getDataDir()};
        String[] names = {"filesDir", "cacheDir", "codeCacheDir", "contextDataDir"};
        for (int i = 0; i < directories.length; i++) {
            java.io.File directory = directories[i];
            line.append(' ').append(names[i]).append('=').append(directory == null ? "null" : directory.getAbsolutePath());
            String canonical;
            try {
                canonical = directory == null ? "null" : directory.getCanonicalPath();
            } catch (java.io.IOException e) {
                canonical = "error";
            }
            line.append(' ').append(names[i]).append("Canonical=").append(canonical);
        }
        System.err.println(line);
        // The environment, working directory and identity the app sees (the
        // product run requires an Android app process's, never a host value).
        StringBuilder environment = new StringBuilder("ANDRODOS_APP_ENV");
        for (java.util.Map.Entry<String, String> e : new java.util.TreeMap<>(System.getenv()).entrySet()) {
            environment.append(" env.").append(encode(e.getKey())).append('=').append(encode(e.getValue()));
        }
        for (String name : new String[] {"user.dir", "user.home", "user.name", "java.io.tmpdir", "java.home", "os.name"}) {
            environment.append(' ').append(name).append('=').append(encode(System.getProperty(name)));
        }
        String nodename;
        try {
            nodename = android.system.Os.uname().nodename;
        } catch (Throwable t) {
            nodename = "error";
        }
        environment.append(" nodename=").append(encode(nodename));
        System.err.println(environment);
        System.err.flush();
    }

    private static String encode(String value) {
        try {
            return value == null ? "null" : java.net.URLEncoder.encode(value, "UTF-8");
        } catch (java.io.UnsupportedEncodingException e) {
            throw new AssertionError(e);
        }
    }

    /** Records the original Activity callbacks as the original Application dispatches them. */
    private static final class Recorder implements Application.ActivityLifecycleCallbacks {
        private static void add(String name, Activity a) {
            synchronized (LOCK) {
                callbacks.add(name + ":" + a.getClass().getName());
            }
        }
        @Override public void onActivityCreated(Activity a, Bundle state) {
            add("onCreate", a);
            List<String> facts = new ArrayList<>();
            facts.add("package=" + a.getPackageName());
            facts.add("sourceDir=" + a.getApplicationInfo().sourceDir);
            try {
                int id = (Integer) a.getClass().getMethod("greetingResourceId").invoke(null);
                facts.add("greeting=" + a.getResources().getString(id));
            } catch (ReflectiveOperationException | RuntimeException e) {
                facts.add("greeting-error=" + e);
            }
            java.io.File files = a.getFilesDir();
            facts.add("filesDir=" + (files != null && files.isDirectory()));
            synchronized (LOCK) {
                contextFacts.clear();
                contextFacts.addAll(facts);
            }
            reportPaths(a);
        }
        @Override public void onActivityStarted(Activity a) { add("onStart", a); }
        @Override public void onActivityResumed(Activity a) {
            add("onResume", a);
            synchronized (LOCK) {
                resumedActivity = a;
            }
        }
        @Override public void onActivityPaused(Activity a) { add("onPause", a); }
        @Override public void onActivityStopped(Activity a) { add("onStop", a); }
        @Override public void onActivitySaveInstanceState(Activity a, Bundle state) { add("onSaveInstanceState", a); }
        @Override public void onActivityDestroyed(Activity a) { add("onDestroy", a); }
    }
}
