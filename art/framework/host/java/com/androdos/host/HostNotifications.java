// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.Notification;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.media.AudioAttributes;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.service.notification.StatusBarNotification;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * The app's posted notifications (NotificationManagerService's list and
 * SystemUI's part of showing them), shown by the engine as Windows
 * notifications (art/framework/ACTIVITY-HOST.md, "Notifications";
 * engine/src/notifications.cpp).
 *
 * <p>A thread of its own tells the engine what to show, so posting never waits
 * for Windows: a notification that changes often is shown again once a second
 * at most, always in its last state. Titles and texts are never logged.
 */
final class HostNotifications {
    static final String PERMISSION = "android.permission.POST_NOTIFICATIONS";
    /** What the engine's answers are called where a request is answered ({@link HostPermissionRequest}). */
    static final String NAME = "notifications";

    private static final int MOST = 50;  // per app, as on Android
    private static final long UPDATE_NANOS = 1_000_000_000L;
    private static final long FRESH_NANOS = 250_000_000L;
    private static final int LONGEST = 4000;  // characters sent; the engine shows less
    private static final int BUTTONS = 3;  // Android shows as many
    private static final int ICON = 64;
    private static final int ONGOING = Notification.FLAG_ONGOING_EVENT | Notification.FLAG_FOREGROUND_SERVICE | Notification.FLAG_NO_CLEAR;

    private static final class Posted {
        final String tag;
        final int id;
        final int key;
        Notification notification;
        StatusBarNotification status;
        long version;
        String title;
        String text;
        List<String> labels = new ArrayList<>();
        List<PendingIntent> buttons = new ArrayList<>();
        boolean popup;
        boolean sound;
        Uri tone;
        AudioAttributes attributes;
        /** It has a screen of its own, which opens when the app is on the screen again. */
        boolean opens;
        /** Shown until the user answers: 2, or 3 for an alarm. */
        int stays;
        /** Not in Windows: the user closed it while it goes on, or its group's children are shown. */
        boolean hidden;
        /** The app's icons get the dot for it (BACKGROUND-HOST.md, "The dot"). */
        boolean dot;
        boolean changed;
        long sentAt;
        boolean sent;

        Posted(String tag, int id, int key) {
            this.tag = tag;
            this.id = id;
            this.key = key;
        }
    }

    /** HostTask asks for {@link #enabled} under its own lock: nothing of HostTask is called under this one. */
    private static final Object LOCK = new Object();
    private static final List<Posted> posted = new ArrayList<>();
    private static final List<Integer> removed = new ArrayList<>();
    private static HostChannel channel;
    private static int target;
    private static int keys;
    private static long versions;
    private static boolean started;
    private static boolean asked;
    private static String state = "blocked";
    private static long stateAt;

    private HostNotifications() {}

    /** Before the app starts. Without the engine's desktop nothing is shown, and the app is told so. */
    static void install(int targetSdk) {
        HostChannel opened = HostChannel.open("notifications open " + targetSdk);
        synchronized (LOCK) {
            target = targetSdk;
            channel = opened;
            stateAt = 0;
        }
    }

    // ---- Whether the app may show notifications: the user's decision, and Windows' own switch for the app.

    private static String state(boolean fresh) {
        HostChannel engine;
        synchronized (LOCK) {
            engine = channel;
            if (engine == null || !fresh && stateAt != 0 && System.nanoTime() - stateAt < FRESH_NANOS) {
                return state;
            }
        }
        String now = engine.exchange(HostChannel.bytes("state"));
        synchronized (LOCK) {
            if (!"enabled".equals(now) && "enabled".equals(state)) {
                for (Posted p : posted) {
                    silence(p.key);
                }
                posted.clear();  // the user turned them off: the engine took them away, as a phone does
            }
            state = now;
            stateAt = System.nanoTime();
        }
        return now;
    }

    static boolean enabled() {
        return "enabled".equals(state(false));
    }

    static boolean unasked() {
        return "unasked".equals(state(false));
    }

    /** Whether the app asked in this run and the user closed the question without deciding. */
    static boolean undecided() {
        synchronized (LOCK) {
            if (!asked) {
                return false;
            }
        }
        return unasked();
    }

