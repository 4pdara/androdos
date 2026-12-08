// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.pkg.FrameworkPackageUserState;

import java.io.File;
import java.util.Collections;

/**
 * The WebView provider package the host package manager knows besides the
 * app (art/framework/WEBVIEW-HOST.md, milestone 1): {@code com.androdos.webview},
 * preinstalled in the runtime's read-only {@code /system} as a system app is
 * on a device ({@code system/app/AndroDosWebView/AndroDosWebView.apk} beside
 * the app's {@code app.apk}, its native library in
 * {@code /system/app/AndroDosWebView/lib/x86_64}).
 *
 * <p>Every answer comes from the original {@code PackageParser} reading the
 * provider APK: its meta-data {@code com.android.webview.WebViewLibrary} and,
 * as for any APK in a system directory, its signing certificates without
 * re-verifying the content digests ({@code collectCertificates(pkg, true)},
 * as the package manager does for system APKs; the APK's v2 signature is
 * verified by the official apksigner when it is built and its SHA-256 is
 * checked before it is staged).
 */
final class HostWebViewProvider {
    static final String PACKAGE = "com.androdos.webview";
    /** Relative to the runtime directory, as the app's own {@code app.apk}. */
    static final String APK = "system/app/AndroDosWebView/AndroDosWebView.apk";
    static final String LIBRARY_DIRECTORY = "/system/app/AndroDosWebView/lib/x86_64";
    private static final FrameworkPackageUserState STATE = FrameworkPackageUserState.DEFAULT;

    private final PackageParser.Package parsed;
    private final ApplicationInfo app;
    final int uid;
    final String signatures;

    private HostWebViewProvider(PackageParser.Package parsed, ApplicationInfo app, String signatures) {
        this.parsed = parsed;
        this.app = app;
        this.signatures = signatures;
        // A UID of its own, as the provider package has on a device.
        this.uid = app.uid == 10999 ? 10998 : 10999;
    }

    /** The staged provider, or null when the runtime has none (no WebView on this device). */
    static HostWebViewProvider load(ApplicationInfo app) {
        if (!new File(APK).isFile()) {
            HostLog.record("webview.provider absent");
            return null;
        }
        try {
            PackageParser.Package parsed = new PackageParser().parsePackage(new File(APK), 0);
            if (!PACKAGE.equals(parsed.packageName)) {
                throw new IllegalStateException("Unexpected provider package " + parsed.packageName);
            }
            String signatures;
            try {
                PackageParser.collectCertificates(parsed, true);
                signatures = "collected=" + (parsed.mSigningDetails != null && parsed.mSigningDetails.signatures != null
                        ? parsed.mSigningDetails.signatures.length : 0) + " scheme="
                        + (parsed.mSigningDetails != null ? parsed.mSigningDetails.signatureSchemeVersion : 0);
            } catch (Throwable e) {
                signatures = "unavailable error=" + e;
            }
            HostLog.record("webview.provider " + PACKAGE + " version=" + parsed.mVersionCode + " signatures=" + signatures);
            System.err.println("ANDRODOS_WEBVIEW_PROVIDER package=" + PACKAGE + " apk=" + APK + " signatures=" + signatures);
            return new HostWebViewProvider(parsed, app, signatures);
        } catch (Throwable e) {
            HostLog.record("webview.provider unreadable " + e);
            System.err.println("ANDRODOS_WEBVIEW_PROVIDER unreadable " + e);
            return null;
        }
    }

    boolean is(String packageName) {
        return PACKAGE.equals(packageName);
    }

    ApplicationInfo applicationInfo(long flags) {
        ApplicationInfo generated = PackageParser.generateApplicationInfo(parsed, (int) flags, STATE, 0);
        if (generated == null) {
            return null;
        }
        ApplicationInfo ai = new ApplicationInfo(generated);
        ai.uid = uid;
        ai.flags |= ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_INSTALLED;
        ai.sourceDir = APK;
        ai.publicSourceDir = APK;
        ai.nativeLibraryDir = LIBRARY_DIRECTORY;
        ai.nativeLibraryRootDir = "/system/app/AndroDosWebView/lib";
        ai.primaryCpuAbi = "x86_64";
        // Its data lives in the app's own (WebView keeps web data per app).
        ai.dataDir = app.dataDir;
        ai.credentialProtectedDataDir = app.dataDir;
        ai.deviceProtectedDataDir = app.dataDir;
        if (ai.processName == null) {
            ai.processName = PACKAGE;
        }
        return ai;
    }

    PackageInfo packageInfo(long flags) {
        PackageInfo info = PackageParser.generatePackageInfo(parsed, new int[0], (int) flags, 0L, 0L,
                Collections.<String>emptySet(), STATE, 0);
        if (info == null) {
            return null;
        }
        info.applicationInfo = applicationInfo(flags);
        return info;
    }

    /** What the webviewupdate service hands out: the package with signatures and meta-data. */
    PackageInfo current() {
        return packageInfo(PackageManager.GET_META_DATA | PackageManager.GET_SIGNATURES
                | PackageManager.GET_SHARED_LIBRARY_FILES);
    }
}
