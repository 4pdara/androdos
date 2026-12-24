// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.Application;
import android.app.ContentProviderHolder;
import android.app.LoadedApk;
import android.content.ContentProvider;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.ComponentInfo;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.PermissionGroupInfo;
import android.content.pm.PermissionInfo;
import android.content.pm.ProviderInfo;
import android.content.res.ApkAssets;
import android.content.res.XmlResourceParser;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;

import com.android.server.SystemConfig;

import org.xmlpull.v1.XmlPullParser;

import java.io.File;
import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.concurrent.Callable;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

/**
 * System apps (art/framework/SYSTEM-APPS.md, M4 groundwork): the packages the
 * engine staged from a pinned folder at {@code /system/priv-app/<Name>/} and
 * {@code /system/app/<Name>/}, with the device's configuration files in
 * {@code /system/etc}. What PackageManagerService and PermissionManagerService
 * do for them at boot, in the app's process:
 * <ul>
 * <li>each package directory is installed by the original parsers, as user
 *     apps are ({@link HostPackageInstaller#installSystem}); its certificates are
 *     read, and the engine has checked every byte against the folder's manifest;</li>
 * <li>the scan marks it as PackageManagerService does: {@code FLAG_SYSTEM},
 *     and {@code PRIVATE_FLAG_PRIVILEGED} for {@code priv-app}; a UID of its
 *     own and its data directory {@code /data/user/0/<package>};</li>
 * <li>{@code /system/etc/sysconfig} and {@code /system/etc/permissions} are
 *     read by the original {@code SystemConfig.readPermissions}: the
 *     privileged permission allowlist ({@code privapp-permissions}), the
 *     system features and the power-save allowlist;</li>
 * <li>install-time permissions are granted with PermissionManagerServiceImpl's
 *     rules (system_server code, written here from it): normal permissions;
 *     signature permissions to a package signed as the defining one; a
 *     privileged platform permission to a privileged app only when its
 *     {@code privapp-permissions} entry allows it (production devices run
 *     {@code ro.control_privapp_permissions=enforce}), otherwise refused;</li>
 * <li>{@code /system/etc/default-permissions} is read by the original
 *     {@code DefaultPermissionGrantPolicy} (its file discovery and parser,
 *     which also checks that each package is a system app), and each listed
 *     runtime permission the package requests is granted as its
 *     {@code grantRuntimePermissions} grants it.</li>
 * </ul>
 * The platform's permission definitions are framework-res's manifest (in this
 * runtime's framework.jar), read through the original {@code ApkAssets} XML
 * parser: the legacy {@code PackageParser} refuses that manifest, whose
 * {@code internal} permissions it predates.
 *
 * <p>Other packages reach a system app's exported services (the original
 * ActivityThread creates them from the system app's own {@code LoadedApk},
 * {@link HostServiceRecords}) and content providers ({@link #provider}), in the
 * app's process: there is one app process per run (docs/CODEX-HANDOFF.md).
 */
final class HostSystemApps {
    /** framework-res's package, relative to the runtime (the guest's "/"), as the resource provider loads it. */
    static final String FRAMEWORK = "boot/framework.jar";
    private static Map<String, PermissionInfo> platformPermissions;
    private static Map<String, PermissionGroupInfo> platformGroups;
    private static final String[] PARTITIONS = {"/system/priv-app", "/system/app"};
    /** The WebView provider in /system/app is HostWebViewProvider's (art/framework/WEBVIEW-HOST.md). */
    private static final String WEBVIEW_DIRECTORY = "AndroDosWebView";
    private static final int FIRST_UID = 10500;
    /** SystemConfig.ALLOW_ALL: the system partition may declare everything. */
    private static final int ALLOW_ALL = -1;
    private static final Object LOCK = new Object();

    /** One installed system package. */
    static final class SystemApp extends HostPackage {
        final boolean privileged;
        /** Its system user (1 and up) in a folder of version 2, else 0. */
        final int user;
        final Set<String> granted = new TreeSet<>();

        SystemApp(PackageParser.Package parsed, boolean privileged, int uid, String dataDir, int user) {
            super(parsed, uid, dataDir);
            this.privileged = privileged;
            this.user = user;
        }

        @Override
        int remoteUser() {
            return user == HostRemote.user() ? 0 : user;
        }

