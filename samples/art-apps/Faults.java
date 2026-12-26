// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.app.Application;
import android.graphics.Color;
import android.os.Bundle;
import android.view.Gravity;
import android.widget.TextView;

/**
 * An exception nobody catches on the main thread: while the user looks at the
 * app, or in onDestroy after they closed its window (a clock's bottom sheet
 * did that). Only the first is a crash to the user.
 */
final class Faults {
    private Faults() {}

    static void start(final Activity activity, boolean closing) {
        TextView view = new TextView(activity);
        view.setText("Faults");
        view.setTextColor(Color.WHITE);
        view.setGravity(Gravity.CENTER);
        view.setBackgroundColor(Color.rgb(0x5a, 0x2c, 0x2c));
        activity.setContentView(view);
        if (closing) {
            activity.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
                @Override public void onActivityDestroyed(Activity which) {
                    throw new IllegalStateException("thrown while closing");
                }
                @Override public void onActivityCreated(Activity which, Bundle state) {}
                @Override public void onActivityStarted(Activity which) {}
                @Override public void onActivityResumed(Activity which) {}
                @Override public void onActivityPaused(Activity which) {}
                @Override public void onActivityStopped(Activity which) {}
                @Override public void onActivitySaveInstanceState(Activity which, Bundle state) {}
            });
        } else {
            view.postDelayed(new Runnable() {
                @Override public void run() {
                    throw new IllegalStateException("thrown while open");
                }
            }, 4000);
        }
        AppsActivity.record(activity, "faults", "ready");
    }
}
