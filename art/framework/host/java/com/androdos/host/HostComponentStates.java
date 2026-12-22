// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.ComponentInfo;
import android.content.pm.PackageManager;
import android.content.pm.overlay.OverlayPaths;
import android.content.pm.pkg.FrameworkPackageUserState;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;

/**
 * The app's components it enabled or disabled itself
 * ({@code PackageManager.setComponentEnabledSetting}: WorkManager's receivers,
 * an app's alternative launcher icons), as the package manager keeps them for
 * the user: they outlive the process, in {@code /data/system}. Everything
 * else is the default user state of an installed, enabled package.
 */
final class HostComponentStates implements FrameworkPackageUserState {
    private static final File FILE = new File("/data/system/androdos-components");
    private final Map<String, Integer> states = new TreeMap<>();
    private final boolean kept;

    /** {@code kept}: read and write the file (a run with the guest's /data). */
    HostComponentStates(boolean kept) {
        this.kept = kept;
        if (!kept || !FILE.isFile()) {
            return;
        }
        try {
            for (String line : new String(Files.readAllBytes(FILE.toPath()), StandardCharsets.UTF_8).split("\n")) {
                int space = line.indexOf(' ');
                if (space > 0) {
                    states.put(line.substring(space + 1), Integer.parseInt(line.substring(0, space)));
                }
            }
        } catch (IOException | RuntimeException e) {
            HostLog.record("components.read " + e);
        }
    }

    synchronized int get(String className) {
        Integer state = states.get(className);
        return state == null ? PackageManager.COMPONENT_ENABLED_STATE_DEFAULT : state;
    }

    synchronized void set(String className, int state) {
        if (state == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT) {
            states.remove(className);
        } else {
            states.put(className, state);
        }
        if (!kept) {
            return;
        }
        StringBuilder text = new StringBuilder();
        for (Map.Entry<String, Integer> e : states.entrySet()) {
            text.append(e.getValue()).append(' ').append(e.getKey()).append('\n');
        }
        File next = new File(FILE.getPath() + ".new");
        FILE.getParentFile().mkdirs();
        try (FileOutputStream out = new FileOutputStream(next)) {
            out.write(text.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            HostLog.record("components.write " + e);
            return;
        }
        if (!next.renameTo(FILE)) {
            HostLog.record("components.write rename failed");
        }
    }

    /** Whether the component is enabled: the app's own setting, else its manifest's. */
    boolean enabled(ComponentInfo info) {
        switch (get(info.name)) {
            case PackageManager.COMPONENT_ENABLED_STATE_DEFAULT: return info.enabled;
            case PackageManager.COMPONENT_ENABLED_STATE_ENABLED: return true;
            default: return false;
        }
    }

    private synchronized Set<String> names(boolean enabled) {
        Set<String> result = new HashSet<>();
        for (Map.Entry<String, Integer> e : states.entrySet()) {
            if ((e.getValue() == PackageManager.COMPONENT_ENABLED_STATE_ENABLED) == enabled) {
                result.add(e.getKey());
            }
        }
        return result;
    }

    @Override public boolean isComponentEnabled(String name) {
        return get(name) == PackageManager.COMPONENT_ENABLED_STATE_ENABLED;
    }
    @Override public boolean isComponentDisabled(String name) {
        int state = get(name);
        return state != PackageManager.COMPONENT_ENABLED_STATE_DEFAULT
                && state != PackageManager.COMPONENT_ENABLED_STATE_ENABLED;
    }
    @Override public Set<String> getEnabledComponents() { return names(true); }
    @Override public Set<String> getDisabledComponents() { return names(false); }
    @Override public OverlayPaths getAllOverlayPaths() { return DEFAULT.getAllOverlayPaths(); }
    @Override public long getCeDataInode() { return DEFAULT.getCeDataInode(); }
    @Override public int getDistractionFlags() { return DEFAULT.getDistractionFlags(); }
    @Override public int getEnabledState() { return DEFAULT.getEnabledState(); }
    @Override public String getHarmfulAppWarning() { return DEFAULT.getHarmfulAppWarning(); }
    @Override public int getInstallReason() { return DEFAULT.getInstallReason(); }
    @Override public String getLastDisableAppCaller() { return DEFAULT.getLastDisableAppCaller(); }
    @Override public OverlayPaths getOverlayPaths() { return DEFAULT.getOverlayPaths(); }
    @Override public Map<String, OverlayPaths> getSharedLibraryOverlayPaths() { return Collections.emptyMap(); }
    @Override public int getUninstallReason() { return DEFAULT.getUninstallReason(); }
    @Override public boolean isHidden() { return false; }
    @Override public boolean isInstalled() { return true; }
    @Override public boolean isInstantApp() { return false; }
    @Override public boolean isNotLaunched() { return false; }
    @Override public boolean isStopped() { return false; }
    @Override public boolean isSuspended() { return false; }
    @Override public boolean isVirtualPreload() { return false; }
    @Override public String getSplashScreenTheme() { return null; }
}