        @Override
        boolean enabled(ComponentInfo info) {
            if (remote()) {
                return HostPeer.enabled(this, info);
            }
            HostPackageManager packages = HostActivityLauncher.packages();
            return user == 0 || packages == null || packages.states().enabled(info);
        }

        @Override
        ApplicationInfo place(ApplicationInfo generated) {
            if (generated == null) {
                return null;
            }
            ApplicationInfo ai = new ApplicationInfo(generated);
            ai.uid = uid;
            ai.flags |= ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_INSTALLED;
            if (privileged) {
                ai.privateFlags |= ApplicationInfo.PRIVATE_FLAG_PRIVILEGED;
            }
            ai.sourceDir = parsed.baseCodePath;
            ai.publicSourceDir = parsed.baseCodePath;
            ai.dataDir = dataDir;
            ai.credentialProtectedDataDir = dataDir;
            ai.deviceProtectedDataDir = dataDir;
            String directory = new File(parsed.baseCodePath).getParent();
            // The engine unpacked them there, for the package's own process and for an app that loads its code.
            ai.nativeLibraryRootDir = directory + "/lib";
            ai.nativeLibraryRootRequiresIsa = true;
            ai.nativeLibraryDir = directory + "/lib/x86_64";
            if (ai.processName == null) {
                ai.processName = packageName;
            }
            return ai;
        }

        @Override
        Set<String> grants() {
            synchronized (LOCK) {
                return new TreeSet<>(granted);
            }
        }

        @Override
        void present(PackageInfo info, long flags) {
            HostMicroG.present(parsed, info, flags);
        }
    }

    /** One package of a folder of version 2. */
    static final class Listed {
        final String packageName;
        final String directory;
        final int user;
        final String userName;

        Listed(String packageName, String directory, int user, String userName) {
            this.packageName = packageName;
            this.directory = directory;
            this.user = user;
            this.userName = userName;
        }
    }

    /** What the engine staged says about processes: empty for version 1, whose packages run in the app's process. */
    private static Map<String, Listed> listed;

    private static Map<String, Listed> listed() {
        synchronized (LOCK) {
            if (listed != null) {
                return listed;
            }
            Map<String, Listed> read = new java.util.LinkedHashMap<>();
            List<String> users = new ArrayList<>();
            File manifest = new File("/system/system-apps.sha256");
            if (manifest.isFile()) {
                try (java.io.BufferedReader in = new java.io.BufferedReader(new java.io.InputStreamReader(
                        new java.io.FileInputStream(manifest), java.nio.charset.StandardCharsets.US_ASCII))) {
                    boolean processes = "androdos-system-apps 2".equals(in.readLine());
                    for (String line = in.readLine(); processes && line != null; line = in.readLine()) {
                        String[] parts = line.split(" ");
                        if ((parts.length == 4 || parts.length == 5) && "package".equals(parts[0])) {
                            if (!users.contains(parts[3])) {
                                users.add(parts[3]);
                            }
                            read.put("/system/" + parts[2], new Listed(parts[1], "/system/" + parts[2], users.indexOf(parts[3]) + 1, parts[3]));
                        }
                    }
                } catch (java.io.IOException e) {
                    report("ANDRODOS_SYSTEM_APPS_MANIFEST unreadable " + e);
                }
            }
            listed = read;
            return read;
        }
    }

    /** The first package of the system user this process runs, or null in an app's process. */
    static Listed main() {
        for (Listed package_ : listed().values()) {
            if (HostRemote.user() != 0 && package_.user == HostRemote.user()) {
                return package_;
            }
        }
        return null;
    }

    /** Whether a package is what the manifest calls it: its name, and the Android user it names. */
    static boolean matches(Listed package_, PackageParser.Package parsed) {
        String user = parsed.mSharedUserId == null ? parsed.packageName : parsed.mSharedUserId;
        return package_.packageName.equals(parsed.packageName) && package_.userName.equals(user);
    }

    static int uid(int user) {
        return FIRST_UID + user - 1;
    }

    private static final List<SystemApp> apps = new ArrayList<>();
    /** In a system app's process: its main package, which {@link #find} and {@link #all} leave out as the process's own. */
    private static SystemApp own;
    private static final Set<String> protectedBroadcasts = new TreeSet<>();
    /** Protection levels: the platform's, then those system apps define. */
    private static final Map<String, Integer> levels = new HashMap<>();
    /** Permissions defined by a system app, by name. */
    private static final Map<String, SystemApp> definers = new HashMap<>();
    private static final Map<String, ContentProvider> providers = new HashMap<>();
    private static SystemConfig config;

