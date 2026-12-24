// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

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
 * as behind another app ({@link HostTask#hide}), and services, alarms,
 * jobs and notifications go on. The engine decides whether it may, shows its
 * icon, and tells when the user opens or ends it. Whether the app is hidden,
 * {@link HostTask} knows, as whether it is minimised.
 */
final class HostBackground {
    private static final long TRIM_MILLIS = 5_000;
    /** How long a woken app stays with nothing to do, and how often that is looked at. */
    private static final long QUIET_MILLIS = 60_000, LOOK_MILLIS = 5_000;
    private static final Object LOCK = new Object();
    private static HostChannel channel;
    private static boolean asking;
    private static boolean returning;
    private static int toldHidden;  // the leaving (HostTask) whose TRIM_MEMORY_UI_HIDDEN was sent; main thread
    private static int gaveBack;    // and whose memory was given back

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
                    HostLog.record("background." + (event.startsWith("link ") ? "link" : event));  // the address stays out of the log
                    if ("open".equals(event)) {
                        bring();
                    } else if ("close".equals(event)) {
                        HostTask.closeAll();
                    } else if (event.startsWith("link ")) {
                        link(event.substring(5));
                    }
                }
            }
        });
    }

    /**
     * An address of the app's own kind that the user's browser gave back
     * (a sign-in that ended, art/framework/BACKGROUND-HOST.md "A link that
     * comes back"): the screen that takes it starts, and then the app comes
     * forward.
     */
    private static void link(final String address) {
        HostTask.asked();
        HostActivityLauncher.post(new Runnable() {  // where the task takes its steps: nothing resumes before the new screen is known
            @Override public void run() {
                final boolean started = HostTask.link(android.net.Uri.parse(address));
                System.err.println("ANDRODOS_LINK started=" + started);
                thread(new Runnable() {
                    @Override public void run() {
                        HostChannel engine;
                        synchronized (LOCK) {
                            engine = channel;
                        }
                        engine.exchange(HostChannel.bytes("linked"));  // also without a screen for it: the user is sent to the app
                    }
                });
            }
        });
    }

    private static volatile long received = SystemClock.uptimeMillis();

    /** Something was sent to the app from another process: a woken one has work. */
    static void received() {
        received = SystemClock.uptimeMillis();
    }

    /**
     * The app runs without a window because a message was pushed to it. It
     * stays while the user can answer a notification of it (a click needs the
     * app), a job runs or a service is in the foreground, and ends after a
     * minute with none of them, unless its user chose that its X keeps it
     * running, or opened it meanwhile.
     */
    static void woken() {
        thread(new Runnable() {
            @Override public void run() {
                long busy = SystemClock.uptimeMillis();
                while (true) {
                    SystemClock.sleep(LOOK_MILLIS);
                    if (!HostTask.hidden() || HostTask.closedOrEnded()) {
                        return;
                    }
                    long now = SystemClock.uptimeMillis();
                    if (!HostNotifications.active().isEmpty() || HostJobScheduler.working() || HostServiceRecords.inForeground()) {
                        busy = now;
                    }
                    if (now - Math.max(busy, received) >= QUIET_MILLIS) {
                        break;
                    }
                }
                HostChannel engine;
                synchronized (LOCK) {
                    engine = channel;
                }
                boolean stays = engine != null && "background".equals(engine.exchange(HostChannel.bytes("closing")));
                HostLog.record("background.woken stays=" + stays);
                System.err.println("ANDRODOS_WOKEN stays=" + stays);
                if (!stays) {
                    HostTask.closeAll();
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
            if (asking || HostTask.hidden()) {
                return true;
            }
            asking = true;
            engine = channel;
        }
        // Not on the window's thread: the engine asks Windows for the icon.
        thread(new Runnable() {
            @Override public void run() {
                boolean stays = "background".equals(engine.exchange(HostChannel.bytes("closing")));
                HostLog.record("background.closing stays=" + stays);
                if (stays) {
                    HostCompositor.background(true);
                    HostTask.hide();
                } else {
                    HostTask.closeAll();
                }
                synchronized (LOCK) {
                    asking = false;
                }
            }
        });
        return true;
    }

    /** The hidden app comes back to the screen, to the activities it had: its user asked for it. */
    static void bring() {
        HostTask.asked();
        HostChannel engine;
        synchronized (LOCK) {
            if (returning || !HostTask.hidden()) {
                return;
            }
            returning = true;
            engine = channel;
        }
        // First: what the activities open in onResume (the camera) is refused in the background.
        engine.exchange(HostChannel.bytes("returning"));
        HostCompositor.background(false);
        HostTask.show();
        synchronized (LOCK) {
            returning = false;
        }
    }

    /**
     * Every activity stopped with the task ({@link HostTask}, on the main
     * thread), minimised or hidden: its screen is gone, which every phone
     * tells once. A hidden app gives back more: nobody has it in the taskbar.
     */
    static void stopped(final int leaving, boolean hidden) {
        if (toldHidden != leaving) {
            toldHidden = leaving;
            trim(ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN);
        }
        if (!hidden || gaveBack == leaving) {
            return;
        }
        gaveBack = leaving;
        HostActivityLauncher.postDelayed(new Runnable() {
            @Override public void run() {
                if (!HostTask.hiddenSince(leaving)) {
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

    private static void thread(Runnable task) {
        Thread thread = new Thread(task, "AndroDos background");
        thread.setDaemon(true);
        thread.start();
    }
}
