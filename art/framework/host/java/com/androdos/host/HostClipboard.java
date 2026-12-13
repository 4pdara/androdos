// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.IClipboard;
import android.content.IOnPrimaryClipChangedListener;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteCallbackList;
import android.os.RemoteException;

/**
 * Host side of {@code IClipboard} ({@code clipboard}), which
 * {@link android.content.ClipboardManager} needs (without it the manager is
 * null). The primary clip of the app's own user, as ClipboardService keeps
 * it: set, read, cleared, its description and source, and the change
 * listeners called on every change. The app is the focused app of its
 * window, so it may read the clip (Android 10's rule). The clip stays in the
 * app's process: no exchange with the Windows clipboard yet.
 */
final class HostClipboard extends IClipboard.Default {
    static final String DESCRIPTOR = "android.content.IClipboard";
    static final String SERVICE = "clipboard";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private final RemoteCallbackList<IOnPrimaryClipChangedListener> listeners = new RemoteCallbackList<>();
    private ClipData primary;
    private String source;

    HostClipboard(String packageName) {
        this.packageName = packageName;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private void set(ClipData clip, String callingPackage) {
        if (clip != null && clip.getItemCount() <= 0) {
            throw new IllegalArgumentException("No items");
        }
        synchronized (this) {
            primary = clip;
            source = clip == null ? null : callingPackage;
        }
        HostLog.record("clipboard.set " + (clip == null ? "clear" : clip.getItemCount()));
        int n = listeners.beginBroadcast();
        try {
            for (int i = 0; i < n; i++) {
                try {
                    listeners.getBroadcastItem(i).dispatchPrimaryClipChanged();
                } catch (RemoteException e) {
                    // The listener's process is gone.
                }
            }
        } finally {
            listeners.finishBroadcast();
        }
    }

    @Override
    public void setPrimaryClip(ClipData clip, String callingPackage, String attributionTag, int userId, int deviceId) {
        set(clip, callingPackage);
    }

    @Override
    public void setPrimaryClipAsPackage(ClipData clip, String callingPackage, String attributionTag, int userId, int deviceId, String sourcePackage) {
        set(clip, sourcePackage);
    }

    @Override
    public void clearPrimaryClip(String callingPackage, String attributionTag, int userId, int deviceId) {
        set(null, callingPackage);
    }

    @Override
    public synchronized ClipData getPrimaryClip(String callingPackage, String attributionTag, int userId, int deviceId) {
        return primary == null ? null : new ClipData(primary);
    }

    @Override
    public synchronized ClipDescription getPrimaryClipDescription(String callingPackage, String attributionTag, int userId, int deviceId) {
        return primary == null ? null : new ClipDescription(primary.getDescription());
    }

    @Override
    public synchronized boolean hasPrimaryClip(String callingPackage, String attributionTag, int userId, int deviceId) {
        return primary != null;
    }

    @Override
    public synchronized boolean hasClipboardText(String callingPackage, String attributionTag, int userId, int deviceId) {
        if (primary == null || primary.getItemCount() == 0) {
            return false;
        }
        CharSequence text = primary.getItemAt(0).getText();
        return text != null && text.length() > 0;
    }

    @Override
    public synchronized String getPrimaryClipSource(String callingPackage, String attributionTag, int userId, int deviceId) {
        return source;
    }

    @Override
    public void addPrimaryClipChangedListener(IOnPrimaryClipChangedListener listener, String callingPackage, String attributionTag, int userId, int deviceId) {
        listeners.register(listener);
    }

    @Override
    public void removePrimaryClipChangedListener(IOnPrimaryClipChangedListener listener, String callingPackage, String attributionTag, int userId, int deviceId) {
        listeners.unregister(listener);
    }

    @Override
    public boolean areClipboardAccessNotificationsEnabledForUser(int userId) {
        return false;
    }
}
