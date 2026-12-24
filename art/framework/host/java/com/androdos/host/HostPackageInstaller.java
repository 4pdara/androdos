// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.parsing.ApkLiteParseUtils;
import android.content.pm.parsing.PackageLite;
import android.content.pm.parsing.result.ParseResult;
import android.content.pm.parsing.result.ParseTypeImpl;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * The package installer's part of a launch (art/framework/SPLIT-APK.md): the
 * app's APKs as the engine placed them in {@code /data/app/<id>/}, read by the
 * original parsers.
 *
 * <p>One APK ({@code base.apk} alone) is parsed as before, by the original
 * {@code PackageParser.parsePackage} of the file. A split APK set (the
 * directory holds more APKs than {@code base.apk}, or no {@code base.apk})
 * is validated as PackageManager validates an install session before the
 * app runs, every check by original code:
 * <ul>
 * <li>{@code ApkLiteParseUtils.parseClusterPackageLite}: one package name and
 *     one versionCode in every APK, each split name once, a base APK;</li>
 * <li>the split types the base requires ({@code android:requiredSplitTypes},
 *     {@code android:isSplitRequired}) present among the splits'
 *     {@code android:splitTypes}: PackageInstallerSession's condition
 *     ({@code INSTALL_FAILED_MISSING_SPLIT}, "Missing split for"), the one
 *     check that lives in system_server, written here from it;</li>
 * <li>{@code PackageParser.parsePackage} of the directory: the base and every
 *     split's manifest, and for apps that load splits in isolation the split
 *     dependency tree (each configuration split's {@code configForSplit} names
 *     a feature split of the set);</li>
 * <li>{@code PackageParser.collectCertificates(pkg, false)}: every APK's
 *     signature verified, and every split signed exactly as the base
 *     ({@code INSTALL_PARSE_FAILED_INCONSISTENT_CERTIFICATES}).</li>
 * </ul>
 * A refusal prints one {@code ANDRODOS_PACKAGE_INSTALL_REFUSED} line with
 * PackageManager's status name and message (guest paths only) and ends the
 * launch. An accepted set is recorded on the parsed package as
 * PackageManagerService's scan records it: {@code splitSourceDirs} and
 * {@code splitPublicSourceDirs} (the split APKs' guest paths, in the parser's
 * split order), so every {@code ApplicationInfo} generated from it carries
 * them, and the original {@code LoadedApk} adds the splits' code to the class
 * loader and their resources to the {@code ResourcesManager}.
 */
final class HostPackageInstaller {
    /** The parsed package and every APK of it, base first. */
    static final class Installed {
        final PackageParser.Package parsed;
        final String baseCodePath;
        final List<String> codePaths;
        final boolean split;

        Installed(PackageParser.Package parsed, String baseCodePath, List<String> codePaths, boolean split) {
            this.parsed = parsed;
            this.baseCodePath = baseCodePath;
            this.codePaths = codePaths;
            this.split = split;
        }
    }

    private HostPackageInstaller() {}

    /**
     * The APKs of a split install next to {@code apk}, or null for one APK: the
     * product run places the app at /data/app/&lt;id&gt;/base.apk, and splits
     * beside it.
     */
    private static File[] splitSet(File apk) {
        File directory = apk.getParentFile();
        if (directory == null || !"base.apk".equals(apk.getName()) || !directory.getPath().startsWith("/data/app/")) {
            return null;
        }
        File[] files = directory.listFiles();
        if (files == null) {
            return null;
        }
        List<File> apks = new ArrayList<>();
        for (File f : files) {
            if (ApkLiteParseUtils.isApkFile(f)) {
                apks.add(f);
            }
        }
        if (apks.size() == 1 && apk.isFile() && apks.get(0).getName().equals(apk.getName())) {
            return null;
        }
        return apks.toArray(new File[0]);
    }

    private static PackageParser.PackageParserException refuse(int error, String message, String system) {
        String status = PackageManager.installStatusToString(error);
        System.err.println(system == null ? "ANDRODOS_PACKAGE_INSTALL_REFUSED error=" + status + " message=" + message
                : "ANDRODOS_SYSTEM_PACKAGE_REFUSED directory=" + system + " error=" + status + " message=" + message);
        System.err.flush();
        HostLog.record("installer.refused " + status);
        return new PackageParser.PackageParserException(error, (system == null ? "Split APK install refused: " : "System package refused: ") + message);
    }

