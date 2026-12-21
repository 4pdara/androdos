package com.androdos.resourcefixture;

// What the app can learn about the machine it runs on: its whole Java
// environment (System.getenv), the environment as the C library gives it
// (environ, getenv), every system property, the working directory, the
// kernel identity (uname), Environment's directories, canonical paths, and
// names that would leave the guest file system on a careless engine (8.3
// short names such as PROGRA~1, the host's own directories, "..").
// The product run requires that no value names the Windows user, the
// computer, a drive or a host directory, and that the environment is the one
// an Android 16 app process has (scripts/framework-windows-tests.py,
// require_host_environment). Lines are "key<TAB>value"; only values are
// checked, so the probe names below may name host directories.
final class HostEnvProbe {
    private HostEnvProbe() {}

    // Windows variables an app must never see, and the Android ones it must.
    static final String[] NAMES = {
        "USERPROFILE", "LOCALAPPDATA", "APPDATA", "TEMP", "TMP", "HOMEPATH", "HOMEDRIVE", "HOMESHARE",
        "USERNAME", "USERDOMAIN", "USERDNSDOMAIN", "COMPUTERNAME", "LOGONSERVER", "SystemRoot", "windir",
        "SystemDrive", "ProgramFiles", "ProgramFiles(x86)", "ProgramData", "PUBLIC", "OneDrive", "Path",
        "PATHEXT", "ComSpec", "ALLUSERSPROFILE", "ICU_DATA", "ANDRODOS_APP_ID", "ANDRODOS_CHECK_JNI",
        "ANDRODOS_BIONIC_LIBC", "ANDRODOS_JIT_CODE_DUMP", "ANDRODOS_FRAMEWORK_RESOURCES", "HOME", "USER",
        "TMPDIR", "PATH", "ANDROID_ROOT", "ANDROID_DATA", "ANDROID_ART_ROOT", "ANDROID_I18N_ROOT",
        "ANDROID_TZDATA_ROOT", "ANDROID_STORAGE", "EXTERNAL_STORAGE", "BOOTCLASSPATH"
    };

    // Names that resolve outside the guest file system if the engine let
    // them reach the host: 8.3 short names, host directories, parents.
    static final String[] PROBES = {
        ".", "..", "../../..", "../../../..", "", "/", "/data", "/system", "/data/..", "/data/../..",
        "/PROGRA~1", "/PROGRA~2", "PROGRA~1", "/Windows", "/WINDOWS/system32", "/Users", "/ProgramData/Microsoft",
        "/ProgramData", "../../../../Windows", "../../../../PROGRA~1", "/data/../../PROGRA~1",
        "/data/user/0/COMAND~1.RES", "/proc/self/cwd", "/proc/self/root", "/sdcard", "/storage/emulated/0"
    };

    static native String nativeDump(String files);

