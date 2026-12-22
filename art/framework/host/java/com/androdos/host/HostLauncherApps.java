// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ILauncherApps;
import android.content.pm.IOnAppsChangedListener;
import android.content.pm.IPackageInstallerCallback;
import android.content.pm.IncrementalStatesInfo;
import android.content.pm.LauncherActivityInfoInternal;
import android.content.pm.LauncherApps;
import android.content.pm.ParceledListSlice;
import android.content.pm.ResolveInfo;
import android.content.pm.ShortcutQueryWrapper;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.UserHandle;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code ILauncherApps} ({@code launcherapps}), which
 * {@link LauncherApps} needs (without it every call reaches a null service:
 * KISS and Olauncher failed at start, matrix run 49181225572). On AndroDos one
 * app is installed for user 0, the app itself, so the answers are
 * LauncherAppsService's for that set: the launcher activities of a package
 * are the app's own MAIN/LAUNCHER activities (none for another package), its
 * application info is the app's, nothing is ever added or removed (listeners
 * are kept and never called), there are no installer sessions, and the app is
 * not the default launcher (no shortcut host permission, no shortcuts).
 */
final class HostLauncherApps extends ILauncherApps.Default {
    static final String DESCRIPTOR = "android.content.pm.ILauncherApps";
    static final String SERVICE = "launcherapps";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private final List<IBinder> listeners = new ArrayList<>();

    HostLauncherApps(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private boolean own(String name, UserHandle user) {
        return packageName.equals(name) && (user == null || user.getIdentifier() == UserHandle.USER_SYSTEM);
    }

    private List<LauncherActivityInfoInternal> launcherActivities(String name, UserHandle user) {
        List<LauncherActivityInfoInternal> result = new ArrayList<>();
        if (name != null && !own(name, user)) {
            return result;
        }
        if (user != null && user.getIdentifier() != UserHandle.USER_SYSTEM) {
            return result;
        }
        Intent main = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setPackage(packageName);
        ParceledListSlice<ResolveInfo> found = HostActivityLauncher.packages().queryIntentActivities(main, null, 0, 0);
        for (ResolveInfo resolved : found.getList()) {
            if (resolved.activityInfo != null && packageName.equals(resolved.activityInfo.packageName)) {
                result.add(new LauncherActivityInfoInternal(resolved.activityInfo, new IncrementalStatesInfo(false, 1f, 0),
                        UserHandle.of(UserHandle.USER_SYSTEM), false));
            }
        }
        return result;
    }

    @Override
    public void addOnAppsChangedListener(String callingPackage, IOnAppsChangedListener listener) {
        synchronized (listeners) {
            if (listener != null && !listeners.contains(listener.asBinder())) {
                listeners.add(listener.asBinder());
            }
        }
        HostLog.record("launcherapps.addOnAppsChangedListener");
    }

    @Override
    public void removeOnAppsChangedListener(IOnAppsChangedListener listener) {
        synchronized (listeners) {
            if (listener != null) {
                listeners.remove(listener.asBinder());
            }
        }
    }

    @Override
    public ParceledListSlice getLauncherActivities(String callingPackage, String name, UserHandle user) {
        List<LauncherActivityInfoInternal> found = launcherActivities(name, user);
        HostLog.record("launcherapps.getLauncherActivities " + name + " -> " + found.size());
        return new ParceledListSlice<>(found);
    }

    @Override
    public LauncherActivityInfoInternal resolveLauncherActivityInternal(String callingPackage, ComponentName component, UserHandle user) {
        if (component == null) {
            return null;
        }
        for (LauncherActivityInfoInternal info : launcherActivities(component.getPackageName(), user)) {
            if (info.getComponentName().equals(component)) {
                return info;
            }
        }
        return null;
    }

    @Override
    public boolean isPackageEnabled(String callingPackage, String name, UserHandle user) {
        return own(name, user);
    }

    @Override
    public boolean isActivityEnabled(String callingPackage, ComponentName component, UserHandle user) {
        if (component == null || !own(component.getPackageName(), user)) {
            return false;
        }
        ActivityInfo info = HostActivityLauncher.packages().getActivityInfo(component, 0, 0);
        return info != null;  // a disabled one is not found
    }

    @Override
    public ApplicationInfo getApplicationInfo(String callingPackage, String name, int flags, UserHandle user) {
        return own(name, user) ? HostActivityLauncher.packages().getApplicationInfo(name, flags, 0) : null;
    }

    @Override
    public Bundle getSuspendedPackageLauncherExtras(String name, UserHandle user) {
        return null;
    }

    @Override
    public boolean shouldHideFromSuggestions(String name, UserHandle user) {
        return false;
    }

    @Override
    public boolean hasShortcutHostPermission(String callingPackage) {
        return false;
    }

    @Override
    public ParceledListSlice getShortcuts(String callingPackage, ShortcutQueryWrapper query, UserHandle user) {
        return new ParceledListSlice<>(Collections.emptyList());
    }

    @Override
    public ParceledListSlice getShortcutConfigActivities(String callingPackage, String name, UserHandle user) {
        return new ParceledListSlice<>(Collections.emptyList());
    }

    @Override
    public void registerPackageInstallerCallback(String callingPackage, IPackageInstallerCallback callback) {}

    @Override
    public ParceledListSlice getAllSessions(String callingPackage) {
        return new ParceledListSlice<>(Collections.emptyList());
    }

    @Override
    public Map<String, LauncherActivityInfoInternal> getActivityOverrides(String callingPackage, int userId) {
        return Collections.emptyMap();
    }

    @Override
    public List<String> getPreInstalledSystemPackages(UserHandle user) {
        return Collections.emptyList();
    }

    @Override
    public List<UserHandle> getUserProfiles() {
        return Collections.singletonList(UserHandle.of(UserHandle.USER_SYSTEM));
    }
}
