// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.Manifest;
import android.app.ActivityThread;
import android.content.ContentResolver;
import android.content.Intent;
import android.content.IntentSender;
import android.content.pm.IPackageInstaller;
import android.content.pm.IPackageInstallerCallback;
import android.content.pm.IPackageInstallerSession;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.content.pm.ParceledListSlice;
import android.net.Uri;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;

import java.io.FileDescriptor;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Host side of {@code IPackageInstaller} (PackageManager.getPackageInstaller):
 * an app that installs others, such as a store, hands their files to the
 * engine (engine/src/install.cpp, art/framework/INSTALL-HOST.md), and AndroDos
 * asks its user on its own installation screen, as for any file. As on
 * Android, the app first hears that its user has to act, and shows them that
 * question by the intent it gets. Where nothing can install (an engine without
 * AndroDos), a new session is refused as on a device whose user may not
 * install apps.
 */
final class HostInstallSessions extends IPackageInstaller.Default {
    static final String DESCRIPTOR = "android.content.pm.IPackageInstaller";
    private static final String CONFIRM = "android.content.pm.action.CONFIRM_INSTALL";
    private static final String TYPE = "application/vnd.android.package-archive";
    private final Binder binder = new Binder(DESCRIPTOR);

    private static final Object LOCK = new Object();
    private static final Map<Integer, Session> SESSIONS = new LinkedHashMap<>();
    private static final List<IPackageInstallerCallback> CALLBACKS = new ArrayList<>();
    private static HostChannel channel;
    private static boolean opened;

    HostInstallSessions() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    // ---- What the app may ask.

    /** Whether the app may ask to install others: it says so in its manifest, or is from before Android 8. */
    static boolean allowed() {
        return direct() || ActivityThread.currentApplication().getApplicationInfo().targetSdkVersion < Build.VERSION_CODES.O
                || HostPermissions.requestsInstalls();
    }

    /**
     * A store that belongs to the system, in its own process, such as Google Play: Android installs for it without a question of the
     * system's, and it shows its user no intent. Here AndroDos asks all the same, as soon as the session is committed.
     */
    private static boolean direct() {
        return HostSystemApps.own() != null && HostSystemApps.holds(android.os.Process.myUid(), Manifest.permission.INSTALL_PACKAGES);
    }

    private static boolean archive(Intent intent) {
        Uri data = intent.getData();
        if (data == null || !ContentResolver.SCHEME_CONTENT.equals(data.getScheme()) && !ContentResolver.SCHEME_FILE.equals(data.getScheme())) {
            return false;
        }
        String type = intent.getType();
        return type != null ? TYPE.equals(type) : Intent.ACTION_INSTALL_PACKAGE.equals(intent.getAction())
                || data.getLastPathSegment() != null && data.getLastPathSegment().toLowerCase(java.util.Locale.ROOT).endsWith(".apk");
    }

    /** Whether the intent asks to install: one that a session gave, or a file the older way. */
    static boolean handles(Intent intent) {
        String action = intent.getAction();
        return CONFIRM.equals(action) || (Intent.ACTION_VIEW.equals(action) || Intent.ACTION_INSTALL_PACKAGE.equals(action)) && archive(intent) && allowed();
    }