    private HostSystemApps() {}

    private static void report(String line) {
        System.err.println(line);
        System.err.flush();
    }

    /**
     * Installs the staged system packages (before the app's own permissions,
     * which may name permissions they define). {@code clientDataDir} is the
     * app's data directory: system apps' are beside it.
     */
    static void install(String clientPackage, int clientUid, String clientDataDir, HostPackageInstaller.Installed main) {
        Map<String, Listed> processes = listed();
        String dataRoot = new File(clientDataDir).getParent();
        int nextUid = FIRST_UID;
        for (String partition : PARTITIONS) {
            boolean privileged = partition.endsWith("/priv-app");
            File[] directories = new File(partition).listFiles();
            if (directories == null) {
                continue;
            }
            Arrays.sort(directories);
            for (File directory : directories) {
                if (!directory.isDirectory() || (!privileged && WEBVIEW_DIRECTORY.equals(directory.getName()))) {
                    continue;
                }
                Listed place = processes.get(directory.getPath());
                if (!processes.isEmpty() && place == null) {
                    report("ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=" + directory.getPath() + " message=No package line in the manifest");
                    continue;
                }
                if (main != null && place == main()) {
                    HostMicroG.prepare(main.parsed);  // in its own process too: what binds there is decided there
                    HostMicroG.start(main.parsed);
                    own = new SystemApp(main.parsed, privileged, clientUid, clientDataDir, place.user);
                    continue;
                }
                HostPackageInstaller.Installed installed;
                try {
                    installed = HostPackageInstaller.installSystem(directory);
                } catch (PackageParser.PackageParserException e) {
                    continue;  // reported by the installer; PackageManager skips a system package it cannot parse
                }
                PackageParser.Package parsed = installed.parsed;
                if (parsed.packageName.equals(clientPackage) || find(parsed.packageName) != null
                        || HostWebViewProvider.PACKAGE.equals(parsed.packageName)) {
                    report("ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=" + directory.getPath() + " message=Duplicate package " + parsed.packageName);
                    continue;
                }
                if (place != null && !matches(place, parsed)) {
                    report("ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=" + directory.getPath() + " message=Not the package or user the manifest names: "
                            + parsed.packageName + " " + parsed.mSharedUserId);
                    continue;
                }
                while (place == null && nextUid == clientUid || nextUid == HostTextToSpeech.uid() || nextUid == 10998 || nextUid == 10999) {
                    nextUid++;
                }
                HostMicroG.prepare(parsed);
                String dataDir = dataRoot + "/" + parsed.packageName;
                boolean here = place == null || place.user == HostRemote.user();
                // installd's part: the package's data directory exists before it runs.
                try {
                    if (here) {
                        android.system.Os.mkdir(dataDir, 0700);
                    }
                } catch (android.system.ErrnoException e) {
                    if (e.errno != android.system.OsConstants.EEXIST) {
                        report("ANDRODOS_SYSTEM_PACKAGE_DATA unavailable " + dataDir + " errno=" + e.errno);
                    }
                }
                if (here && place != null) {
                    // Until beta 15 its process unpacked them into its own data.
                    HostNativeLibraries.remove(parsed.packageName, new File(dataDir + "/lib"));
                }
                SystemApp app = new SystemApp(parsed, privileged, place != null ? uid(place.user) : nextUid++, dataDir, place != null ? place.user : 0);
                synchronized (LOCK) {
                    apps.add(app);
                }
                ApplicationInfo ai = app.applicationInfo(0);
                report("ANDRODOS_SYSTEM_PACKAGE_INSTALLED package=" + app.packageName + " versionCode=" + parsed.getLongVersionCode()
                        + " path=" + directory.getPath() + " privileged=" + privileged + " uid=" + app.uid
                        + " flags=0x" + Integer.toHexString(ai.flags) + " privateFlags=0x" + Integer.toHexString(ai.privateFlags)
                        + " certificates=" + (parsed.mSigningDetails == null || parsed.mSigningDetails.signatures == null
                                ? 0 : parsed.mSigningDetails.signatures.length)
                        + (place == null ? "" : " user=" + place.userName + " here=" + here));
                HostLog.record("system.install " + app.packageName);
            }
        }
        if (installed().isEmpty()) {
            return;
        }
        try {
            readConfiguration();
        } catch (RuntimeException e) {
            report("ANDRODOS_SYSTEM_CONFIG unreadable " + e);
        }
        readPermissionDefinitions();
        grantInstallPermissions();
    }

