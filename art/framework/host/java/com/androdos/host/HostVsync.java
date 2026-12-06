// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Handler;
import android.os.Looper;
import android.view.DisplayEventReceiver;

import java.lang.ref.WeakReference;
import java.lang.reflect.Method;
import java.util.Collections;
import java.util.IdentityHashMap;
import java.util.Map;
import java.util.Set;
import java.util.WeakHashMap;

/**
 * The AndroDos display's vsync source (A2 frame clock; art/framework/WINDOW-HOST.md).
 * The engine's DisplayEventReceiver.nativeScheduleVsync calls {@link #schedule}
 * on the receiver's Looper thread, as Choreographer always does. One request
 * yields one delivery at the next 60 Hz tick of System.nanoTime, as an
 * asynchronous message (like SurfaceFlinger's vsync, it passes the traversal
 * sync barrier), to the original DisplayEventReceiver.dispatchVsync with the
 * frame timeline filled in.
 */
public final class HostVsync {
    static final long FRAME_NANOS = 16_666_667L;
    private static final Set<WeakReference<?>> PENDING =
            Collections.newSetFromMap(new IdentityHashMap<WeakReference<?>, Boolean>());
    private static final Map<Looper, Handler> HANDLERS = new WeakHashMap<>();
    private static Method dispatch;
    private static long frames;

    private HostVsync() {}

    public static void schedule(final WeakReference<?> receiver, final WeakReference<?> data) {
        final Looper looper = Looper.myLooper();
        if (looper == null) {
            throw new IllegalStateException("vsync requested off a Looper thread");
        }
        synchronized (PENDING) {
            if (!PENDING.add(receiver)) {
                return;
            }
        }
        Handler handler;
        synchronized (HANDLERS) {
            handler = HANDLERS.get(looper);
            if (handler == null) {
                handler = Handler.createAsync(looper);
                HANDLERS.put(looper, handler);
            }
        }
        final long now = System.nanoTime();
        final long vsync = (now / FRAME_NANOS + 1) * FRAME_NANOS;
        handler.postDelayed(new Runnable() {
            @Override public void run() {
                deliver(receiver, data, vsync);
            }
        }, Math.max(0, (vsync - now + 999_999) / 1_000_000));
    }

    private static void deliver(WeakReference<?> receiver, WeakReference<?> data, long vsync) {
        synchronized (PENDING) {
            PENDING.remove(receiver);
        }
        Object target = receiver.get();
        if (target == null) {
            return;
        }
        long frame;
        synchronized (PENDING) {
            frame = ++frames;
        }
        Object eventData = data.get();
        if (eventData instanceof DisplayEventReceiver.VsyncEventData) {
            DisplayEventReceiver.VsyncEventData vsyncData = (DisplayEventReceiver.VsyncEventData) eventData;
            vsyncData.frameInterval = FRAME_NANOS;
            vsyncData.preferredFrameTimelineIndex = 0;
            vsyncData.frameTimelinesLength = 1;
            vsyncData.frameTimelines[0].vsyncId = frame;
            vsyncData.frameTimelines[0].deadline = vsync + FRAME_NANOS;
            vsyncData.frameTimelines[0].expectedPresentationTime = vsync + 2 * FRAME_NANOS;
        }
        try {
            dispatchMethod().invoke(target, vsync, 0L, (int) frame);
        } catch (ReflectiveOperationException e) {
            throw new IllegalStateException("Cannot deliver vsync", e);
        }
    }

    private static synchronized Method dispatchMethod() throws NoSuchMethodException {
        if (dispatch == null) {
            Method method = DisplayEventReceiver.class.getDeclaredMethod("dispatchVsync", long.class, long.class, int.class);
            method.setAccessible(true);
            dispatch = method;
        }
        return dispatch;
    }
}