    /** Asks the user, when there is no decision yet (never on the main thread). */
    static void ask() {
        HostDesktop.ask("notifications ask");
        synchronized (LOCK) {
            asked = true;
        }
        state(true);
    }

    // ---- What the app posts.

    /**
     * {@code importance}, {@code tone}, {@code attributes}: the channel's;
     * {@code opens}: its full screen intent may be used; {@code service}: of a
     * service in the foreground; {@code badge}: its channel may show a dot
     * on the app's icon.
     */
    static void post(String pkg, String opPkg, String tag, int id, Notification given, int importance, Uri tone,
            AudioAttributes attributes, boolean opens, boolean service, boolean badge) {
        if (!enabled()) {
            HostLog.record("notification.blocked");
            return;
        }
        Notification n = given.clone();  // the app may go on building with its own
        Bundle extras = n.extras;
        CharSequence title = extras == null ? null : extras.getCharSequence(Notification.EXTRA_TITLE);
        boolean progress = extras != null && (extras.getInt(Notification.EXTRA_PROGRESS_MAX) > 0
                || extras.getBoolean(Notification.EXTRA_PROGRESS_INDETERMINATE));
        List<String> labels = new ArrayList<>();
        List<PendingIntent> buttons = new ArrayList<>();
        for (Notification.Action action : n.actions == null ? new Notification.Action[0] : n.actions) {
            // One that wants text typed into it has no place here.
            if (action != null && action.actionIntent != null && action.title != null && action.title.length() > 0
                    && (action.getRemoteInputs() == null || action.getRemoteInputs().length == 0) && labels.size() < BUTTONS) {
                labels.add(shortened(action.title));
                buttons.add(action.actionIntent);
            }
        }
        boolean used = opens && HostTask.used();
        boolean onScreen = opens && !HostTask.inBack();
        synchronized (LOCK) {
            Posted p = find(tag, id);
            // An app cannot say so itself; the notification of its service may be updated with notify().
            service |= p != null && (p.notification.flags & Notification.FLAG_FOREGROUND_SERVICE) != 0;
            n.flags = service ? (n.flags | Notification.FLAG_FOREGROUND_SERVICE) & ~Notification.FLAG_AUTO_CANCEL
                    : n.flags & ~Notification.FLAG_FOREGROUND_SERVICE;
            boolean ongoing = (n.flags & ONGOING) != 0;
            boolean first = p == null;
            if (first) {
                if (posted.size() >= MOST) {
                    HostLog.record("notification.tooMany");
                    return;
                }
                p = new Posted(tag, id, ++keys);
                posted.add(p);
            }
            p.notification = n;
            p.version = ++versions;
            p.status = new StatusBarNotification(pkg, opPkg, id, tag, Process.myUid(), Process.myPid(), n, Process.myUserHandle(), null,
                    System.currentTimeMillis());
            String before = p.title + "\n" + p.text + "\n" + p.labels;
            p.title = shortened(title);
            p.text = shortened(text(extras));
            p.labels = labels;
            p.buttons = buttons;
            // As Android's launcher: not one without words. Nor one that only says that something goes on, for nobody has to deal with it.
            p.dot = badge && !ongoing && !(p.title + p.text).trim().isEmpty();
            // One that goes on shows a popup when it comes, if it is urgent; what follows is quiet.
            boolean alerts = importance >= NotificationManager.IMPORTANCE_DEFAULT && !n.suppressAlertingDueToGrouping()
                    && (n.flags & Notification.FLAG_SILENT) == 0 && !Notification.GROUP_KEY_SILENT.equals(n.getGroup())
                    && (first || !ongoing && !progress && (n.flags & Notification.FLAG_ONLY_ALERT_ONCE) == 0)
                    && (!ongoing || importance >= NotificationManager.IMPORTANCE_HIGH || n.fullScreenIntent != null);
            p.popup |= alerts;  // one still waiting to be shown keeps its popup
            p.sound |= alerts && tone != null;
            p.tone = tone;
            p.attributes = attributes;
            // Showing the same again would take one that stays off the screen.
            p.changed |= alerts || !p.sent || p.hidden && !ongoing || !before.equals(p.title + "\n" + p.text + "\n" + p.labels);
            p.hidden = p.hidden && ongoing;
            if (alerts && opens) {
                p.stays = used ? 0 : Notification.CATEGORY_ALARM.equals(n.category) ? 3 : 2;
                p.opens = true;
            }
            HostLog.record("notification.post " + p.key + " importance=" + importance + (first ? " first" : "") + (ongoing ? " ongoing" : "")
                    + (alerts ? " popup" : "") + (alerts && opens ? " opens" : ""));
            if (alerts && onScreen) {
                open(0);
            }
            start();
            LOCK.notifyAll();
            expire(p, n.getTimeoutAfter());
        }
    }

