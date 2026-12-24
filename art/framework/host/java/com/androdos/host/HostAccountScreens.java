// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.accounts.Account;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ResolveInfo;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * Android's own account chooser ({@code AccountManager.newChooseAccountIntent}:
 * which account, or a new one), the original activities of framework.jar with
 * what framework-res's manifest says of them.
 *
 * <p>On a device they run as the system, because choosing an account is what
 * lets the app see it. An app's own process must not decide that, so they run
 * in the process that holds the accounts (art/framework/SYSTEM-APPS.md
 * "Accounts"), in a window of its own; the app gets the chosen name as its
 * result. Without any account service there is nothing to choose: the app is
 * told that the user chose none, as when they close it.
 */
final class HostAccountScreens {
    private static final String CHOOSE = "android.accounts.ChooseTypeAndAccountActivity", TYPES = "android.accounts.ChooseAccountTypeActivity";

    private HostAccountScreens() {}

    static boolean is(ComponentName component) {
        return component != null && "android".equals(component.getPackageName())
                && (CHOOSE.equals(component.getClassName()) || TYPES.equals(component.getClassName()));
    }

    static boolean is(ActivityInfo info) {
        return info != null && is(new ComponentName(info.packageName, info.name));
    }

    static ActivityInfo info(ComponentName component, ApplicationInfo platform) {
        ActivityInfo info = new ActivityInfo();
        info.packageName = component.getPackageName();
        info.name = component.getClassName();
        info.applicationInfo = platform;
        info.processName = platform.processName;
        info.enabled = true;
        info.exported = CHOOSE.equals(info.name);
        // A page, not the manifest's dialog: it has a desktop window of its own
        // and no screen of the app under it to be a dialog over.
        // Without a title bar, which would lie over the first account
        // (edge-to-edge): the page says what it is itself (titled).
        info.theme = android.R.style.Theme_DeviceDefault_Light_NoActionBar;
        info.labelRes = android.content.res.Resources.getSystem().getIdentifier("choose_account_label", "string", "android");  // not in the internal R
        info.flags = ActivityInfo.FLAG_EXCLUDE_FROM_RECENTS;
        return info;
    }

    /** The intent as the chooser gets it: with its title as the text above the accounts, unless the app gave one. */
    static Intent titled(Intent intent, ActivityInfo info) {
        String text = android.accounts.ChooseTypeAndAccountActivity.EXTRA_DESCRIPTION_TEXT_OVERRIDE;
        if (!CHOOSE.equals(info.name) || !android.text.TextUtils.isEmpty(intent.getStringExtra(text)) || info.labelRes == 0) {
            return intent;
        }
        return new Intent(intent).putExtra(text, android.content.res.Resources.getSystem().getString(info.labelRes));
    }

    /** The chooser for these accounts of one type, or a new one of it, even when there is only one. */
    static Intent choose(String type, List<Account> accounts) {
        return new Intent().setComponent(new ComponentName("android", CHOOSE))
                .putParcelableArrayListExtra(android.accounts.ChooseTypeAndAccountActivity.EXTRA_ALLOWABLE_ACCOUNTS_ARRAYLIST, new ArrayList<>(accounts))
                .putExtra(android.accounts.ChooseTypeAndAccountActivity.EXTRA_ALLOWABLE_ACCOUNT_TYPES_STRING_ARRAY, new String[] {type});
    }

    static List<ResolveInfo> resolve(ActivityInfo info) {
        ResolveInfo resolved = new ResolveInfo();
        resolved.activityInfo = info;
        resolved.resolvePackageName = info.packageName;
        return new ArrayList<>(Arrays.asList(resolved));
    }

    /** The package whose process holds the accounts asked for (of any type, when the app names none), or null. */
    static HostPackage holder(Intent intent) {
        String[] wanted = intent.getStringArrayExtra(android.accounts.ChooseTypeAndAccountActivity.EXTRA_ALLOWABLE_ACCOUNT_TYPES_STRING_ARRAY);
        for (HostAccounts.Type type : HostAccounts.types().values()) {
            if (wanted == null || Arrays.asList(wanted).contains(type.description.type)) {
                return type.owner;
            }
        }
        return null;
    }
}
