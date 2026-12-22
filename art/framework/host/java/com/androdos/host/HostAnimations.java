// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.graphics.drawable.AnimatedImageDrawable;
import android.os.Handler;
import android.os.Looper;

import java.lang.ref.WeakReference;
import java.lang.reflect.Method;

/**
 * The end of an animated image (GIF, WebP): drawing finds it, on the thread
 * that draws, and the app's Animatable2 callbacks run on the main thread
 * (AnimatedImageDrawable.cpp posts to the native Looper on a device).
 */
public final class HostAnimations {
    private static Method ended;

    private HostAnimations() {}

    /** Called by the engine; the reference is AnimatedImageDrawable's own. */
    public static void post(final WeakReference<?> drawable) {
        new Handler(Looper.getMainLooper()).post(new Runnable() {
            @Override
            public void run() {
                try {
                    if (ended == null) {
                        ended = AnimatedImageDrawable.class.getDeclaredMethod("callOnAnimationEnd", WeakReference.class);
                        ended.setAccessible(true);
                    }
                    ended.invoke(null, drawable);
                } catch (ReflectiveOperationException e) {
                    Throwable cause = e.getCause();
                    if (cause instanceof RuntimeException) {
                        throw (RuntimeException) cause;  // the app's callback failed
                    }
                    throw new IllegalStateException("AnimatedImageDrawable.callOnAnimationEnd", e);
                }
            }
        });
    }
}
