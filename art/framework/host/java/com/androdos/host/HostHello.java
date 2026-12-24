// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.SystemClock;

import java.util.HashMap;
import java.util.Map;

/**
 * Windows Hello as the engine tells of it (engine/src/hello.cpp, art/framework/HELLO-HOST.md): whether the PC has it, and
 * asking its user to show that it is them. The answer never says who, nor whether it was a face, a finger or the PIN.
 */
final class HostHello {
    private static final long FRESH_MILLIS = 3000;

    interface Answer {
        /** verified, canceled, locked, none, unset, blocked, busy. */
        void answered(String result);
    }

    private static final Object LOCK = new Object();
    private static final Map<Long, Answer> ASKED = new HashMap<>();
    private static HostChannel channel;
    private static boolean opened;
    private static boolean over;
    private static String state;
    private static long stateAt;

    private HostHello() {}

    private static HostChannel channel() {
        synchronized (LOCK) {
            if (!opened) {
                opened = true;
                channel = HostChannel.open("hello open");
                if (channel != null) {
                    listen(channel);
                }
            }
            return over ? null : channel;
        }
    }

    private static void listen(final HostChannel engine) {
        Thread events = new Thread(new Runnable() {
            @Override public void run() {
                for (String event = engine.event(); event != null; event = engine.event()) {
                    int space = event.indexOf(' ');
                    if (space > 0) {
                        answer(Long.parseLong(event.substring(0, space)), event.substring(space + 1));
                    }
                }
                Map<Long, Answer> left;
                synchronized (LOCK) {
                    over = true;
                    left = new HashMap<>(ASKED);
                }
                for (Long number : left.keySet()) {
                    answer(number, "canceled");
                }
            }
        }, "androdos-hello");
        events.setDaemon(true);
        events.start();
    }

    private static void answer(long number, String result) {
        Answer waiting;
        synchronized (LOCK) {
            waiting = ASKED.remove(number);
        }
        if (waiting != null) {
            waiting.answered(result);
        }
    }

    /** ready, none, unset, blocked, busy. */
    static String state() {
        synchronized (LOCK) {
            long now = SystemClock.elapsedRealtime();
            if (state == null || now - stateAt >= FRESH_MILLIS) {
                HostChannel engine = channel();
                String told = engine == null ? "none" : engine.exchange(HostChannel.bytes("state"));
                state = "failed".equals(told) ? "none" : told;
                stateAt = now;
            }
            return state;
        }
    }

    /** One answer comes, on any thread. {@code title} is the app's: the engine shows it under the app's own name. */
    static void ask(long number, String title, Answer answer) {
        synchronized (LOCK) {
            ASKED.put(number, answer);
        }
        HostChannel engine = channel();
        HostDesktop.allowForeground();  // Windows' box would open behind the app's window
        String told = engine == null ? "none" : engine.exchange(HostChannel.bytes("verify " + number + " " + title));
        if (!"asking".equals(told)) {
            answer(number, "failed".equals(told) ? "none" : told);
        }
    }

    /** The question closes; its answer is "canceled" if the user gave none yet. */
    static void cancel(long number) {
        synchronized (LOCK) {
            if (!ASKED.containsKey(number)) {
                return;
            }
        }
        HostChannel engine = channel();
        if (engine != null) {
            engine.exchange(HostChannel.bytes("cancel " + number));
        }
    }
}