    /** /system/etc/sysconfig, then /system/etc/permissions, as SystemConfig.readAllPermissionsFromXml begins. */
    private static void readConfiguration() {
        SystemConfig read = new SystemConfig(false);
        XmlPullParser parser = android.util.Xml.newPullParser();
        File root = Environment.getRootDirectory();
        read.readPermissions(parser, Environment.buildPath(root, "etc", "sysconfig"), ALLOW_ALL);
        read.readPermissions(parser, Environment.buildPath(root, "etc", "permissions"), ALLOW_ALL);
        synchronized (LOCK) {
            config = read;
        }
        report("ANDRODOS_SYSTEM_CONFIG privapp_packages=" + new TreeSet<>(read.getPermissionAllowlist().getPrivilegedAppAllowlist().keySet())
                + " features=" + new TreeSet<>(read.getAvailableFeatures().keySet())
                + " allow_in_power_save=" + new TreeSet<>(read.getAllowInPowerSave()));
    }

    /** Broadcasts only the system sends: the platform manifest's and system apps' {@code <protected-broadcast>}. */
    static boolean protectedBroadcast(String action) {
        synchronized (LOCK) {
            if (protectedBroadcasts.contains(action)) {
                return true;
            }
        }
        for (SystemApp app : installed()) {
            if (app.parsed.protectedBroadcasts != null && app.parsed.protectedBroadcasts.contains(action)) {
                return true;
            }
        }
        return false;
    }

    /** The protection level of each permission in framework-res's manifest; empty when it cannot be read. */
    static Map<String, Integer> platformLevels() {
        Map<String, Integer> result = new HashMap<>();
        for (PermissionInfo permission : platformPermissions().values()) {
            result.put(permission.name, permission.protectionLevel);
        }
        return result;
    }

    /** The permission groups of framework-res's manifest. */
    static Map<String, PermissionGroupInfo> platformGroups() {
        platformPermissions();
        return platformGroups;
    }

    /** The permissions of framework-res's manifest, read once; empty when it cannot be read. */
    static synchronized Map<String, PermissionInfo> platformPermissions() {
        if (platformPermissions != null) {
            return platformPermissions;
        }
        Map<String, PermissionInfo> platform = new HashMap<>();
        Map<String, PermissionGroupInfo> groups = new HashMap<>();
        try {
            ApkAssets assets = ApkAssets.loadFromPath(FRAMEWORK);
            try (XmlResourceParser parser = assets.openXml("AndroidManifest.xml")) {
                for (int type = parser.next(); type != XmlPullParser.END_DOCUMENT; type = parser.next()) {
                    if (type != XmlPullParser.START_TAG || parser.getDepth() != 2) {
                        continue;
                    }
                    if ("protected-broadcast".equals(parser.getName())) {
                        for (int i = 0; i < parser.getAttributeCount(); i++) {
                            if (parser.getAttributeNameResource(i) == android.R.attr.name) {
                                synchronized (LOCK) {
                                    protectedBroadcasts.add(parser.getAttributeValue(i));
                                }
                            }
                        }
                    }
                    boolean group = "permission-group".equals(parser.getName());
                    if (!group && !"permission".equals(parser.getName())) {
                        continue;
                    }
                    PermissionInfo info = new PermissionInfo();
                    info.packageName = "android";
                    int level = PermissionInfo.PROTECTION_NORMAL;
                    for (int i = 0; i < parser.getAttributeCount(); i++) {
                        switch (parser.getAttributeNameResource(i)) {
                            case android.R.attr.name:
                                info.name = parser.getAttributeValue(i);
                                break;
                            case android.R.attr.protectionLevel:
                                level = parser.getAttributeIntValue(i, PermissionInfo.PROTECTION_NORMAL);
                                break;
                            case android.R.attr.permissionGroup:
                                info.group = parser.getAttributeValue(i);
                                break;
                            case android.R.attr.label:
                                info.labelRes = parser.getAttributeResourceValue(i, 0);
                                break;
                            case android.R.attr.description:
                                info.descriptionRes = parser.getAttributeResourceValue(i, 0);
                                break;
                            case android.R.attr.icon:
                                info.icon = parser.getAttributeResourceValue(i, 0);
                                break;
                            default:
                                break;
                        }
                    }
                    if (info.name == null) {
                        continue;
                    }
                    if (group) {
                        PermissionGroupInfo of = new PermissionGroupInfo();
                        of.name = info.name;
                        of.packageName = info.packageName;
                        of.labelRes = info.labelRes;
                        of.descriptionRes = info.descriptionRes;
                        of.icon = info.icon;
                        groups.put(of.name, of);
                    } else if (!platform.containsKey(info.name)) {
                        info.protectionLevel = PermissionInfo.fixProtectionLevel(level);
                        info.flags = PermissionInfo.FLAG_INSTALLED;
                        platform.put(info.name, info);
                    }
                }
            } finally {
                assets.close();
            }
        } catch (Throwable e) {
            report("ANDRODOS_PLATFORM_PERMISSIONS unreadable " + e);
        }
        platformGroups = groups;
        platformPermissions = platform;
        return platform;
    }

