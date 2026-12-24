// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.Activity;
import android.app.ActivityThread;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.ResolveInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.FileDescriptor;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.locks.ReentrantLock;

/**
 * The Windows user's desktop for the app (art/framework/ACTIVITY-HOST.md,
 * "The Windows user's desktop"): what other apps of a phone do for it. A web
 * link opens in the user's browser, after the user confirmed its address; a
 * shared file is saved where the user chooses in Windows' Save dialog, shared
 * text goes to the clipboard; a chooser shows no list, it goes straight to
 * what can be done; the check of the text to speech data is answered, and
 * its settings are Windows' own ({@link HostTextToSpeech}). The engine does
 * what needs Windows outside the AppContainer
 * (engine/src/desktop_request.cpp) and shows its own dialogs.
 */
final class HostDesktop {
    private HostDesktop() {}

    /** Whether the engine offers the desktop to this run (product runs). */
    static native boolean available();

    /** One request line and its answer; waits for the user (never on the main thread). */
    private static native byte[] request(byte[] line);

    /** Lets the window that opens next be another process's, as this one starts a system app's screen (until the user's next input). */
    static native void allowForeground();

    /** A descriptor for a file handle the engine gave this process, or -1. */
    static native int adopt(long handle, boolean writable, boolean append);

    /** One request at a time: the engine answers in turn, some only after the user did. */
    private static final ReentrantLock TURN = new ReentrantLock();

    private static String send(String line) {
        byte[] answer = request(line.replace('\n', ' ').replace('\r', ' ').getBytes(StandardCharsets.UTF_8));
        return answer == null ? "failed" : new String(answer, StandardCharsets.UTF_8);
    }

    /** The answer to a request that needs no user; null when another one is being answered. */
    static String askNow(String line) {
        if (!TURN.tryLock()) {
            return null;
        }
        try {
            return send(line);
        } finally {
            TURN.unlock();
        }
    }

    static String ask(String line) {
        String text;
        TURN.lock();
        try {
            text = send(line);
        } finally {
            TURN.unlock();
        }
        int space = line.indexOf(' ');
        int end = text.indexOf(' ');
        HostLog.record("desktop." + (space < 0 ? line : line.substring(0, space)) + " " + (end < 0 ? text : text.substring(0, end)));
        return text;
    }

    // ---- Intents other apps of a phone would answer.

    private static boolean web(Uri data) {
        String scheme = data == null || data.getScheme() == null ? "" : data.getScheme().toLowerCase(Locale.ROOT);
        return "http".equals(scheme) || "https".equals(scheme);
    }

    /** Whether the host answers this intent (only when the app has no activity for it). */
    static boolean handles(Intent intent) {
        if (intent != null && (HostTextToSpeech.checks(intent) || HostTextToSpeech.settings(intent) || networks(intent))) {
            return available();
        }
        if (intent == null || !available()) {
            return false;
        }
        if (HostInstallSessions.handles(intent)) {
            return true;
        }
        String action = intent.getAction();
        if (intent.getPackage() != null) {
            // An app that looked for a browser, found this one and names it (AppAuth).
            return intent.getPackage().equals(HostActivityLauncher.packageName()) && Intent.ACTION_VIEW.equals(action) && web(intent.getData());
        }
        return Intent.ACTION_VIEW.equals(action) && web(intent.getData()) || Intent.ACTION_CHOOSER.equals(action)
                || Intent.ACTION_SEND.equals(action) || Intent.ACTION_SEND_MULTIPLE.equals(action);
    }

    /** Whether an activity this component resolves to is the host's answer. */
    static boolean is(ActivityInfo info) {
        return info != null && HostDesktop.class.getName().equals(info.name);
    }

