// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.ApplicationInfo;
import android.content.pm.PackageParser;
import android.content.pm.SharedLibraryInfo;
import android.content.pm.VersionedPackage;
import android.os.Build;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

/**
 * The package manager's part for the shared library org.apache.http.legacy
 * (art/framework/SPLIT-APK.md): apps for API 27 and older get it without
 * asking, others when their manifest names it. The original LoadedApk gives it
 * a class loader of its own, before the app's code.
 */
final class HostSharedLibraries {
    private static final String APACHE_HTTP = "org.apache.http.legacy";
    private static final String APACHE_HTTP_JAR = "/system/framework/org.apache.http.legacy.jar";

    private HostSharedLibraries() {}

    static void add(PackageParser.Package parsed, ApplicationInfo app) {
        boolean named = parsed.usesLibraries != null && parsed.usesLibraries.contains(APACHE_HTTP)
                || parsed.usesOptionalLibraries != null && parsed.usesOptionalLibraries.contains(APACHE_HTTP);
        if (!named && app.targetSdkVersion >= Build.VERSION_CODES.P || !new File(APACHE_HTTP_JAR).isFile()) {
            return;
        }
        List<SharedLibraryInfo> infos = new ArrayList<>();
        infos.add(new SharedLibraryInfo(APACHE_HTTP_JAR, null, null, APACHE_HTTP, SharedLibraryInfo.VERSION_UNDEFINED, SharedLibraryInfo.TYPE_BUILTIN,
                new VersionedPackage("android", 0L), null, null, false));
        app.sharedLibraryInfos = infos;
        app.sharedLibraryFiles = new String[] {APACHE_HTTP_JAR};
        // What generateApplicationInfo copies for GET_SHARED_LIBRARY_FILES.
        parsed.usesLibraryInfos = new ArrayList<>(infos);
        parsed.usesLibraryFiles = app.sharedLibraryFiles;
        HostLog.record("package.sharedLibrary " + APACHE_HTTP + (named ? " named" : " target=" + app.targetSdkVersion));
    }
}