    static String value(Object value) {
        if (value == null) return "null";
        String text = String.valueOf(value);
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if (c < 0x20 || c == '%') out.append(String.format("%%%02X", (int) c));
            else out.append(c);
        }
        return out.toString();
    }

    static void line(StringBuilder out, String key, Object value) {
        out.append(key).append('\t').append(value(value)).append('\n');
    }

    static String error(Throwable t) {
        return "error=" + t.getClass().getName() + ": " + t.getMessage();
    }

    static void file(StringBuilder out, String key, java.io.File file) {
        if (file == null) {
            line(out, key, null);
            return;
        }
        line(out, key + ".path", file.getPath());
        line(out, key + ".absolute", file.getAbsolutePath());
        String canonical;
        try {
            canonical = file.getCanonicalPath();
        } catch (Throwable t) {
            canonical = error(t);
        }
        line(out, key + ".canonical", canonical);
    }

    static String read(String path) {
        try (java.io.FileInputStream in = new java.io.FileInputStream(path)) {
            java.io.ByteArrayOutputStream bytes = new java.io.ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            for (int n; (n = in.read(buffer)) > 0 && bytes.size() < 65536; ) bytes.write(buffer, 0, n);
            return new String(bytes.toByteArray(), java.nio.charset.StandardCharsets.UTF_8);
        } catch (Throwable t) {
            return error(t);
        }
    }

    static String run(android.content.Context context) {
        StringBuilder out = new StringBuilder();
        // The whole Java environment, and single lookups (System and Os).
        for (java.util.Map.Entry<String, String> e : new java.util.TreeMap<>(System.getenv()).entrySet()) {
            line(out, "java.environ." + e.getKey(), e.getValue());
        }
        for (String name : NAMES) {
            line(out, "java.getenv." + name, System.getenv(name));
            try {
                line(out, "java.osgetenv." + name, android.system.Os.getenv(name));
            } catch (Throwable t) {
                line(out, "java.osgetenv." + name, error(t));
            }
        }
        // Every system property (user.dir, user.home, java.io.tmpdir, user.name, ...).
        java.util.Properties properties = System.getProperties();
        for (String name : new java.util.TreeSet<>(properties.stringPropertyNames())) {
            line(out, "java.property." + name, properties.getProperty(name));
        }
        try {
            android.system.StructUtsname uname = android.system.Os.uname();
            line(out, "java.uname.sysname", uname.sysname);
            line(out, "java.uname.nodename", uname.nodename);
            line(out, "java.uname.release", uname.release);
            line(out, "java.uname.version", uname.version);
            line(out, "java.uname.machine", uname.machine);
        } catch (Throwable t) {
            line(out, "java.uname", error(t));
        }
        try {
            // Os.getpwuid is not in the public SDK: called as libcore has it.
            Object passwd = android.system.Os.class.getMethod("getpwuid", int.class)
                    .invoke(null, android.system.Os.getuid());
            for (String field : new String[] {"pw_name", "pw_dir", "pw_shell"}) {
                line(out, "java.getpwuid." + field.substring(3), passwd.getClass().getField(field).get(passwd));
            }
        } catch (Throwable t) {
            line(out, "java.getpwuid", error(t));
        }
        try {
            line(out, "java.hostname", java.net.InetAddress.getLocalHost().getHostName());
        } catch (Throwable t) {
            line(out, "java.hostname", error(t));
        }
        // Environment's directories (relative to ANDROID_DATA, ANDROID_ROOT, ...).
        file(out, "java.environment.data", android.os.Environment.getDataDirectory());
        file(out, "java.environment.root", android.os.Environment.getRootDirectory());
        file(out, "java.environment.storage", android.os.Environment.getStorageDirectory());
        file(out, "java.environment.downloadCache", android.os.Environment.getDownloadCacheDirectory());
        try {
            file(out, "java.environment.external", android.os.Environment.getExternalStorageDirectory());
        } catch (Throwable t) {
            line(out, "java.environment.external", error(t));
        }
        file(out, "java.context.files", context.getFilesDir());
        file(out, "java.context.cache", context.getCacheDir());
        file(out, "java.context.data", context.getDataDir());
        file(out, "java.tmpdir", new java.io.File(System.getProperty("java.io.tmpdir", "")));
        // Paths that must stay inside the guest file system.
        for (String probe : PROBES) {
            java.io.File f = new java.io.File(probe);
            file(out, "java.probe:" + probe, f);
            line(out, "java.probe:" + probe + ".exists", f.exists());
            String[] names = f.list();
            line(out, "java.probe:" + probe + ".list", names == null ? "null" : String.valueOf(names.length));
        }
        // The display and the languages the app was given (from the Windows
        // monitor's scale and the user's display languages): density, size,
        // locales, the layout direction of the configuration and of the
        // activity's window, and the process default locale.
        try {
            android.content.res.Configuration config = context.getResources().getConfiguration();
            line(out, "java.config.densityDpi", config.densityDpi);
            line(out, "java.metrics.densityDpi", context.getResources().getDisplayMetrics().densityDpi);
            line(out, "java.config.screenDp", config.screenWidthDp + "x" + config.screenHeightDp);
            line(out, "java.config.locales", config.getLocales().toLanguageTags());
            line(out, "java.config.layoutDirection",
                    config.getLayoutDirection() == android.view.View.LAYOUT_DIRECTION_RTL ? "rtl" : "ltr");
            line(out, "java.locale.default", java.util.Locale.getDefault().toLanguageTag());
            line(out, "java.locales.default", android.os.LocaleList.getDefault().toLanguageTags());
            line(out, "java.app.supportsRtl", (context.getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_SUPPORTS_RTL) != 0);
            if (context instanceof android.app.Activity) {
                android.view.View decor = ((android.app.Activity) context).getWindow().getDecorView();
                line(out, "java.window.layoutDirection",
                        decor.getLayoutDirection() == android.view.View.LAYOUT_DIRECTION_RTL ? "rtl" : "ltr");
                line(out, "java.window.title", ((android.app.Activity) context).getTitle());
            }
        } catch (Throwable t) {
            line(out, "java.config", error(t));
        }
        // /proc as the app may read it.
        line(out, "java.proc.cmdline", read("/proc/self/cmdline"));
        line(out, "java.proc.environ", read("/proc/self/environ"));
        // The same from native code, over the C library.
        String nativeText;
        try {
            System.loadLibrary("fixtureenv");
            nativeText = nativeDump(context.getFilesDir().getPath());
        } catch (Throwable t) {
            nativeText = "native\t" + value(error(t)) + "\n";
        }
        out.append(nativeText);
        out.append("end\tdone\n");
        return out.toString();
    }

    static void write(java.io.File files, String result) {
        try (java.io.FileOutputStream out = new java.io.FileOutputStream(new java.io.File(files, "hostenv.txt"))) {
            out.write(result.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException ignored) {
        }
    }
}