    static Installed install(String apkPath) throws PackageParser.PackageParserException {
        File apk = new File(apkPath);
        File[] set = splitSet(apk);
        if (set == null) {
            PackageParser.Package parsed = new PackageParser().parsePackage(apk, 0);
            List<String> paths = new ArrayList<>();
            paths.add(apkPath);
            return new Installed(parsed, apkPath, paths, false);
        }
        Installed installed = installDirectory(apk.getParentFile(), 0, null);
        PackageParser.Package parsed = installed.parsed;
        System.err.println("ANDRODOS_PACKAGE_INSTALLED package=" + parsed.packageName + " versionCode=" + parsed.getLongVersionCode()
                + " base=" + parsed.baseCodePath + " splits=" + String.join(",", parsed.splitNames == null ? new String[0] : parsed.splitNames)
                + " certificates=" + (parsed.mSigningDetails == null || parsed.mSigningDetails.signatures == null
                        ? 0 : parsed.mSigningDetails.signatures.length));
        System.err.flush();
        HostLog.record("installer.splits " + (installed.codePaths.size() - 1));
        return new Installed(parsed, installed.baseCodePath, installed.codePaths, true);
    }

    /**
     * A system package (art/framework/SYSTEM-APPS.md): its directory in
     * /system/priv-app or /system/app (one APK, or a base with its splits),
     * installed by the same checks as a split set, parsed as PackageManager
     * scans the system partition (PARSE_IS_SYSTEM_DIR), every APK's signature
     * verified. A refusal prints ANDRODOS_SYSTEM_PACKAGE_REFUSED.
     */
    static Installed installSystem(File directory) throws PackageParser.PackageParserException {
        return installDirectory(directory, PackageParser.PARSE_IS_SYSTEM_DIR, directory.getPath());
    }

    /** The checks of a set in one directory; {@code system} names a system package's directory, null for the app. */
    private static Installed installDirectory(File directory, int parseFlags, String system)
            throws PackageParser.PackageParserException {
        // 1. The lightweight parse of every APK (package, versionCode, split names, base).
        ParseResult<PackageLite> result = ApkLiteParseUtils.parseClusterPackageLite(
                ParseTypeImpl.forParsingWithoutPlatformCompat(), directory, 0);
        if (result.isError()) {
            throw refuse(result.getErrorCode(), result.getErrorMessage(), system);
        }
        PackageLite lite = result.getResult();
        // 2. PackageInstallerSession.validateApkInstallLocked (full install):
        //    the base needs its splits and the split types it requires.
        Set<String> required = new HashSet<>();
        Set<String> staged = new HashSet<>();
        if (lite.getBaseRequiredSplitTypes() != null) {
            required.addAll(lite.getBaseRequiredSplitTypes());
        }
        String[] names = lite.getSplitNames();
        int splits = names == null ? 0 : names.length;
        for (int i = 0; i < splits; i++) {
            if (lite.getRequiredSplitTypes() != null && lite.getRequiredSplitTypes()[i] != null) {
                required.addAll(lite.getRequiredSplitTypes()[i]);
            }
            if (lite.getSplitTypes() != null && lite.getSplitTypes()[i] != null) {
                staged.addAll(lite.getSplitTypes()[i]);
            }
        }
        if (lite.isSplitRequired() && (splits == 0 || !staged.containsAll(required))) {
            throw refuse(PackageManager.INSTALL_FAILED_MISSING_SPLIT, "Missing split for " + lite.getPackageName(), system);
        }
        // 3. The full parse of the set, and 4. its signatures.
        PackageParser.Package parsed;
        try {
            parsed = new PackageParser().parsePackage(directory, parseFlags);
            // A system package's file is what the engine compared with its pinned digest when it copied it to /system, which
            // nobody here can write: its certificates are read and its contents not hashed again at each start, as
            // PackageManagerService does for the verified system partition.
            PackageParser.collectCertificates(parsed, system != null);
        } catch (PackageParser.PackageParserException e) {
            // "Failed reading classes.dex in ...": the cause says that its digest is wrong.
            String cause = e.getCause() == null ? null : e.getCause().getMessage();
            throw refuse(e.error, e.getMessage() + (cause == null ? "" : ": " + cause.replace('\n', ' ')), system);
        }
        String[] splitPaths = parsed.splitCodePaths == null ? new String[0] : parsed.splitCodePaths.clone();
        parsed.setApplicationInfoSplitCodePaths(splitPaths);
        parsed.setApplicationInfoSplitResourcePaths(splitPaths.clone());
        List<String> paths = new ArrayList<>();
        paths.add(parsed.baseCodePath);
        paths.addAll(Arrays.asList(splitPaths));
        return new Installed(parsed, parsed.baseCodePath, paths, splits > 0);
    }
}
