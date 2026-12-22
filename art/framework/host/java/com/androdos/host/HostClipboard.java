// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.IClipboard;
import android.content.IOnPrimaryClipChangedListener;
import android.os.Binder;
import android.os.IBinder;
import android.os.PersistableBundle;
import android.os.RemoteCallbackList;
import android.os.RemoteException;

/**
 * Host side of {@code IClipboard} ({@code clipboard}), which
 * {@link android.content.ClipboardManager} needs (without it the manager is
 * null). The primary clip of the app's own user, as ClipboardService keeps
 * it: set, read, cleared, its description and source, and the change
 * listeners called on every change of it.
 *
 * <p>Plain text is exchanged with Windows' clipboard by the engine
 * (engine/src/clipboard.cpp; art/framework/ACTIVITY-HOST.md, "The
 * clipboard"): what the app copies goes there, and when the app reads the clip
 * and something newer was copied in Windows, it gets that text, while its
 * window is in front (Android 10's rule). Windows' text is not kept here and
 * the listeners do not hear of it. Texts are never logged.
 */
final class HostClipboard extends IClipboard.Default {
    static final String DESCRIPTOR = "android.content.IClipboard";
    static final String SERVICE = "clipboard";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final String packageName;
    private final RemoteCallbackList<IOnPrimaryClipChangedListener> listeners = new RemoteCallbackList<>();
    private final HostChannel windows;  // null without the engine's desktop
    private ClipData primary;
    private String source;

    HostClipboard(String packageName) {
        this.packageName = packageName;
        windows = HostChannel.open("clipboard open");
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
        String answer = "alone";
        synchronized (this) {
            primary = clip;
            source = clip == null ? null : callingPackage;
            if (windows != null) {
                answer = clip == null ? windows.exchange(HostChannel.bytes("clear")) : give(clip);
            }
        }
        HostLog.record("clipboard.set " + (clip == null ? "clear" : clip.getItemCount()) + " " + answer);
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

    /** The texts of the clip for Windows, one a line as a text field pastes them. */
    private String give(ClipData clip) {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < clip.getItemCount(); i++) {
            CharSequence item = clip.getItemAt(i).getText();
            if (item != null && item.length() > 0) {
                text.append(text.length() == 0 ? "" : "\n").append(item);
            }
        }
        if (text.length() == 0) {  // a picture, a file or an intent: the app's own
            return windows.exchange(HostChannel.bytes("keep"));
        }
        PersistableBundle extras = clip.getDescription().getExtras();
        boolean sensitive = extras != null && extras.getBoolean(ClipDescription.EXTRA_IS_SENSITIVE);
        return windows.exchange(HostChannel.bytes("set " + (sensitive ? 1 : 0) + "\n"), HostChannel.bytes(text.toString()));
    }

    /**
     * The clip as it is now: the app's own ({@code primary}, as well while
     * Windows' may not be read), Windows' text, or null. {@code contents}:
     * with its text, else with an empty one.
     */
    private ClipData current(boolean contents) {
        String answer = windows == null ? "same" : windows.exchange(HostChannel.bytes(contents ? "get" : "has"));
        if (!answer.startsWith("text ")) {
            return "none".equals(answer) || "large".equals(answer) ? null : primary;
        }
        ClipData clip = ClipData.newPlainText(null, contents ? answer.substring(answer.indexOf('\n') + 1) : "");
        if (answer.startsWith("1", 5)) {
            PersistableBundle extras = new PersistableBundle();
            extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
            clip.getDescription().setExtras(extras);
        }
        return clip;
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
        ClipData clip = current(true);
        return clip == null ? null : new ClipData(clip);
    }

    @Override
    public synchronized ClipDescription getPrimaryClipDescription(String callingPackage, String attributionTag, int userId, int deviceId) {
        ClipData clip = current(false);
        if (clip == null) {
            return null;
        }
        ClipDescription description = new ClipDescription(clip.getDescription());
        PersistableBundle extras = clip.getDescription().getExtras();
        if (extras != null) {  // the copy leaves them out; a Parcel would not
            description.setExtras(new PersistableBundle(extras));
        }
        return description;
    }

    @Override
    public synchronized boolean hasPrimaryClip(String callingPackage, String attributionTag, int userId, int deviceId) {
        return current(false) != null;
    }

    @Override
    public synchronized boolean hasClipboardText(String callingPackage, String attributionTag, int userId, int deviceId) {
        ClipData clip = current(false);
        if (clip == null || clip.getItemCount() == 0) {
            return false;
        }
        if (clip != primary) {
            return true;  // Windows'
        }
        CharSequence text = clip.getItemAt(0).getText();
        return text != null && text.length() > 0;
    }

    @Override
    public synchronized String getPrimaryClipSource(String callingPackage, String attributionTag, int userId, int deviceId) {
        return current(false) == primary ? source : null;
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