    /** The platform's permissions, then those the system apps define. */
    private static void readPermissionDefinitions() {
        Map<String, Integer> platform = platformLevels();
        synchronized (LOCK) {
            levels.putAll(platform);
            for (SystemApp app : installed()) {
                for (PackageParser.Permission p : app.parsed.permissions) {
                    if (!levels.containsKey(p.info.name)) {
                        levels.put(p.info.name, p.info.protectionLevel);
                        definers.put(p.info.name, app);
                    }
                }
            }
        }
        report("ANDRODOS_PLATFORM_PERMISSIONS count=" + platform.size());
    }

    private static boolean signedAlike(SystemApp app, SystemApp definer) {
        return alike(app.parsed.mSigningDetails, definer.parsed.mSigningDetails);
    }

    /**
     * PermissionManagerServiceImpl's install-time decision for a system
     * package (shouldGrantPermissionBySignature, shouldGrantPermissionByProtectionFlags,
     * canGrantPrivilegedPermission): "granted ..." or why not.
     */
    private static String decide(SystemApp app, String permission, Integer level) {
        if (level == null) {
            return "unknown permission";
        }
        int base = level & PermissionInfo.PROTECTION_MASK_BASE;
        int flags = level & PermissionInfo.PROTECTION_MASK_FLAGS;
        if (base == PermissionInfo.PROTECTION_NORMAL) {
            return "granted normal";
        }
        if (base == PermissionInfo.PROTECTION_DANGEROUS) {
            return "runtime";
        }
        if (base != PermissionInfo.PROTECTION_SIGNATURE && base != PermissionInfo.PROTECTION_INTERNAL) {
            return "refused protection " + base;
        }
        SystemApp definer = definers.get(permission);
        if (base == PermissionInfo.PROTECTION_SIGNATURE && definer != null && signedAlike(app, definer)) {
            return "granted signature";
        }
        if ((flags & PermissionInfo.PROTECTION_FLAG_PRIVILEGED) != 0 && app.privileged) {
            if (definer != null) {
                return "granted privileged";  // the allowlist covers platform permissions only
            }
            if (config == null) {
                return "refused privileged no system configuration";
            }
            Boolean allowed = config.getPermissionAllowlist().getPrivilegedAppAllowlistState(app.packageName, permission);
            if (Boolean.TRUE.equals(allowed)) {
                return "granted privileged allowlisted";
            }
            return allowed == null ? "refused privileged not in privapp-permissions allowlist" : "refused privileged deny-permission";
        }
        if ((flags & PermissionInfo.PROTECTION_FLAG_PREINSTALLED) != 0) {
            return "granted preinstalled";
        }
        return "refused " + (base == PermissionInfo.PROTECTION_SIGNATURE ? "signature" : "internal");
    }

    private static void grantInstallPermissions() {
        synchronized (LOCK) {
            for (SystemApp app : installed()) {
                for (String permission : new TreeSet<>(app.parsed.requestedPermissions)) {
                    Integer level = levels.get(permission);
                    String decision = decide(app, permission, level);
                    if (decision.startsWith("granted")) {
                        app.granted.add(permission);
                    }
                    report("ANDRODOS_SYSTEM_PERMISSION package=" + app.packageName + " permission=" + permission
                            + " level=" + (level == null ? "none" : "0x" + Integer.toHexString(level)) + " decision=" + decision);
                    if (decision.startsWith("refused privileged")) {
                        // PermissionManagerServiceImpl's warning, with enforcement on.
                        report("ANDRODOS_PRIVAPP_PERMISSION_REFUSED package=" + app.packageName + " permission=" + permission
                                + " path=" + new File(app.parsed.baseCodePath).getParent());
                    }
                }
            }
        }
    }