    // ---- Full screen intents: the screen of a call or an alarm.

    /**
     * The app's window is on the screen again: what still rings opens its
     * screen now. A click on the notification that brought it back comes first.
     */
    static void onScreen() {
        open(500);
    }

    private static void open(long after) {
        HostActivityLauncher.postDelayed(new Runnable() {
            @Override public void run() {
                List<PendingIntent> open = new ArrayList<>();
                boolean back = HostTask.inBack();
                synchronized (LOCK) {
                    for (Posted p : posted) {
                        if (p.opens && p.notification.fullScreenIntent != null && !back) {
                            p.opens = false;
                            open.add(p.notification.fullScreenIntent);
                        }
                    }
                }
                for (PendingIntent intent : open) {
                    HostLog.record("notification.opens");
                    send(intent);
                }
            }
        }, after);
    }

    private static void send(PendingIntent intent) {
        try {
            intent.send();
        } catch (PendingIntent.CanceledException e) {
            HostLog.record("notification.intent cancelled");
        }
    }

    private static CharSequence text(Bundle extras) {
        if (extras == null) {
            return null;
        }
        CharSequence text = extras.getCharSequence(Notification.EXTRA_TEXT);
        if (text == null || text.length() == 0) {
            text = extras.getCharSequence(Notification.EXTRA_BIG_TEXT);
        }
        CharSequence[] lines = extras.getCharSequenceArray(Notification.EXTRA_TEXT_LINES);
        if ((text == null || text.length() == 0) && lines != null) {
            StringBuilder all = new StringBuilder();
            for (CharSequence line : lines) {
                all.append(line).append('\n');
            }
            text = all;
        }
        return text;
    }

    private static String shortened(CharSequence text) {
        return text == null ? "" : text.length() > LONGEST ? text.subSequence(0, LONGEST).toString() : text.toString();
    }

    private static void expire(final Posted p, long milliseconds) {
        final long version = p.version;
        if (milliseconds > 0) {
            HostActivityLauncher.postDelayed(new Runnable() {
                @Override public void run() {
                    synchronized (LOCK) {
                        if (p.version == version && posted.contains(p)) {
                            drop(p);
                        }
                    }
                }
            }, milliseconds);
        }
    }

    private static Posted find(String tag, int id) {
        for (Posted p : posted) {
            if (p.id == id && Objects.equals(p.tag, tag)) {
                return p;
            }
        }
        return null;
    }

    private static void drop(Posted p) {
        posted.remove(p);
        removed.add(p.key);
        silence(p.key);
        LOCK.notifyAll();
    }

    /** The app cancelled it; {@code service}: its foreground service ended (else such a notification stays). */
    static void cancel(String tag, int id, boolean service) {
        synchronized (LOCK) {
            Posted p = find(tag, id);
            if (p == null || !service && (p.notification.flags & Notification.FLAG_FOREGROUND_SERVICE) != 0) {
                return;
            }
            drop(p);
            if (p.notification.isGroupSummary()) {  // takes its group along
                for (Posted child : new ArrayList<>(posted)) {
                    if (child.notification.isGroupChild() && Objects.equals(child.notification.getGroup(), p.notification.getGroup())
                            && (child.notification.flags & Notification.FLAG_FOREGROUND_SERVICE) == 0) {
                        drop(child);
                    }
                }
            }
        }
    }

    static void cancelAll() {
        synchronized (LOCK) {
            for (Posted p : new ArrayList<>(posted)) {
                if ((p.notification.flags & Notification.FLAG_FOREGROUND_SERVICE) == 0) {
                    drop(p);
                }
            }
        }
    }

