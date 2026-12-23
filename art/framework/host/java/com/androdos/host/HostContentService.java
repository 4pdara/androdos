// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.ContentResolver;
import android.content.IContentService;
import android.database.IContentObserver;
import android.net.Uri;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IContentService} ({@code content}): content observers.
 * Observers register for a URI (optionally its descendants); a change notified
 * for a URI reaches every matching observer, as ContentService does: the
 * observer's own URI, an observer of an ancestor that asked for descendants,
 * and observers of descendants unless the change says to skip them. The
 * notifying observer gets the change only when it asked for its own changes.
 * Sync status and other calls keep the AIDL default results.
 */
final class HostContentService extends IContentService.Default {
    static final String DESCRIPTOR = "android.content.IContentService";
    private final Binder binder = new Binder(DESCRIPTOR);
    private final List<Registration> observers = new ArrayList<>();

    private static final class Registration {
        final String uri;
        final boolean descendants;
        final IContentObserver observer;
        final int userId;
        Registration(String uri, boolean descendants, IContentObserver observer, int userId) {
            this.uri = uri;
            this.descendants = descendants;
            this.observer = observer;
            this.userId = userId;
        }
    }

    HostContentService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static String key(Uri uri) {
        String text = uri.toString();
        return text.endsWith("/") ? text.substring(0, text.length() - 1) : text;
    }

    private static boolean within(String child, String parent) {
        return child.equals(parent) || child.startsWith(parent + "/");
    }

    @Override
    public void registerContentObserver(Uri uri, boolean notifyForDescendants, IContentObserver observer,
            int userHandle, int targetSdkVersion) {
        if (uri == null || observer == null) {
            throw new IllegalArgumentException("You must pass a valid uri and observer");
        }
        synchronized (observers) {
            observers.add(new Registration(key(uri), notifyForDescendants, observer, userHandle));
        }
        HostLog.record("content.registerContentObserver " + uri.getAuthority());
    }

    @Override
    public void unregisterContentObserver(IContentObserver observer) {
        if (observer == null) {
            throw new IllegalArgumentException("You must pass a valid observer");
        }
        synchronized (observers) {
            for (int i = observers.size() - 1; i >= 0; i--) {
                if (observers.get(i).observer.asBinder() == observer.asBinder()) {
                    observers.remove(i);
                }
            }
        }
    }

    @Override
    public void notifyChange(Uri[] uris, IContentObserver observer, boolean observerWantsSelfNotifications,
            int flags, int userHandle, int targetSdkVersion, String callingPackage) {
        if (uris == null) {
            return;
        }
        List<Registration> matched = new ArrayList<>();
        synchronized (observers) {
            for (Registration r : observers) {
                boolean self = observer != null && r.observer.asBinder() == observer.asBinder();
                if (self && !observerWantsSelfNotifications) {
                    continue;
                }
                for (Uri uri : uris) {
                    String changed = key(uri);
                    boolean match = r.uri.equals(changed)
                            || (r.descendants && within(changed, r.uri))
                            || ((flags & ContentResolver.NOTIFY_SKIP_NOTIFY_FOR_DESCENDANTS) == 0 && within(r.uri, changed));
                    if (match) {
                        matched.add(r);
                        break;
                    }
                }
            }
        }
        for (Registration r : matched) {
            boolean self = observer != null && r.observer.asBinder() == observer.asBinder();
            try {
                r.observer.onChangeEtc(self, uris, flags, r.userId);
            } catch (RemoteException e) {
                synchronized (observers) {
                    observers.remove(r);
                }
            }
        }
    }

    // No sync adapter runs here: lists are empty, never null.

    @Override
    public android.content.SyncAdapterType[] getSyncAdapterTypes() {
        return new android.content.SyncAdapterType[0];
    }

    @Override
    public android.content.SyncAdapterType[] getSyncAdapterTypesAsUser(int userId) {
        return getSyncAdapterTypes();
    }

    @Override
    public java.util.List<android.content.SyncInfo> getCurrentSyncs() {
        return new java.util.ArrayList<>();
    }

    @Override
    public java.util.List<android.content.SyncInfo> getCurrentSyncsAsUser(int userId) {
        return getCurrentSyncs();
    }

    @Override
    public java.util.List<android.content.PeriodicSync> getPeriodicSyncs(android.accounts.Account account, String authority, android.content.ComponentName name) {
        return new java.util.ArrayList<>();
    }
}
