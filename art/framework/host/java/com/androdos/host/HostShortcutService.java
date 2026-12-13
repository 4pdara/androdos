// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.IntentSender;
import android.content.pm.IShortcutService;
import android.content.pm.ParceledListSlice;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IShortcutService} ({@code shortcut}), which
 * {@link ShortcutManager} needs (without it the manager is null and the
 * app's first call throws, as Markor's did in every run). The app's dynamic
 * shortcuts are kept as Android's ShortcutService keeps them, with its
 * default limits (15 per activity, 10 updates per interval of a day, icons
 * up to 48 dp) and its checks (mandatory fields, the per-activity limit,
 * immutable manifest shortcuts), while the app's process runs. AndroDos has
 * no launcher yet: no shortcut is shown, pinning is not supported (the
 * answer ShortcutService gives when the default launcher does not support
 * it), and no share targets exist.
 */
final class HostShortcutService extends IShortcutService.Default {
    static final String DESCRIPTOR = "android.content.pm.IShortcutService";
    static final String SERVICE = "shortcut";
    // ShortcutService's defaults (DEFAULT_MAX_SHORTCUTS_PER_ACTIVITY, DEFAULT_MAX_UPDATES_PER_INTERVAL,
    // DEFAULT_RESET_INTERVAL_SEC, DEFAULT_MAX_ICON_DIMENSION_DP).
    static final int MAX_SHORTCUTS_PER_ACTIVITY = 15;
    static final int MAX_UPDATES_PER_INTERVAL = 10;
    static final long RESET_INTERVAL_MS = 24L * 60 * 60 * 1000;
    static final int MAX_ICON_DIMENSION_DP = 48;
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private final ComponentName mainActivity;
    private final Map<String, ShortcutInfo> dynamic = new LinkedHashMap<>();