    /**
     * /system/etc/default-permissions, read by the original
     * DefaultPermissionGrantPolicy (getDefaultPermissionFiles, parse: only
     * system packages that support runtime permissions are kept), and its
     * grantDefaultPermissionExceptions: a dangerous permission the package
     * requests is granted (fixed when the file says so). Needs the package
     * service: called when the app attaches, before it is bound.
     */
    static void grantDefaultPermissions() {
        if (installed().isEmpty()) {
            return;
        }
        Handler handler = null;
        try {
            Context context = ActivityThread.currentActivityThread().getSystemContext();
            Class<?> policyClass = Class.forName("com.android.server.pm.permission.DefaultPermissionGrantPolicy");
            Class<?> wrapperClass = Class.forName("com.android.server.pm.permission.DefaultPermissionGrantPolicy$PackageManagerWrapper");
            Class<?> grantClass = Class.forName("com.android.server.pm.permission.DefaultPermissionGrantPolicy$DefaultPermissionGrant");
            Constructor<?> constructor = policyClass.getDeclaredConstructor(Context.class);
            constructor.setAccessible(true);
            Object policy = constructor.newInstance(context);
            Field handlerField = policyClass.getDeclaredField("mHandler");
            handlerField.setAccessible(true);
            handler = (Handler) handlerField.get(policy);
            Field wrapperField = policyClass.getDeclaredField("NO_PM_CACHE");
            wrapperField.setAccessible(true);
            Method read = policyClass.getDeclaredMethod("readDefaultPermissionExceptionsLocked", wrapperClass);
            read.setAccessible(true);
            @SuppressWarnings("unchecked")
            Map<String, List<?>> exceptions = (Map<String, List<?>>) read.invoke(policy, wrapperField.get(policy));
            Field nameField = grantClass.getDeclaredField("name");
            Field fixedField = grantClass.getDeclaredField("fixed");
            nameField.setAccessible(true);
            fixedField.setAccessible(true);
            Map<String, List<?>> sorted = new TreeMap<>(exceptions);
            report("ANDRODOS_DEFAULT_PERMISSIONS packages=" + sorted.keySet());
            for (Map.Entry<String, List<?>> entry : sorted.entrySet()) {
                SystemApp app = find(entry.getKey());
                if (app == null && own != null && own.packageName.equals(entry.getKey())) {
                    app = own;
                }
                if (app == null) {
                    continue;
                }
                for (Object grant : entry.getValue()) {
                    String permission = (String) nameField.get(grant);
                    boolean fixed = fixedField.getBoolean(grant);
                    String decision;
                    synchronized (LOCK) {
                        Integer level = levels.get(permission);
                        if (level == null || (level & PermissionInfo.PROTECTION_MASK_BASE) != PermissionInfo.PROTECTION_DANGEROUS) {
                            decision = "ignored not dangerous";
                        } else if (!app.parsed.requestedPermissions.contains(permission)) {
                            decision = "ignored not requested";
                        } else {
                            app.granted.add(permission);
                            decision = fixed ? "granted default fixed" : "granted default";
                        }
                    }
                    report("ANDRODOS_SYSTEM_PERMISSION package=" + app.packageName + " permission=" + permission
                            + " source=default-permissions decision=" + decision);
                }
            }
        } catch (Throwable e) {
            Throwable cause = e instanceof java.lang.reflect.InvocationTargetException && e.getCause() != null ? e.getCause() : e;
            report("ANDRODOS_DEFAULT_PERMISSIONS unavailable " + cause);
        } finally {
            if (handler != null) {
                handler.getLooper().quitSafely();
            }
        }
    }

    /** Every system package, this process's own included. */
    private static List<SystemApp> installed() {
        synchronized (LOCK) {
            List<SystemApp> list = new ArrayList<>(apps);
            if (own != null) {
                list.add(0, own);
            }
            return list;
        }
    }

    /** The process of a system user runs: its packages are told that the device started. */
    static void started() {
        report("ANDRODOS_SYSTEM_PROCESS started user=" + main().userName + " uid=" + android.os.Process.myUid());
        for (SystemApp app : installed()) {
            if (!app.remote()) {
                HostBroadcasts.booted(app.packageName, app.uid);
            }
        }
    }