    /** Does it, off the main thread. False: nothing can install here. */
    static boolean answer(Intent intent) {
        if (CONFIRM.equals(intent.getAction())) {
            Session session = session(intent.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, 0));
            return session != null && session.show();
        }
        int number = begin(new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL));
        Session session = number == 0 ? null : session(number);
        if (session == null) {
            return false;
        }
        try (InputStream in = ActivityThread.currentApplication().getContentResolver().openInputStream(intent.getData());
                OutputStream out = new ParcelFileDescriptor.AutoCloseOutputStream(session.file("file", "base"))) {
            in.transferTo(out);
        } catch (IOException | RuntimeException e) {
            HostLog.record("installer.file " + e);
            session.abandon();
            return false;
        }
        return "closed".equals(ask("commit " + number)) && session.show();
    }

    // ---- The engine.

    private static HostChannel channel() {
        synchronized (LOCK) {
            if (!opened) {
                opened = true;
                channel = HostChannel.open("install open");
                if (channel != null) {
                    listen(channel);
                }
            }
            return channel;
        }
    }

    private static String ask(String message) {
        HostChannel engine = channel();
        return engine == null ? "failed" : engine.exchange(HostChannel.bytes(message));
    }

    private static void listen(final HostChannel engine) {
        Thread events = new Thread(new Runnable() {
            @Override public void run() {
                for (String event = engine.event(); event != null; event = engine.event()) {
                    String[] parts = event.split(" ", 3);
                    Session session = session(Integer.parseInt(parts[0]));
                    if (session != null) {
                        session.answered(parts[1], parts.length > 2 ? parts[2] : "");
                    }
                }
            }
        }, "androdos-install");
        events.setDaemon(true);
        events.start();
    }

    private static Session session(int number) {
        synchronized (LOCK) {
            return SESSIONS.get(number);
        }
    }

    private static Session owned(int number) {
        Session session = session(number);
        if (session == null) {
            throw new SecurityException("Caller has no access to session " + number);
        }
        return session;
    }

    /** The new session's number; 0: nothing can install here. */
    private static int begin(PackageInstaller.SessionParams params) {
        return begin(params, HostPermissions.packageName());
    }

    private static int begin(PackageInstaller.SessionParams params, String installer) {
        String told = ask("begin");
        if (!told.startsWith("session ")) {
            return 0;
        }
        int number = Integer.parseInt(told.substring(8));
        synchronized (LOCK) {
            SESSIONS.put(number, new Session(number, params, installer));
        }
        return number;
    }

    private interface Told {
        void to(IPackageInstallerCallback callback) throws RemoteException;
    }

    private static void tell(Told what) {
        List<IPackageInstallerCallback> all;
        synchronized (LOCK) {
            all = new ArrayList<>(CALLBACKS);
        }
        for (IPackageInstallerCallback callback : all) {
            try {
                what.to(callback);
            } catch (RemoteException e) {
                HostLog.record("installer.callback " + e);
            }
        }
    }

    // ---- One session.

    private static final class Session extends IPackageInstallerSession.Default {
        private final Binder binder = new Binder("android.content.pm.IPackageInstallerSession");
        final int number;
        final PackageInstaller.SessionParams params;
        final String installer;
        final long created = System.currentTimeMillis();
        private final Set<String> names = new LinkedHashSet<>();
        private IntentSender receiver;
        private float progress;
        private boolean sealed;
        private boolean committed;
        private boolean shown;

        Session(int number, PackageInstaller.SessionParams params, String installer) {
            this.number = number;
            this.params = params;
            this.installer = installer;
            binder.attachInterface(this, "android.content.pm.IPackageInstallerSession");
        }

        @Override
        public IBinder asBinder() {
            return binder;
        }

        private void unsealed() {
            synchronized (this) {
                if (sealed) {
                    throw new SecurityException("Not allowed after sealing");
                }
            }
        }

        ParcelFileDescriptor file(String verb, String name) throws IOException {
            String told = ask(verb + " " + number + " " + name);
            int descriptor = told.startsWith("handle ") ? HostDesktop.adopt(Long.parseLong(told.substring(7)), "file".equals(verb), false) : -1;
            if (descriptor < 0) {
                throw new IOException("The file " + name + " is not available");
            }
            FileDescriptor result = new FileDescriptor();
            result.setInt$(descriptor);
            return new ParcelFileDescriptor(result);
        }

        @Override
        public ParcelFileDescriptor openWrite(String name, long offsetBytes, long lengthBytes) {
            unsealed();
            if (name == null || !android.os.FileUtils.isValidExtFilename(name)) {
                throw new IllegalArgumentException("Invalid name: " + name);
            }
            try {
                ParcelFileDescriptor file = file("file", name);
                synchronized (this) {
                    names.add(name);
                }
                if (offsetBytes > 0) {
                    android.system.Os.lseek(file.getFileDescriptor(), offsetBytes, android.system.OsConstants.SEEK_SET);
                }
                return file;
            } catch (IOException | android.system.ErrnoException e) {
                throw new android.os.ParcelableException(new IOException(e));
            }
        }

        @Override
        public ParcelFileDescriptor openRead(String name) {
            try {
                return file("read", name);
            } catch (IOException e) {
                throw new android.os.ParcelableException(e);
            }
        }

        @Override
        public synchronized String[] getNames() {
            return names.toArray(new String[0]);
        }

        @Override
        public void setClientProgress(float now) {
            synchronized (this) {
                progress = Math.max(0, Math.min(1, now));
            }
            tell(new Told() {
                @Override public void to(IPackageInstallerCallback callback) throws RemoteException {
                    callback.onSessionProgressChanged(number, info().progress);
                }
            });
        }

        @Override
        public void addClientProgress(float more) {
            float now;
            synchronized (this) {
                now = progress + more;
            }
            setClientProgress(now);
        }

        /** The app closes its view of the session, not the session. */
        @Override
        public void close() {}

        @Override
        public synchronized void seal() {
            sealed = true;
        }

        @Override
        public List<String> fetchPackageNames() {
            return params.appPackageName == null ? new ArrayList<String>() : new ArrayList<>(java.util.Collections.singletonList(params.appPackageName));
        }

        @Override
        public void commit(IntentSender statusReceiver, boolean forTransferred) {
            if (statusReceiver == null) {
                throw new NullPointerException("statusReceiver");
            }
            synchronized (this) {
                if (committed) {
                    throw new SecurityException("Session is already committed");
                }
            }
            if (!allowed()) {
                throw new SecurityException("Caller must hold " + Manifest.permission.REQUEST_INSTALL_PACKAGES);
            }
            String told = ask("commit " + number);
            if ("open".equals(told)) {
                throw new SecurityException("Files still open");
            }
            synchronized (this) {
                sealed = true;
                committed = true;
                receiver = statusReceiver;
            }
            if (!"closed".equals(told)) {
                answered("failed", "No packages staged");
                return;
            }
            HostLog.record("installer.commit files=" + getNames().length);
            if (direct()) {
                show();
                return;
            }
            Intent confirm = new Intent(CONFIRM).putExtra(PackageInstaller.EXTRA_SESSION_ID, number);
            send(new Intent().putExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_PENDING_USER_ACTION).putExtra(Intent.EXTRA_INTENT, confirm));
        }

        /** AndroDos asks its user; the app hears the answer later. */
        boolean show() {
            synchronized (this) {
                if (shown) {
                    return true;
                }
                shown = true;
            }
            boolean shows = "shown".equals(ask("show " + number));
            if (!shows) {
                answered("failed", "Nothing can install here");
            }
            return shows;
        }

        /** What AndroDos's user decided. */
        void answered(String what, String detail) {
            HostLog.record("installer.answer " + what);
            synchronized (LOCK) {
                SESSIONS.remove(number);
            }
            final boolean installed = "installed".equals(what);
            Intent status = new Intent().putExtra(PackageInstaller.EXTRA_STATUS, installed ? PackageInstaller.STATUS_SUCCESS
                    : "cancelled".equals(what) ? PackageInstaller.STATUS_FAILURE_ABORTED : PackageInstaller.STATUS_FAILURE_INVALID);
            // The words of Android's own answers, which apps look at.
            status.putExtra(PackageInstaller.EXTRA_STATUS_MESSAGE, installed ? "INSTALL_SUCCEEDED"
                    : "cancelled".equals(what) ? "INSTALL_FAILED_ABORTED: User rejected permissions" : "INSTALL_FAILED_INVALID_APK: " + detail);
            String name = installed ? detail : params.appPackageName;
            if (name != null && !name.isEmpty()) {
                status.putExtra(PackageInstaller.EXTRA_PACKAGE_NAME, name);
            }
            send(status);
            tell(new Told() {
                @Override public void to(IPackageInstallerCallback callback) throws RemoteException {
                    callback.onSessionFinished(number, installed);
                }
            });
        }

        private void send(Intent status) {
            IntentSender to;
            synchronized (this) {
                to = receiver;
            }
            if (to == null) {
                return;  // a file the older way: nobody waits
            }
            try {
                to.sendIntent(ActivityThread.currentApplication(), 0, status.putExtra(PackageInstaller.EXTRA_SESSION_ID, number), null, null);
            } catch (IntentSender.SendIntentException e) {
                HostLog.record("installer.send " + e);
            }
        }

        @Override
        public void abandon() {
            synchronized (this) {
                if (shown) {
                    return;  // AndroDos's user decides
                }
            }
            ask("abandon " + number);
            synchronized (LOCK) {
                if (SESSIONS.remove(number) == null) {
                    return;
                }
            }
            synchronized (this) {
                sealed = true;
            }
            tell(new Told() {
                @Override public void to(IPackageInstallerCallback callback) throws RemoteException {
                    callback.onSessionFinished(number, false);
                }
            });
        }

        @Override
        public int[] getChildSessionIds() {
            return new int[0];
        }

        @Override
        public int getParentSessionId() {
            return PackageInstaller.SessionInfo.INVALID_ID;
        }

        @Override
        public int getInstallFlags() {
            return params.installFlags;
        }

        PackageInstaller.SessionInfo info() {
            PackageInstaller.SessionInfo info = new PackageInstaller.SessionInfo();
            synchronized (this) {
                info.progress = progress * 0.8f;  // as Android: the rest is the installation
                info.sealed = sealed;
                info.isCommitted = committed;
                info.active = !committed;
            }
            info.sessionId = number;
            info.installerPackageName = installer;
            info.installerUid = android.os.Process.myUid();
            info.mode = params.mode;
            info.installReason = params.installReason;
            info.installLocation = params.installLocation;
            info.installFlags = params.installFlags;
            info.sizeBytes = params.sizeBytes;
            info.appPackageName = params.appPackageName;
            info.appLabel = params.appLabel;
            info.appIcon = params.appIcon;
            info.originatingUri = params.originatingUri;
            info.originatingUid = params.originatingUid;
            info.referrerUri = params.referrerUri;
            info.requireUserAction = params.requireUserAction;
            info.childSessionIds = new int[0];
            info.parentSessionId = PackageInstaller.SessionInfo.INVALID_ID;
            info.createdMillis = info.updatedMillis = created;
            return info;
        }
    }

    // ---- IPackageInstaller.

    @Override
    public int createSession(PackageInstaller.SessionParams params, String installerPackageName, String installerAttributionTag, int userId) {
        if (params.isMultiPackage || params.isStaged) {
            throw new SecurityException("Only the system installs several packages at once");
        }
        if (params.mode != PackageInstaller.SessionParams.MODE_FULL_INSTALL) {
            throw new IllegalArgumentException("Parts of an app are installed with the whole app here");
        }
        // Packages of one Android user share a process: the one that asks, if it is one of them.
        final HostSystemApps.SystemApp asker = installerPackageName == null ? null : HostSystemApps.find(installerPackageName);
        final int number = asker != null && asker.uid == android.os.Process.myUid() ? begin(params, installerPackageName) : begin(params);
        HostLog.record("installer.createSession " + (number == 0 ? "refused" : "made"));
        if (number == 0) {
            throw new SecurityException("User restriction prevents installing");
        }
        tell(new Told() {
            @Override public void to(IPackageInstallerCallback callback) throws RemoteException {
                callback.onSessionCreated(number);
            }
        });
        return number;
    }

    @Override
    public void updateSessionAppIcon(int sessionId, android.graphics.Bitmap appIcon) {
        owned(sessionId).params.appIcon = appIcon;
    }

    @Override
    public void updateSessionAppLabel(int sessionId, String appLabel) {
        owned(sessionId).params.appLabel = appLabel;
    }

    @Override
    public IPackageInstallerSession openSession(int sessionId) {
        return owned(sessionId);
    }

    @Override
    public void abandonSession(int sessionId) {
        owned(sessionId).abandon();
    }

    @Override
    public PackageInstaller.SessionInfo getSessionInfo(int sessionId) {
        Session session = session(sessionId);
        return session == null ? null : session.info();
    }

    @Override
    public ParceledListSlice getAllSessions(int userId) {
        List<PackageInstaller.SessionInfo> all = new ArrayList<>();
        List<Session> sessions;
        synchronized (LOCK) {
            sessions = new ArrayList<>(SESSIONS.values());
        }
        for (Session session : sessions) {
            all.add(session.info());
        }
        return new ParceledListSlice<>(all);
    }

    @Override
    public ParceledListSlice getMySessions(String installerPackageName, int userId) {
        return getAllSessions(userId);
    }

    @Override
    public ParceledListSlice getStagedSessions() {
        return new ParceledListSlice<>(new ArrayList<PackageInstaller.SessionInfo>());
    }

    @Override
    public void registerCallback(IPackageInstallerCallback callback, int userId) {
        synchronized (LOCK) {
            CALLBACKS.add(callback);
        }
    }

    @Override
    public void unregisterCallback(IPackageInstallerCallback callback) {
        synchronized (LOCK) {
            CALLBACKS.remove(callback);
        }
    }
}
