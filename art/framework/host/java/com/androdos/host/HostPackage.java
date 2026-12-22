// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ComponentInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageParser;
import android.content.pm.ProviderInfo;
import android.content.pm.ServiceInfo;
import android.content.pm.pkg.FrameworkPackageUserState;

import java.util.Arrays;
import java.util.Set;

/**
 * A package other than the process's own that PackageManager reports: a
 * system app ({@link HostSystemApps.SystemApp}) or, in a system app's process,
 * an app of the device ({@link HostClients.Client}).
 */
abstract class HostPackage {
    static final FrameworkPackageUserState STATE = FrameworkPackageUserState.DEFAULT;
    final PackageParser.Package parsed;
    final String packageName;
    final int uid;
    final String dataDir;

    HostPackage(PackageParser.Package parsed, int uid, String dataDir) {
        this.parsed = parsed;
        this.packageName = parsed.packageName;
        this.uid = uid;
        this.dataDir = dataDir;
    }

    /** A copy with the installer's placement (PackageManagerService's scan sets these on the package). */
    abstract ApplicationInfo place(ApplicationInfo generated);

    /** The permissions it holds. */
    abstract Set<String> grants();

    /** The system user whose process runs it (1 and up), or 0: this process, or an app. */
    int remoteUser() {
        return 0;
    }

    /** Whether its components run in another process. */
    boolean remote() {
        return remoteUser() != 0;
    }

    /** Whether a component may be found when only enabled ones are asked for. */
    boolean enabled(ComponentInfo info) {
        return true;
    }

    /** What PackageInfo says beyond the manifest. */
    void present(PackageInfo info, long flags) {}

    <T extends ComponentInfo> T place(T info) {
        if (info != null) {
            info.applicationInfo = place(info.applicationInfo);
            if (info.processName == null) {
                info.processName = info.applicationInfo.processName;
            }
        }
        return info;
    }

    ApplicationInfo applicationInfo(long flags) {
        return place(PackageParser.generateApplicationInfo(parsed, (int) flags, STATE, 0));
    }

    ActivityInfo activityInfo(PackageParser.Activity a, long flags) {
        ActivityInfo generated = PackageParser.generateActivityInfo(a, (int) flags, STATE, 0);
        return generated == null ? null : place(new ActivityInfo(generated));
    }

    ServiceInfo serviceInfo(PackageParser.Service s, long flags) {
        ServiceInfo generated = PackageParser.generateServiceInfo(s, (int) flags, STATE, 0);
        return generated == null ? null : place(new ServiceInfo(generated));
    }

    ProviderInfo providerInfo(PackageParser.Provider p, long flags) {
        ProviderInfo generated = PackageParser.generateProviderInfo(p, (int) flags, STATE, 0);
        return generated == null ? null : place(new ProviderInfo(generated));
    }

    PackageInfo packageInfo(long flags) {
        PackageInfo info = PackageParser.generatePackageInfo(parsed, new int[0], (int) (flags | HostPackageManager.MATCH_BOTH),
                0L, 0L, grants(), STATE, 0);
        if (info == null) {
            return null;
        }
        info.applicationInfo = place(info.applicationInfo);
        present(info, flags);
        for (ComponentInfo[] group : new ComponentInfo[][] {info.activities, info.receivers, info.services, info.providers}) {
            if (group != null) {
                for (ComponentInfo c : group) {
                    c.applicationInfo = info.applicationInfo;
                    if (c.processName == null) {
                        c.processName = info.applicationInfo.processName;
                    }
                }
            }
        }
        return info;
    }

    PackageParser.Provider provider(String authority) {
        for (PackageParser.Provider p : parsed.providers) {
            if (p.info.authority != null && Arrays.asList(p.info.authority.split(";")).contains(authority)) {
                return p;
            }
        }
        return null;
    }
}
