// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.graphics.PixelFormat;
import android.graphics.drawable.GradientDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.TextView;

/**
 * Toasts (SystemUI's ToastUI role): a short text near the bottom of the
 * window of the activity in front, over whatever it shows, gone after two or
 * three and a half seconds. It takes neither focus nor touches. One at a
 * time: a new one replaces the one shown. With no activity in front there is
 * no window to show it in, and it is dropped.
 */
final class HostToast {
    private static TextView shown;
    private static WindowManager windows;
    private static Object token;
    private static int turn;

    private HostToast() {}

    static void show(CharSequence text) {
        show(null, text, 2000, null, null);
    }

    /** {@code hidden} runs when the toast is gone (or was never shown); {@code visible} when it shows. */
    static void show(final Object owner, final CharSequence text, final long milliseconds, final Runnable visible, final Runnable hidden) {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                hide();
                if (!present(owner, text)) {
                    if (hidden != null) {
                        hidden.run();
                    }
                    return;
                }
                if (visible != null) {
                    visible.run();
                }
                final int mine = ++turn;
                shown.postDelayed(new Runnable() {
                    @Override public void run() {
                        if (mine == turn) {
                            hide();
                        }
                        if (hidden != null) {
                            hidden.run();
                        }
                    }
                }, milliseconds);
            }
        });
    }

    static void cancel(final Object owner) {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                if (owner != null && owner == token) {
                    hide();
                }
            }
        });
    }

    private static boolean present(Object owner, CharSequence text) {
        Activity activity = HostTask.front();
        if (activity == null || text == null || activity.isFinishing() || activity.getWindow().getDecorView().getWindowToken() == null) {
            HostLog.record("toast.dropped");
            return false;
        }
        TextView view = new TextView(activity);
        int dp = Math.max(1, Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 1, activity.getResources().getDisplayMetrics())));
        view.setText(text);
        view.setMaxLines(4);
        view.setTextColor(0xffffffff);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        view.setPadding(20 * dp, 12 * dp, 20 * dp, 12 * dp);
        view.setMaxWidth(320 * dp);
        view.setTextDirection(View.TEXT_DIRECTION_FIRST_STRONG);
        GradientDrawable background = new GradientDrawable();
        background.setColor(0xe6303030);
        background.setCornerRadius(24 * dp);
        view.setBackground(background);
        WindowManager.LayoutParams p = new WindowManager.LayoutParams(WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT, WindowManager.LayoutParams.TYPE_APPLICATION,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE
                        | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL, PixelFormat.TRANSLUCENT);
        p.gravity = Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL;
        p.y = 48 * dp;
        p.setTitle("Toast");
        try {
            activity.getWindowManager().addView(view, p);
        } catch (RuntimeException e) {
            HostLog.record("toast.failed " + e);
            return false;
        }
        shown = view;
        windows = activity.getWindowManager();
        token = owner;
        HostLog.record("toast.shown");
        return true;
    }

    private static void hide() {
        if (shown == null) {
            return;
        }
        try {
            windows.removeViewImmediate(shown);
        } catch (RuntimeException e) {  // its activity went first and took the window along
            HostLog.record("toast.gone");
        }
        shown = null;
        windows = null;
        token = null;
    }
}