    /** This process's own system package, or null in an app's process. */
    static SystemApp own() {
        synchronized (LOCK) {
            return own;
        }
    }

    static List<SystemApp> all() {
        synchronized (LOCK) {
            return new ArrayList<>(apps);
        }
    }

    static SystemApp find(String packageName) {
        synchronized (LOCK) {
            for (SystemApp app : apps) {
                if (app.packageName.equals(packageName)) {
                    return app;
                }
            }
        }
        return null;
    }

    /** The packages with a UID (those of one Android user share it), this process's own included. */
    static List<SystemApp> forUid(int uid) {
        List<SystemApp> list = new ArrayList<>();
        for (SystemApp app : installed()) {
            if (app.uid == uid) {
                list.add(app);
            }
        }
        return list;
    }

    /** Whether a system app's UID holds a permission. */
    static boolean holds(int uid, String permission) {
        for (SystemApp app : forUid(uid)) {
            synchronized (LOCK) {
                if (app.granted.contains(permission)) {
                    return true;
                }
            }
        }
        return false;
    }

    /** The protection level of a permission of the platform or a system app; null when nobody defines it. */
    static Integer level(String permission) {
        synchronized (LOCK) {
            return levels.get(permission);
        }
    }

    /** Whether the package that defines a permission is a system app signed like this. */
    static boolean definedAlike(String permission, PackageParser.SigningDetails signers) {
        SystemApp definer;
        synchronized (LOCK) {
            definer = definers.get(permission);
        }
        return definer != null && alike(signers, definer.parsed.mSigningDetails);
    }

    static boolean alike(PackageParser.SigningDetails own, PackageParser.SigningDetails source) {
        return own != null && source != null && own.signatures != null && source.signatures != null
                && (own.signaturesMatchExactly(source) || own.hasAncestorOrSelf(source));
    }

    /**
     * Whether another package that requests {@code permission} gets it at
     * install: a normal permission a system app defines (as an app gets
     * GSF's READ_GSERVICES), or a signature one of a system app with a
     * process of its own that is signed alike. Platform permissions keep
     * HostPermissions' policy.
     */
    static boolean grantsClient(String permission, PackageParser.Package client) {
        Integer level;
        SystemApp definer;
        synchronized (LOCK) {
            definer = definers.get(permission);
            level = definer == null ? null : levels.get(permission);
        }
        if (level == null) {
            return false;
        }
        int base = level & PermissionInfo.PROTECTION_MASK_BASE;
        if (base != PermissionInfo.PROTECTION_SIGNATURE || definer.user == 0) {
            return base == PermissionInfo.PROTECTION_NORMAL;
        }
        if (client.mSigningDetails == PackageParser.SigningDetails.UNKNOWN) {
            try {
                PackageParser.collectCertificates(client, true);
            } catch (PackageParser.PackageParserException | RuntimeException e) {
                return false;
            }
        }
        return alike(client.mSigningDetails, definer.parsed.mSigningDetails);
    }

    /** The features the system configuration declares (SystemConfig, as PackageManager reports them). */
    static java.util.Set<String> features() {
        synchronized (LOCK) {
            return config == null ? java.util.Collections.<String>emptySet()
                    : new java.util.TreeSet<>(config.getAvailableFeatures().keySet());
        }
    }

    /** System apps on the power-save allowlist (sysconfig allow-in-power-save), as DeviceIdleController keeps installed ones. */
    static List<String> powerSaveAllowlist() {
        List<String> names = new ArrayList<>();
        synchronized (LOCK) {
            if (config != null) {
                for (SystemApp app : installed()) {
                    if (config.getAllowInPowerSave().contains(app.packageName)) {
                        names.add(app.packageName);
                    }
                }
            }
        }
        Collections.sort(names);
        return names;
    }

    /** Whether {@code callerUid} may open a provider, else SecurityException; a package of the same UID always may. */
    static void checkProvider(ProviderInfo info, String authority, int callerUid) {
        int owner = info.applicationInfo.uid;
        if (callerUid == owner || HostUriGrants.gave(authority, callerUid)) {
            return;
        }
        if (!info.exported) {
            report("ANDRODOS_SYSTEM_PROVIDER_DENIED authority=" + authority + " reason=not-exported");
            throw new SecurityException("Permission Denial: opening provider " + info.name + " from (uid " + callerUid
                    + ") that is not exported from uid " + owner);
        }
        if (!held(info.readPermission, callerUid) && !held(info.writePermission, callerUid)) {
            report("ANDRODOS_SYSTEM_PROVIDER_DENIED authority=" + authority + " reason=permission");
            throw new SecurityException("Permission Denial: opening provider " + info.name + " from (uid " + callerUid
                    + ") requires " + info.readPermission + " or " + info.writePermission);
        }
    }

