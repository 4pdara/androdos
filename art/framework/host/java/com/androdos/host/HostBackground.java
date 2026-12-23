// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityManager;
import android.app.ActivityThread;
import android.app.IApplicationThread;
import android.content.ComponentCallbacks2;
import android.content.Context;
import android.os.RemoteException;
import android.os.SystemClock;

/**
 * The app after its user closed its window and chose that it goes on
 * (art/framework/BACKGROUND-HOST.md; the engine's part is
 * engine/src/background.cpp): its windows leave the screen, its activities stop
 * as behind another app ({@link HostTask#background}), and services, alarms,
 * jobs and notifications go on. The engine decides whether it may, shows its
 * icon, and tells when the user opens or ends it.
 *
 * <p>In the background the app opens no window by itself, as since Android 10:
 * only for ten seconds after its user clicked one of its notifications.
 */
final class HostBackground {
    private static final long CLICK_MILLIS = 10_000;
    private static final long TRIM_MILLIS = 5_000;
    private static final Object LOCK = new Object();
    private static HostChannel channel;
    private static boolean asking;
    private static boolean hidden;
    private static boolean trimmed;
    private static long clicked = Long.MIN_VALUE / 2;

    private HostBackground() {}

    /** Once the app is bound: its icon and name, then what the user does with the icon. */
    static void start() {
        if (HostRemote.user() != 0 || !HostActivityLauncher.interactive() || !HostDesktop.available()) {
            return;
        }
        thread(new Runnable() {
            @Override public void run() {
                HostChannel opened = HostChannel.open("background open");
                if (opened == null) {
                    HostLog.record("background.unavailable");
                    return;
                }
                boolean named = "ok".equals(opened.exchange(identity(opened)));
                HostLog.record("background.identity " + named);
                synchronized (LOCK) {
                    channel = opened;
                }
                for (String event = opened.event(); event != null; event = opened.event()) {
                    HostLog.record("background." + event);
                    if ("open".equals(event)) {
                        bring();
                    } else if ("close".equals(event)) {
                        HostTask.closeAll();
                    }
                }
            }
        });
    }

    private static byte[] identity(HostChannel engine) {
        int size = 0;
        try {
            size = Integer.parseInt(engine.exchange(HostChannel.bytes("size")));
        } catch (NumberFormatException e) {
            HostLog.record("background.size " + e);
        }
        Context app = ActivityThread.currentApplication();
        CharSequence label = app.getApplicationInfo().loadLabel(app.getPackageManager());
        String shown = label == null ? "" : label.length() > 200 ? label.subSequence(0, 200).toString() : label.toString();
        byte[] name = HostChannel.bytes(shown);
        int[] pixels = HostWindowSession.iconPixels(null, size);
        if (pixels == null) {
            pixels = new int[size * size];  // the engine needs an icon: a plain square
            java.util.Arrays.fill(pixels, 0xFF3DDC84);
        }
        byte[] head = HostChannel.bytes("identity " + name.length + " " + size + "\n");
        byte[] all = new byte[head.length + name.length + pixels.length * 4];
        System.arraycopy(head, 0, all, 0, head.length);
        System.arraycopy(name, 0, all, head.length, name.length);
        int at = head.length + name.length;
        for (int pixel : pixels) {
            all[at++] = (byte) (pixel >> 16);
            all[at++] = (byte) (pixel >> 8);
            all[at++] = (byte) pixel;
            all[at++] = (byte) (pixel >>> 24);
        }
        return all;
    }

    /** The user closed the window. False: nothing here handles it, and the app closes. */
    static boolean closeRequested() {
        final HostChannel engine;
        synchronized (LOCK) {
            if (channel == null || HostTask.closedOrEnded()) {
                return false;
            }
            if (asking || hidden) {
                return true;
            }
            asking = true;
            engine = channel;
        }
        // Not on the window's thread: the engine asks Windows for the icon.
        thread(new Runnable() {
            @Override public void run() {
                boolean stays = "background".equals(engine.exchange(HostChannel.bytes("closing")));
                synchronized (LOCK) {
                    asking = false;
                    hidden = stays;
                    trimmed = false;
                }
                HostLog.record("background.closing stays=" + stays);
                if (!stays) {
                    HostTask.closeAll();
                    return;
                }
                HostCompositor.background(true);
                HostTask.background(true);
            }
        });
        return true;
    }

    static boolean hidden() {
        synchronized (LOCK) {
            return hidden;
        }
    }

    /** The user clicked a notification of the app: what it opens now may come to the screen. */
    static void notificationClicked() {
        synchronized (LOCK) {
            clicked = SystemClock.uptimeMillis();
        }
    }

    /**
     * Whether an activity started now is refused: the app is in the background
     * and its user did not just ask for it. If the user did, the app comes back.
     */
    static boolean refuses() {
        synchronized (LOCK) {
            if (!hidden) {
                return false;
            }
            if (SystemClock.uptimeMillis() - clicked > CLICK_MILLIS) {
                return true;
            }
        }
        bring();
        return false;
    }

    /** The app comes back to the screen, to the activities it had. */
    private static void bring() {
        HostChannel engine;
        synchronized (LOCK) {
            if (!hidden) {
                return;
            }
            hidden = false;
            engine = channel;
        }
        // First: what the activities open in onResume (the camera) is refused in the background.
        engine.exchange(HostChannel.bytes("returning"));
        HostCompositor.background(false);
        HostTask.background(false);
    }

    /** Every activity stopped ({@link HostTask}, on the main thread): the memory a hidden app gives back. */
    static void stopped() {
        synchronized (LOCK) {
            if (!hidden || trimmed) {
                return;
            }
            trimmed = true;
        }
        trim(ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN);
        HostActivityLauncher.postDelayed(new Runnable() {
            @Override public void run() {
                if (!hidden()) {
                    return;
                }
                trim(ComponentCallbacks2.TRIM_MEMORY_BACKGROUND);
                thread(new Runnable() {
                    @Override public void run() {
                        Runtime.getRuntime().gc();
                    }
                });
            }
        }, TRIM_MILLIS);
    }

    private static void trim(int level) {
        IApplicationThread app = HostActivityLauncher.applicationThread();
        try {
            app.scheduleTrimMemory(level);
        } catch (RemoteException e) {
            HostLog.record("background.trim " + e);
        }
    }

    /** The last activity ended, and the app with it: a new run of it waits instead of opening this one. */
    static void ending() {
        HostChannel engine;
        synchronized (LOCK) {
            engine = channel;
        }
        if (engine != null) {
            engine.exchange(HostChannel.bytes("ending"));
        }
    }

    /** ActivityManager's PROCESS_STATE_ of the app: on the screen, or what keeps it in the background. */
    static int processState() {
        if (!hidden()) {
            return ActivityManager.PROCESS_STATE_TOP;
        }
        int state = ActivityManager.PROCESS_STATE_LAST_ACTIVITY;
        for (ActivityManager.RunningServiceInfo service : HostServiceRecords.describe(Integer.MAX_VALUE)) {
            state = Math.min(state, service.foreground ? ActivityManager.PROCESS_STATE_FOREGROUND_SERVICE : ActivityManager.PROCESS_STATE_SERVICE);
        }
        return state;
    }

    private static void thread(Runnable task) {
        Thread thread = new Thread(task, "AndroDos background");
        thread.setDaemon(true);
        thread.start();
    }
}