    /** Its service left the foreground and the notification stays, one the user may close. */
    static void leftForeground(int id) {
        synchronized (LOCK) {
            Posted p = find(null, id);
            if (p != null) {
                p.notification.flags &= ~Notification.FLAG_FOREGROUND_SERVICE;
            }
        }
    }

    static void cancelChannel(String channelId) {
        synchronized (LOCK) {
            for (Posted p : new ArrayList<>(posted)) {
                if (Objects.equals(p.notification.getChannelId(), channelId)) {
                    drop(p);
                }
            }
        }
    }

    static List<StatusBarNotification> active() {
        List<StatusBarNotification> result = new ArrayList<>();
        synchronized (LOCK) {
            for (Posted p : posted) {
                result.add(p.status);
            }
        }
        return result;
    }

    // ---- Showing them, on a thread of its own.

    private static void start() {
        if (started) {
            return;
        }
        started = true;
        final HostChannel engine = channel;
        daemon("AndroDos notifications", new Runnable() {
            @Override public void run() {
                show(engine);
            }
        });
        daemon("AndroDos notification events", new Runnable() {
            @Override public void run() {
                for (String event = engine.event(); event != null; event = engine.event()) {
                    answered(event);
                }
            }
        });
    }

    private static void daemon(String name, Runnable work) {
        Thread thread = new Thread(work, name);
        thread.setDaemon(true);
        thread.start();
    }

    /** A group's summary stands for its children only where they cannot be seen; Windows shows each. */
    private static boolean covered(Posted p) {
        if (!p.notification.isGroupSummary()) {
            return false;
        }
        for (Posted child : posted) {
            if (child != p && child.notification.isGroupChild() && Objects.equals(child.notification.getGroup(), p.notification.getGroup())) {
                return true;
            }
        }
        return false;
    }

    private static void show(HostChannel engine) {
        byte[] identity;
        try {
            identity = identity();
        } catch (RuntimeException e) {  // the app's own label or icon: Windows then shows its id
            HostLog.record("notification.identity " + e);
            identity = HostChannel.bytes("identity 0 0\n");
        }
        HostLog.record("notification.identity " + engine.exchange(identity));
        while (true) {
            List<Integer> gone;
            Posted next = null;
            int key = 0;
            boolean popup = false;
            boolean sound = false;
            boolean dot = false;
            boolean insists = false;
            int stays = 0;
            Uri tone = null;
            AudioAttributes attributes = null;
            String title = "";
            String text = "";
            List<String> labels = null;
            synchronized (LOCK) {
                while (true) {
                    for (Posted p : posted) {
                        if (p.sent && covered(p)) {
                            removed.add(p.key);
                            p.sent = false;
                        }
                    }
                    long soonest = Long.MAX_VALUE;
                    for (Posted p : posted) {
                        if (!p.changed || p.hidden || covered(p)) {
                            continue;
                        }
                        long wait = p.sent ? UPDATE_NANOS - (System.nanoTime() - p.sentAt) : 0;
                        if (wait <= 0) {
                            next = p;
                            break;
                        }
                        soonest = Math.min(soonest, wait);
                    }
                    if (next != null || !removed.isEmpty()) {
                        break;
                    }
                    try {
                        LOCK.wait(soonest == Long.MAX_VALUE ? 0 : soonest / 1_000_000 + 1);
                    } catch (InterruptedException e) {
                        return;
                    }
                }
                gone = new ArrayList<>(removed);
                removed.clear();
                if (next != null) {
                    key = next.key;
                    popup = next.popup;
                    sound = next.sound;
                    dot = next.dot;
                    title = next.title;
                    text = next.text;
                    labels = next.labels;
                    tone = next.tone;
                    attributes = next.attributes;
                    stays = next.stays;
                    insists = (next.notification.flags & Notification.FLAG_INSISTENT) != 0;
                    next.changed = next.popup = next.sound = false;
                    next.sent = true;
                    next.sentAt = System.nanoTime();
                }
            }
            for (int number : gone) {
                engine.exchange(HostChannel.bytes("remove " + number));
            }
            if (next == null) {
                continue;
            }
            boolean own = sound && !HostSounds.windows(tone);  // the host plays it, and Windows is silent
            byte[][] parts = new byte[labels.size() + 3][];
            parts[1] = HostChannel.bytes(title);
            parts[2] = HostChannel.bytes(text);
            StringBuilder head = new StringBuilder("show " + key + " " + (!popup ? 0 : stays != 0 ? stays : 1) + " " + ((sound && !own ? 1 : 0) + (dot ? 2 : 0)));
            for (int i = 1; i < parts.length; i++) {
                if (i > 2) {
                    parts[i] = HostChannel.bytes(labels.get(i - 3));
                }
                head.append(' ').append(parts[i].length);
            }
            parts[0] = HostChannel.bytes(head.append('\n').toString());
            String answer = engine.exchange(parts);
            if (own && "popup".equals(answer)) {
                synchronized (LOCK) {
                    own = posted.contains(next);  // not taken back meanwhile
                }
                if (own) {
                    HostSounds.play(key, tone, attributes, insists);
                }
            }
            if ("limited".equals(answer)) {  // later, in its state then
                synchronized (LOCK) {
                    next.changed = true;
                    next.popup |= popup;
                    next.sound |= sound;
                }
            }
            try {
                Thread.sleep(200);  // the engine takes five a second
            } catch (InterruptedException e) {
                return;
            }
        }
    }

