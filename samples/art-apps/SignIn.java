// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;

import java.util.Iterator;

/**
 * A sign-in that goes through the user's browser and comes back by the app's
 * own kind of address (art/framework/BACKGROUND-HOST.md, "A link that comes
 * back"), made as the AppAuth library makes it: it looks for a browser that
 * takes every web address; a screen of the app waits while the browser is in
 * front; the address comes to a second screen, which hands it to the first. A
 * waiting screen that resumes without an address takes that for "the user
 * cancelled". scripts/apps-windows-tests.py is the browser: with "browser" in
 * files/background. In files/apps.txt: link_browser, link_state.
 */
final class SignIn {
    private SignIn() {}

    static void start(final Activity activity) {
        AppsActivity.record(activity, "link_browser", browser(activity));
        // After the test saw the first screen.
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override public void run() {
                activity.startActivity(new Intent(activity, Waits.class));
            }
        }, 5000);
    }

    /** What AppAuth's BrowserSelector asks of a browser, and that a link sent to it by name has a screen. */
    private static String browser(Activity activity) {
        PackageManager packages = activity.getPackageManager();
        Intent web = new Intent(Intent.ACTION_VIEW, Uri.parse("http://www.example.com")).addCategory(Intent.CATEGORY_BROWSABLE);
        for (ResolveInfo info : packages.queryIntentActivities(web, PackageManager.MATCH_ALL | PackageManager.GET_RESOLVED_FILTER)) {
            IntentFilter filter = info.filter;
            if (filter == null || !filter.hasAction(Intent.ACTION_VIEW) || !filter.hasCategory(Intent.CATEGORY_BROWSABLE)
                    || filter.schemesIterator() == null || filter.authoritiesIterator() != null) {
                continue;
            }
            boolean http = false;
            boolean https = false;
            for (Iterator<String> schemes = filter.schemesIterator(); schemes.hasNext(); ) {
                String scheme = schemes.next();
                http |= "http".equals(scheme);
                https |= "https".equals(scheme);
            }
            if (http && https) {
                Intent open = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.example.com/sign-in")).setPackage(info.activityInfo.packageName);
                return open.resolveActivity(packages) != null ? "ok" : "the browser that was found takes no link";
            }
        }
        return "no browser";
    }

    /** AppAuth's AuthorizationManagementActivity. */
    public static final class Waits extends Activity {
        private boolean asked;

        @Override protected void onNewIntent(Intent intent) {
            super.onNewIntent(intent);
            setIntent(intent);
        }

        @Override protected void onResume() {
            super.onResume();
            if (!asked) {
                asked = true;
                AppsActivity.record(this, "link_state", "waiting");
                return;
            }
            Uri address = getIntent().getData();
            AppsActivity.record(this, "link_state", address == null ? "cancelled" : "got " + address.getQueryParameter("code"));
            setIntent(new Intent());
        }
    }

    /** AppAuth's RedirectUriReceiverActivity. */
    public static final class Back extends Activity {
        @Override protected void onCreate(Bundle state) {
            super.onCreate(state);
            startActivity(new Intent(this, Waits.class).setData(getIntent().getData()).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP));
            finish();
        }
    }
}
