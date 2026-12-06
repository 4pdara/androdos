// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.graphics.Rect;
import android.os.Binder;
import android.os.IBinder;
import android.view.IWindow;
import android.view.IWindowSession;
import android.view.InputChannel;
import android.view.InsetsSourceControl;
import android.view.InsetsState;
import android.view.WindowManager;
import android.view.WindowManagerGlobal;

import java.util.HashMap;
import java.util.Map;

/**
 * A window session (A1 step 5, A2 part 1; art/framework/WINDOW-HOST.md).
 * Adding a window opens an input channel pair: the session keeps the server
 * end (A2 sends Windows input through it) and gives the app the client end.
 * The window has no frames yet: relayout and drawing are A2. Other calls keep
 * the AIDL default results and are visible in HostLog when recorded.
 */
final class HostWindowSession extends IWindowSession.Default {
    static final String DESCRIPTOR = "android.view.IWindowSession";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Map<IBinder, InputChannel> inputChannels = new HashMap<>();

    HostWindowSession() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int addToDisplayAsUser(IWindow window, WindowManager.LayoutParams attrs, int viewVisibility,
            int displayId, int userId, int requestedVisibleTypes, InputChannel outInputChannel,
            InsetsState outInsetsState, InsetsSourceControl.Array outActiveControls, Rect outAttachedFrame,
            float[] outSizeCompatScale) {
        HostLog.record("session.addToDisplayAsUser " + (attrs == null ? null : attrs.getTitle()) + " display=" + displayId);
        if (displayId != android.view.Display.DEFAULT_DISPLAY) {
            return WindowManagerGlobal.ADD_INVALID_DISPLAY;
        }
        IBinder key = window.asBinder();
        synchronized (inputChannels) {
            if (inputChannels.containsKey(key)) {
                return WindowManagerGlobal.ADD_DUPLICATE_ADD;
            }
            if (outInputChannel != null) {
                InputChannel[] pair = InputChannel.openInputChannelPair(String.valueOf(attrs.getTitle()));
                pair[1].copyTo(outInputChannel);
                pair[1].dispose();
                inputChannels.put(key, pair[0]);
            } else {
                inputChannels.put(key, null);
            }
        }
        if (outAttachedFrame != null) {
            outAttachedFrame.setEmpty();
        }
        if (outSizeCompatScale != null && outSizeCompatScale.length > 0) {
            outSizeCompatScale[0] = 1f;
        }
        return WindowManagerGlobal.ADD_OKAY;
    }

    @Override
    public void remove(IBinder clientToken) {
        HostLog.record("session.remove");
        InputChannel server;
        synchronized (inputChannels) {
            server = inputChannels.remove(clientToken);
        }
        if (server != null) {
            server.dispose();
        }
    }
}