    /** The app's name and icon, for Windows to show above its notifications. */
    private static byte[] identity() {
        Context app = ActivityThread.currentApplication();
        CharSequence label = app.getApplicationInfo().loadLabel(app.getPackageManager());
        byte[] name = HostChannel.bytes(label == null ? "" : shortened(label));
        int[] pixels = HostWindowSession.iconPixels(null, ICON);
        byte[] head = HostChannel.bytes("identity " + name.length + " " + (pixels == null ? 0 : ICON) + "\n");
        byte[] all = new byte[head.length + name.length + (pixels == null ? 0 : pixels.length * 4)];
        System.arraycopy(head, 0, all, 0, head.length);
        System.arraycopy(name, 0, all, head.length, name.length);
        for (int i = 0, at = head.length + name.length; pixels != null && i < pixels.length; i++) {
            all[at++] = (byte) (pixels[i] >> 16);
            all[at++] = (byte) (pixels[i] >> 8);
            all[at++] = (byte) pixels[i];
            all[at++] = (byte) (pixels[i] >>> 24);
        }
        return all;
    }

    /** Not under {@link #LOCK}: stopping a sound waits for its player. */
    private static void silence(final int key) {
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                HostSounds.stop(key);
            }
        });
    }

    // ---- What the user did with one: "clicked <key>", "clicked <key> <button>", "dismissed <key>".

    private static void answered(String event) {
        final boolean clicked = event.startsWith("clicked ");
        String[] words = event.split(" ");
        int button = words.length > 2 ? Integer.parseInt(words[2]) : -1;
        PendingIntent intent = null;
        boolean asks = clicked && button < 0;
        synchronized (LOCK) {
            Posted p = null;
            for (Posted each : posted) {
                if (words.length > 1 && words[1].equals(String.valueOf(each.key))) {
                    p = each;
                }
            }
            HostLog.record("notification." + event + (p == null ? " gone" : ""));
            if (p == null) {
                return;
            }
            int flags = p.notification.flags;
            p.sent = false;  // Windows removed it
            silence(p.key);
            if (button >= 0) {
                intent = button < p.buttons.size() ? p.buttons.get(button) : null;
                asks = intent != null && intent.isActivity();
                // It stays, as on a phone, unless its app takes it away now.
                p.changed = p.sent = true;
                p.sentAt = System.nanoTime();
                LOCK.notifyAll();
            } else if (clicked) {
                p.opens = false;
                intent = p.notification.contentIntent;
                if ((flags & Notification.FLAG_AUTO_CANCEL) != 0) {
                    drop(p);
                } else {
                    p.changed = true;  // a phone keeps it
                    LOCK.notifyAll();
                }
            } else if ((flags & ONGOING) != 0) {
                p.hidden = true;  // it goes on; its updates do not bring it back
            } else {
                intent = p.notification.deleteIntent;
                posted.remove(p);
            }
        }
        if (asks) {
            HostTask.asked();
        }
        final PendingIntent chosen = intent;
        if (chosen != null) {
            HostActivityLauncher.post(new Runnable() {
                @Override public void run() {
                    send(chosen);
                }
            });
        }
    }
}