    private static boolean held(String permission, int uid) {
        return permission == null || HostPermissions.holds(permission, uid);
    }

    /**
     * A system app's content provider for another package
     * (ContentProviderHelper.getContentProviderImpl): exported, and the caller
     * holds its read or its write permission (checkContentProviderPermission),
     * else SecurityException. The provider is created once, on the main
     * thread, from the system app's own LoadedApk and Application, as
     * ActivityThread.installProvider creates one, and handed out like any
     * external provider. Null when no system app has the authority.
     */
    static ContentProviderHolder provider(String authority, int callerUid) {
        SystemApp owner = null;
        PackageParser.Provider found = null;
        for (SystemApp app : all()) {
            found = app.provider(authority);
            if (found != null) {
                owner = app;
                break;
            }
        }
        if (found == null) {
            // In a system app's process: an app's, while the app runs (checked there).
            for (HostClients.Client client : HostClients.all()) {
                PackageParser.Provider p = client.provider(authority);
                if (p != null) {
                    return HostPeer.provider(client, client.providerInfo(p, 0), authority);
                }
            }
            return null;
        }
        final ProviderInfo info = owner.providerInfo(found, PackageManager.GET_URI_PERMISSION_PATTERNS);
        if (info == null) {
            return null;
        }
        if (!owner.remote() || !info.grantUriPermissions) {
            checkProvider(info, authority, callerUid);
        }
        if (owner.remote()) {
            // Checked there, where the caller is who the engine says, and what was given to it is known.
            return HostPeer.provider(owner, info, authority);
        }
        String key = info.packageName + "/" + info.name;
        ContentProvider instance;
        synchronized (LOCK) {
            instance = providers.get(key);
        }
        if (instance == null) {
            try {
                ContentProvider created = onMainThread(new Callable<ContentProvider>() {
                    @Override public ContentProvider call() throws Exception {
                        return create(info);
                    }
                });
                synchronized (LOCK) {
                    instance = providers.get(key);
                    if (instance == null) {
                        instance = created;
                        providers.put(key, created);
                    }
                }
                report("ANDRODOS_SYSTEM_PROVIDER created authority=" + authority + " package=" + info.packageName + " class=" + info.name);
            } catch (Exception e) {
                report("ANDRODOS_SYSTEM_PROVIDER failed authority=" + authority + " " + e);
                return null;
            }
        }
        ContentProviderHolder holder = new ContentProviderHolder(info);
        holder.provider = instance.getIContentProvider();
        holder.noReleaseNeeded = true;
        return holder;
    }

    private static ContentProvider create(ProviderInfo info) throws Exception {
        ActivityThread thread = ActivityThread.currentActivityThread();
        LoadedApk apk = thread.getPackageInfoNoCheck(info.applicationInfo);
        Thread current = Thread.currentThread();
        ClassLoader kept = current.getContextClassLoader();
        try {
            // The package's Application (created once, as the process of the package has one).
            Application application = apk.makeApplicationInner(false, thread.getInstrumentation());
            ContentProvider provider = apk.getAppFactory().instantiateProvider(apk.getClassLoader(), info.name);
            provider.attachInfo(application, info);
            return provider;
        } finally {
            // LoadedApk sets the thread's context class loader to the package's: the app's stays.
            current.setContextClassLoader(kept);
        }
    }

    private static <T> T onMainThread(Callable<T> task) throws Exception {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            return task.call();
        }
        FutureTask<T> future = new FutureTask<>(task);
        HostActivityLauncher.post(future);
        return future.get(30, TimeUnit.SECONDS);
    }

    /**
     * After the original ActivityThread created a system app's service on the
     * main thread (its LoadedApk set the thread's context class loader to the
     * package's), the app's own loader is restored there.
     */
    static void keepContextClassLoader() {
        final ClassLoader kept = Looper.getMainLooper().getThread().getContextClassLoader();
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                Thread.currentThread().setContextClassLoader(kept);
            }
        });
    }
}