    /** The answer as a component of the app (resolved, never launched). */
    static ResolveInfo resolveInfo(ApplicationInfo app) {
        ResolveInfo resolved = HostPermissionRequest.resolveInfo(app);
        resolved.activityInfo.name = HostDesktop.class.getName();
        // What a browser says of itself: sign-in libraries look for one that takes every web address.
        resolved.filter = new android.content.IntentFilter(Intent.ACTION_VIEW);
        resolved.filter.addCategory(Intent.CATEGORY_DEFAULT);
        resolved.filter.addCategory(Intent.CATEGORY_BROWSABLE);
        resolved.filter.addDataScheme("http");
        resolved.filter.addDataScheme("https");
        return resolved;
    }

    /** What the chooser was made for; null without one. */
    static Intent chosen(Intent chooser) {
        return chooser.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
    }

    /** Whether the intent asks for a phone's screen of Wi-Fi networks: Windows has its own. */
    private static boolean networks(Intent intent) {
        String action = intent.getAction();
        return android.provider.Settings.ACTION_WIFI_SETTINGS.equals(action) || android.provider.Settings.ACTION_WIRELESS_SETTINGS.equals(action)
                || android.provider.Settings.Panel.ACTION_WIFI.equals(action) || android.provider.Settings.Panel.ACTION_INTERNET_CONNECTIVITY.equals(action);
    }