    HostShortcutService(String packageName, ComponentName mainActivity) {
        this.packageName = packageName;
        this.mainActivity = mainActivity;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private void verifyCaller(String callingPackage) {
        if (!packageName.equals(callingPackage)) {
            throw new SecurityException("Calling package name mismatch: " + callingPackage);
        }
    }

    @SuppressWarnings("unchecked")
    private static List<ShortcutInfo> list(ParceledListSlice slice) {
        return slice == null ? new ArrayList<ShortcutInfo>() : (List<ShortcutInfo>) slice.getList();
    }

    /** As ShortcutService: id and short label required; the per-activity limit. */
    private void verifyAndAdd(List<ShortcutInfo> shortcuts, boolean replace) {
        for (ShortcutInfo s : shortcuts) {
            // ShortcutService.fillInDefaultActivity: a shortcut without an
            // activity belongs to the app's main (launcher) activity.
            if (s.getActivity() == null) {
                s.setActivity(mainActivity);
            }
            s.enforceMandatoryFields(false);
        }
        Map<String, ShortcutInfo> next = new LinkedHashMap<>(replace ? new LinkedHashMap<String, ShortcutInfo>() : dynamic);
        for (ShortcutInfo s : shortcuts) {
            ShortcutInfo copy = s.clone(0);
            copy.addFlags(ShortcutInfo.FLAG_DYNAMIC);
            next.put(s.getId(), copy);
        }
        Map<Object, Integer> perActivity = new LinkedHashMap<>();
        for (ShortcutInfo s : next.values()) {
            Object key = s.getActivity() == null ? "" : s.getActivity();
            int n = perActivity.containsKey(key) ? perActivity.get(key) + 1 : 1;
            if (n > MAX_SHORTCUTS_PER_ACTIVITY) {
                throw new IllegalArgumentException("Max number of dynamic shortcuts exceeded");
            }
            perActivity.put(key, n);
        }
        dynamic.clear();
        dynamic.putAll(next);
    }

    @Override
    public synchronized boolean setDynamicShortcuts(String callingPackage, ParceledListSlice shortcuts, int userId) {
        verifyCaller(callingPackage);
        List<ShortcutInfo> l = list(shortcuts);
        HostLog.record("shortcut.setDynamicShortcuts " + l.size());
        verifyAndAdd(l, true);
        return true;
    }

    @Override
    public synchronized boolean addDynamicShortcuts(String callingPackage, ParceledListSlice shortcuts, int userId) {
        verifyCaller(callingPackage);
        List<ShortcutInfo> l = list(shortcuts);
        HostLog.record("shortcut.addDynamicShortcuts " + l.size());
        verifyAndAdd(l, false);
        return true;
    }

    @Override
    public synchronized void pushDynamicShortcut(String callingPackage, ShortcutInfo shortcut, int userId) {
        verifyCaller(callingPackage);
        HostLog.record("shortcut.pushDynamicShortcut");
        List<ShortcutInfo> l = new ArrayList<>();
        l.add(shortcut);
        // pushDynamicShortcut drops the lowest-ranked shortcut instead of throwing.
        if (shortcut.getActivity() == null) {
            shortcut.setActivity(mainActivity);
        }
        shortcut.enforceMandatoryFields(false);
        if (!dynamic.containsKey(shortcut.getId()) && dynamic.size() >= MAX_SHORTCUTS_PER_ACTIVITY) {
            Iterator<String> it = dynamic.keySet().iterator();
            it.next();
            it.remove();
        }
        verifyAndAdd(l, false);
    }

    @Override
    public synchronized boolean updateShortcuts(String callingPackage, ParceledListSlice shortcuts, int userId) {
        verifyCaller(callingPackage);
        List<ShortcutInfo> l = list(shortcuts);
        HostLog.record("shortcut.updateShortcuts " + l.size());
        for (ShortcutInfo s : l) {
            ShortcutInfo existing = dynamic.get(s.getId());
            if (existing != null) {
                existing.copyNonNullFieldsFrom(s);
            }
        }
        return true;
    }

    @Override
    public synchronized void removeDynamicShortcuts(String callingPackage, List<String> ids, int userId) {
        verifyCaller(callingPackage);
        HostLog.record("shortcut.removeDynamicShortcuts " + (ids == null ? 0 : ids.size()));
        if (ids != null) {
            for (String id : ids) {
                dynamic.remove(id);
            }
        }
    }

    @Override
    public synchronized void removeLongLivedShortcuts(String callingPackage, List<String> ids, int userId) {
        removeDynamicShortcuts(callingPackage, ids, userId);
    }

    @Override
    public synchronized void removeAllDynamicShortcuts(String callingPackage, int userId) {
        verifyCaller(callingPackage);
        HostLog.record("shortcut.removeAllDynamicShortcuts");
        dynamic.clear();
    }

    @Override
    public synchronized void disableShortcuts(String callingPackage, List<String> ids, CharSequence message, int messageResId, int userId) {
        removeDynamicShortcuts(callingPackage, ids, userId);
    }

    @Override
    public void enableShortcuts(String callingPackage, List<String> ids, int userId) {
        verifyCaller(callingPackage);
    }

    @Override
    public synchronized ParceledListSlice getShortcuts(String callingPackage, int matchFlags, int userId) {
        verifyCaller(callingPackage);
        List<ShortcutInfo> out = new ArrayList<>();
        if ((matchFlags & ShortcutManager.FLAG_MATCH_DYNAMIC) != 0) {
            for (ShortcutInfo s : dynamic.values()) {
                ShortcutInfo copy = s.clone(0);
                copy.setReturnedByServer();
                out.add(copy);
            }
        }
        HostLog.record("shortcut.getShortcuts " + matchFlags + " " + out.size());
        return new ParceledListSlice<>(out);
    }

    @Override
    public boolean requestPinShortcut(String callingPackage, ShortcutInfo shortcut, IntentSender resultIntent, int userId) {
        verifyCaller(callingPackage);
        HostLog.record("shortcut.requestPinShortcut unsupported");
        return false;
    }

    @Override
    public Intent createShortcutResultIntent(String callingPackage, ShortcutInfo shortcut, int userId) {
        verifyCaller(callingPackage);
        return null;
    }

    @Override
    public boolean isRequestPinItemSupported(int callingUserId, int requestType) {
        return false;
    }

    @Override
    public int getMaxShortcutCountPerActivity(String callingPackage, int userId) {
        verifyCaller(callingPackage);
        return MAX_SHORTCUTS_PER_ACTIVITY;
    }

    @Override
    public int getRemainingCallCount(String callingPackage, int userId) {
        verifyCaller(callingPackage);
        return MAX_UPDATES_PER_INTERVAL;
    }

    @Override
    public long getRateLimitResetTime(String callingPackage, int userId) {
        verifyCaller(callingPackage);
        return System.currentTimeMillis() + RESET_INTERVAL_MS;
    }

    @Override
    public int getIconMaxDimensions(String callingPackage, int userId) {
        verifyCaller(callingPackage);
        float density = android.content.res.Resources.getSystem().getDisplayMetrics().density;
        return Math.round(MAX_ICON_DIMENSION_DP * (density > 0 ? density : 1f));
    }

    @Override
    public void reportShortcutUsed(String callingPackage, String shortcutId, int userId) {
        verifyCaller(callingPackage);
    }

    @Override
    public void onApplicationActive(String packageName, int userId) {}

    @Override
    public ParceledListSlice getShareTargets(String callingPackage, IntentFilter filter, int userId) {
        return new ParceledListSlice<>(new ArrayList<ShortcutInfo>());
    }

    @Override
    public boolean hasShareTargets(String callingPackage, String packageToCheck, int userId) {
        return false;
    }
}
