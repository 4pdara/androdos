// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;

/**
 * Back and Forward (art/framework/WINDOW-HOST.md, "Back"), made from outside by
 * scripts/apps-windows-tests.py: a line of text above a list that scrolls
 * sideways. Every Back and Forward key the window gets is counted in
 * files/apps.txt ("backs", "forwards"), and where the list is ("scrolled").
 */
final class Backs {
    private Backs() {}

    static void start(final Activity activity) {
        final int[] counts = new int[2];
        final Window window = activity.getWindow();
        final Window.Callback before = window.getCallback();
        window.setCallback((Window.Callback) Proxy.newProxyInstance(Backs.class.getClassLoader(), new Class<?>[] {Window.Callback.class},
                new InvocationHandler() {
                    @Override public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
                        if (method.getName().equals("dispatchKeyEvent")) {
                            KeyEvent event = (KeyEvent) args[0];
                            int which = event.getKeyCode() == KeyEvent.KEYCODE_BACK ? 0 : event.getKeyCode() == KeyEvent.KEYCODE_FORWARD ? 1 : -1;
                            if (which >= 0) {
                                if (event.getAction() == KeyEvent.ACTION_UP) {
                                    AppsActivity.record(activity, which == 0 ? "backs" : "forwards", String.valueOf(++counts[which]));
                                }
                                return true;
                            }
                        }
                        try {
                            return method.invoke(before, args);
                        } catch (InvocationTargetException e) {
                            throw e.getCause();
                        }
                    }
                }));
        final TextView text = new TextView(activity);
        text.setSingleLine();
        text.setText("Back חזור");
        final LinearLayout wide = new LinearLayout(activity);
        wide.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        for (int i = 0; i < 40; i++) {
            TextView item = new TextView(activity);
            item.setText("item " + i);
            item.setPadding(40, 40, 40, 40);
            wide.addView(item);
        }
        final HorizontalScrollView list = new HorizontalScrollView(activity);
        list.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        list.addView(wide);
        list.setOnScrollChangeListener(new View.OnScrollChangeListener() {
            @Override public void onScrollChange(View view, int x, int y, int oldX, int oldY) {
                AppsActivity.record(activity, "scrolled", String.valueOf(x));
            }
        });
        LinearLayout all = new LinearLayout(activity);
        all.setOrientation(LinearLayout.VERTICAL);
        all.addView(text, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        all.addView(list, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        activity.setContentView(all);
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override public void run() {  // the middle of each, for the script's pointer
                StringBuilder points = new StringBuilder();
                for (View view : new View[] {text, list}) {
                    int[] at = new int[2];
                    view.getLocationInWindow(at);
                    points.append(at[0] + view.getWidth() / 2).append(' ').append(at[1] + view.getHeight() / 2).append(' ');
                }
                AppsActivity.record(activity, "back_points", points.toString().trim());
            }
        }, 1500);
    }
}
