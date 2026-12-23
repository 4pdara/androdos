// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.Application;
import android.content.ComponentCallbacks2;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.widget.TextView;

/**
 * Minimising (art/framework/WINDOW-HOST.md, "Minimising"), driven from outside
 * by scripts/apps-windows-tests.py. "life" is what its activities were told so
 * far, "drawn" how often the first one drew again after it was resumed. Keys: M
 * moves the task to the back, N does and opens a see-through screen from there
 * two seconds later, L opens it in two seconds, O now. Back is counted
 * ("backs"), and onTrimMemory's levels are in "trims".
 */
public final class Away {
    private static final StringBuilder life = new StringBuilder();
    private static boolean started;
    private static boolean draws;
    private static int drawn;
    private static int backs;
    private static String trims = "";

    private Away() {}

    private static void told(Activity activity, String what) {
        life.append(life.length() > 0 ? "," : "").append(activity instanceof Over ? "over" : "first").append(' ').append(what);
        AppsActivity.record(activity, "life", life.toString());
    }

    /** Activity.onUserLeaveHint, and nothing in the other runs. */
    static void leaves(Activity activity) {
        if (started) {
            told(activity, "leave");
        }
    }

    static void start(final Activity activity) {
        started = true;
        final Handler main = new Handler(Looper.getMainLooper());
        activity.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override public void onActivityCreated(Activity a, Bundle state) { told(a, "create"); }
            @Override public void onActivityStarted(Activity a) { told(a, "start"); }
            @Override public void onActivityResumed(Activity a) {
                told(a, "resume");
                draws |= a == activity;
            }
            @Override public void onActivityPaused(Activity a) { told(a, "pause"); }
            @Override public void onActivityStopped(final Activity a) {
                told(a, "stop");
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        ActivityManager.RunningAppProcessInfo own = new ActivityManager.RunningAppProcessInfo();
                        ActivityManager.getMyMemoryState(own);
                        AppsActivity.record(activity, "importance", String.valueOf(own.importance));
                    }
                }, 300);
            }
            @Override public void onActivitySaveInstanceState(Activity a, Bundle state) {}
            @Override public void onActivityDestroyed(Activity a) { told(a, "destroy"); }
        });
        activity.getApplication().registerComponentCallbacks(new ComponentCallbacks2() {
            @Override public void onTrimMemory(int level) {
                trims += (trims.isEmpty() ? "" : ",") + level;
                AppsActivity.record(activity, "trims", trims);
            }
            @Override public void onConfigurationChanged(Configuration now) {}
            @Override public void onLowMemory() {}
        });
        TextView view = new TextView(activity) {
            @Override protected void onDraw(Canvas canvas) {
                super.onDraw(canvas);
                if (draws) {
                    draws = false;
                    AppsActivity.record(activity, "drawn", String.valueOf(++drawn));
                }
            }
        };
        view.setText("Away");
        view.setTextColor(Color.WHITE);
        view.setBackgroundColor(Color.rgb(0x24, 0x4c, 0x8f));
        view.setFocusableInTouchMode(true);
        view.setOnKeyListener(new View.OnKeyListener() {
            @Override public boolean onKey(View v, int code, KeyEvent event) {
                if (event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() > 0) {
                    return code == KeyEvent.KEYCODE_BACK;
                }
                if (code == KeyEvent.KEYCODE_BACK) {
                    AppsActivity.record(activity, "backs", String.valueOf(++backs));
                    return true;
                }
                if (code == KeyEvent.KEYCODE_M || code == KeyEvent.KEYCODE_N) {
                    AppsActivity.record(activity, "moved", String.valueOf(activity.moveTaskToBack(true)));
                }
                if (code == KeyEvent.KEYCODE_N || code == KeyEvent.KEYCODE_L || code == KeyEvent.KEYCODE_O) {
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            activity.startActivity(new Intent(activity, Over.class));
                        }
                    }, code == KeyEvent.KEYCODE_O ? 0 : 2000);
                }
                AppsActivity.record(activity, "key", String.valueOf(code));
                return false;
            }
        });
        activity.setContentView(view);
        view.requestFocus();
    }

    /** A see-through screen: the first one is visible under it. */
    public static class Over extends Activity {
        @Override
        protected void onCreate(Bundle state) {
            super.onCreate(state);
            TextView view = new TextView(this);
            view.setText("Over");
            view.setTextColor(Color.WHITE);
            setContentView(view);
        }

        @Override
        protected void onUserLeaveHint() {
            leaves(this);
        }
    }
}