    /** Does what the intent asks, off the main thread. */
    static void answer(final Intent intent) {
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    act(intent);
                } catch (RuntimeException e) {  // never the app's failure
                    HostLog.record("desktop.answer " + e);
                    HostToast.show(text("failed"));
                }
            }
        }, "AndroDos desktop");
        thread.setDaemon(true);
        thread.start();
    }

    private static void act(Intent intent) {
        String action = intent == null ? null : intent.getAction();
        if (intent != null && HostTextToSpeech.settings(intent)) {
            if (ask("settings speech").equals("failed")) {
                HostToast.show(text("failed"));
            }
            return;
        }
        if (intent != null && networks(intent)) {
            if (ask("settings wifi").equals("failed")) {
                HostToast.show(text("failed"));
            }
            return;
        }
        if (intent != null && HostInstallSessions.handles(intent)) {
            if (!HostInstallSessions.answer(intent)) {
                HostToast.show(text("no-install"));
            }
            return;
        }
        if (Intent.ACTION_VIEW.equals(action) && web(intent.getData())) {
            if (ask("link " + ascii(intent.getData().toString())).equals("failed")) {
                HostToast.show(text("no-link"));
            }
            return;
        }
        if (Intent.ACTION_SEND.equals(action) || Intent.ACTION_SEND_MULTIPLE.equals(action)) {
            List<Uri> files = new ArrayList<>();
            if (Intent.ACTION_SEND.equals(action)) {
                Uri one = intent.getParcelableExtra(Intent.EXTRA_STREAM, Uri.class);
                if (one != null) {
                    files.add(one);
                }
            } else {
                List<Uri> several = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM, Uri.class);
                if (several != null) {
                    files.addAll(several);
                }
            }
            for (Uri file : files) {
                if (!save(file)) {
                    return;  // the user cancelled: the rest are not asked about
                }
            }
            CharSequence shared = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
            if (files.isEmpty() && shared != null) {
                Context context = ActivityThread.currentApplication();
                context.getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText(null, shared));
                HostToast.show(text("copied"));
                return;
            }
            if (!files.isEmpty()) {
                return;
            }
        }
        HostToast.show(text("nothing"));
    }

    /** The address as a browser sends it: everything but plain ASCII percent-encoded. */
    private static String ascii(String address) {
        StringBuilder result = new StringBuilder();
        for (byte b : address.getBytes(StandardCharsets.UTF_8)) {
            int c = b & 0xff;
            if (c < 0x21 || c > 0x7e || "\"<>`^|\\{}".indexOf(c) >= 0) {
                result.append(String.format(Locale.ROOT, "%%%02X", c));
            } else {
                result.append((char) c);
            }
        }
        return result.toString();
    }

    /** Saves a shared file where the user chooses; false when the user cancelled. */
    private static boolean save(Uri file) {
        ContentResolver resolver = ActivityThread.currentApplication().getContentResolver();
        String name = file.getLastPathSegment();
        try (Cursor cursor = resolver.query(file, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && cursor.getString(0) != null) {
                name = cursor.getString(0);
            }
        } catch (RuntimeException e) {
            HostLog.record("desktop.name " + e);
        }
        try (InputStream in = resolver.openInputStream(file)) {
            if (in == null) {
                throw new FileNotFoundException();
            }
            String id = choose(name == null ? "" : name);
            if (id == null) {
                return false;
            }
            try (OutputStream out = output(id, "wt")) {
                in.transferTo(out);
            }
            HostToast.show(text("saved"));
        } catch (IOException | RuntimeException e) {
            HostLog.record("desktop.save " + e);
            HostToast.show(text("failed"));
        }
        return true;
    }

    // ---- Files the user chose to save to: "<number>/<name>".

    /** Windows' Save dialog: the new file's id, or null when the user cancelled. */
    static String choose(String suggested) throws IOException {
        String answer = ask("save " + suggested);
        if (answer.equals("cancelled")) {
            return null;
        }
        String[] parts = answer.split(" ", 3);
        if (parts.length != 3 || !parts[0].equals("chosen")) {
            throw new IOException("The file could not be created");
        }
        return parts[1] + "/" + parts[2];
    }

    /**
     * A new file in the app's folder in the user's Downloads, for a copy of
     * {@code inside} (the app's own file, below its storage); null when the
     * user does not want it. Until {@link #kept} it has a passing name.
     */
    static String keep(String inside) throws IOException {
        String answer = ask("keep " + inside);
        if (answer.equals("ask")) {  // a kind of file Windows would run: the user decides, in the Save dialog
            return choose(inside.substring(inside.lastIndexOf('/') + 1));
        }
        String[] parts = answer.split(" ", 3);
        if (parts.length != 3 || !parts[0].equals("chosen")) {
            throw new IOException("The file could not be created");
        }
        return parts[1] + "/" + parts[2];
    }

    /** The copy is whole (or is not wanted any more): where the user finds it. */
    static String kept(String id, boolean whole) throws IOException {
        String answer = ask((whole ? "kept " : "drop ") + id.substring(0, id.indexOf('/')));
        if (whole && !answer.startsWith("kept ")) {
            throw new IOException("The file could not be named");
        }
        return whole ? answer.substring(5) : "";
    }

    /** Opens it ({@code mode} as ContentResolver's). */
    static FileDescriptor open(String id, String mode) throws FileNotFoundException {
        String number = id.substring(0, Math.max(0, id.indexOf('/')));
        boolean append = mode.indexOf('a') >= 0;
        boolean write = append || mode.indexOf('w') >= 0;
        boolean read = mode.indexOf('r') >= 0;
        // "w" truncates, as ParcelFileDescriptor.parseMode has it.
        boolean truncate = mode.indexOf('t') >= 0 || write && !read && !append;
        String answer = number.matches("[0-9]{1,6}")
                ? ask("open " + number + " " + (read ? "r" : "") + (write ? "w" : "") + (truncate && write ? " t" : "")) : "failed";
        int descriptor = -1;
        if (answer.startsWith("handle ")) {
            descriptor = adopt(Long.parseLong(answer.substring(7)), write, append);
        }
        if (descriptor < 0) {
            throw new FileNotFoundException("The file is not available");
        }
        FileDescriptor result = new FileDescriptor();
        result.setInt$(descriptor);
        return result;
    }

    /** A stream that closes the file with it (one of a bare descriptor does not). */
    static OutputStream output(String id, String mode) throws FileNotFoundException {
        return new ParcelFileDescriptor.AutoCloseOutputStream(new ParcelFileDescriptor(open(id, mode)));
    }

    static String text(String key) {
        String language = Locale.getDefault().getLanguage();
        boolean hebrew = "iw".equals(language) || "he".equals(language);
        boolean french = "fr".equals(language);
        switch (key) {
            case "saved": return hebrew ? "הקובץ נשמר" : french ? "Fichier enregistré" : "File saved";
            case "kept": return hebrew ? "הקובץ נשמר בהורדות של המחשב, בתיקייה:"
                    : french ? "Enregistré dans les Téléchargements de ce PC, dans le dossier\u00a0:"
                    : "Saved in this PC's Downloads, in the folder:";
            case "not-kept": return hebrew ? "הקובץ נשמר באפליקציה, אבל ההעתקה להורדות של המחשב נכשלה"
                    : french ? "Enregistré dans l’application, mais la copie vers les Téléchargements de ce PC a échoué"
                    : "Saved in the app, but it could not be copied to this PC's Downloads";
            case "copied": return hebrew ? "הטקסט הועתק" : french ? "Texte copié" : "Text copied";
            case "no-link": return hebrew ? "לא ניתן לפתוח את הקישור" : french ? "Impossible d’ouvrir le lien" : "The link cannot be opened";
            case "no-install": return hebrew ? "לא ניתן להתקין מכאן אפליקציות" : french ? "Impossible d’installer des applications ici" : "Apps cannot be installed from here";
            case "nothing": return hebrew ? "אין אפליקציה שיכולה לבצע את הפעולה" : french ? "Aucune application ne peut faire cela" : "No app can do this";
            case "failed": return hebrew ? "הפעולה נכשלה" : french ? "L’opération a échoué" : "This did not work";
            case "app-settings": return hebrew ? "את ההרשאות משנים ב‑AndroDos, בפרטי האפליקציה"
                    : french ? "Modifiez les autorisations dans AndroDos, dans les détails de l’application"
                    : "Change permissions in AndroDos, in the app's details";
            case "google-account": return hebrew ? "כדי להיכנס לחשבון Google, הפעל ב‑AndroDos: הגדרות, שירותי Google, חשבון Google והתראות"
                    : french ? "Pour vous connecter à un compte Google, activez dans AndroDos : Paramètres, Services Google, Compte Google et notifications"
                    : "To sign in to a Google account, turn on in AndroDos: Settings, Google services, Google account and notifications";
            case "notification-settings": return hebrew ? "את ההתראות מפעילים ומכבים ב‑AndroDos, בפרטי האפליקציה"
                    : french ? "Activez ou désactivez les notifications dans AndroDos, dans les détails de l’application"
                    : "Turn notifications on or off in AndroDos, in the app's details";
            case "exact-alarms": return hebrew ? "כבר מותר: ההתראות המתוזמנות של האפליקציה פועלות בזמן המדויק"
                    : french ? "Déjà autorisé : les alarmes de l’application se déclenchent à l’heure exacte"
                    : "Already allowed: the app's alarms go off at their exact time";
            case "full-screen": return hebrew ? "כבר מותר: האפליקציה יכולה לפתוח מסך של שיחה או שעון מעורר"
                    : french ? "Déjà autorisé : l’application peut ouvrir l’écran d’un appel ou d’une alarme"
                    : "Already allowed: the app can open the screen of a call or an alarm";
            case "battery": return hebrew ? "אין כאן הגבלת סוללה. כדי שהאפליקציה תמשיך לפעול גם אחרי סגירת החלון, הפעילו זאת ב‑AndroDos, בפרטי האפליקציה"
                    : french ? "Aucune limite de batterie ici. Pour que l’application continue une fois sa fenêtre fermée, activez-le dans AndroDos, dans les détails de l’application"
                    : "There is no battery limit here. To keep the app running after its window is closed, turn that on in AndroDos, in the app's details";
            case "settings": return hebrew ? "ההגדרה הזו לא קיימת ב‑AndroDos"
                    : french ? "Ce réglage n’existe pas dans AndroDos"
                    : "AndroDos does not have this setting";
            default: return key;
        }
    }

    /** The result of an activity the user left without choosing anything. */
    static final int RESULT = Activity.RESULT_CANCELED;
}
