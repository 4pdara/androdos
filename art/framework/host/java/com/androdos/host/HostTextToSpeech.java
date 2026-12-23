// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.app.IServiceConnection;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.pm.ServiceInfo;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.Looper;
import android.os.RemoteException;
import android.os.SystemClock;
import android.provider.Settings;
import android.speech.tts.ITextToSpeechManager;
import android.speech.tts.ITextToSpeechSession;
import android.speech.tts.ITextToSpeechSessionCallback;
import android.speech.tts.TextToSpeech;
import android.speech.tts.TextToSpeech.Engine;
import android.speech.tts.Voice;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.MissingResourceException;
import java.util.TreeSet;

/**
 * Text to speech with Windows' own voices (art/framework/SPEECH-HOST.md): the
 * {@code texttospeech} service, the one engine package the device has,
 * {@link #PACKAGE}, and what the engine outside the AppContainer
 * (engine/src/speech.cpp) says about the PC's voices. The original
 * TextToSpeech binds the package's service, {@link HostTextToSpeechService},
 * which runs in the app's own process.
 */
final class HostTextToSpeech extends ITextToSpeechManager.Default {
    static final String DESCRIPTOR = "android.speech.tts.ITextToSpeechManager";
    static final String SERVICE = Context.TEXT_TO_SPEECH_MANAGER_SERVICE;
    /** The engine's name: a preinstalled package without an APK. */
    static final String PACKAGE = "com.androdos.tts";
    private static final String TTS_SETTINGS = "com.android.settings.TTS_SETTINGS";
    /** A UID of its own, as the package has on a device (the WebView provider has 10998 or 10999). */
    private static final int UID = 10997;

    /**
     * The languages Windows has voices for, installed or not (Microsoft's
     * "Supported languages and voices" for Windows 10 and 11): for the others
     * there is nothing the user could install.
     */
    private static final String[] WINDOWS_LANGUAGES = {
            "ar-EG", "ar-SA", "bg-BG", "ca-ES", "cs-CZ", "da-DK", "de-AT", "de-CH", "de-DE", "el-GR", "en-AU", "en-CA", "en-GB",
            "en-IE", "en-IN", "en-US", "es-ES", "es-MX", "fi-FI", "fr-CA", "fr-CH", "fr-FR", "he-IL", "hi-IN", "hr-HR", "hu-HU",
            "id-ID", "it-IT", "ja-JP", "ko-KR", "ms-MY", "nb-NO", "nl-BE", "nl-NL", "pl-PL", "pt-BR", "pt-PT", "ro-RO", "ru-RU",
            "sk-SK", "sl-SI", "sv-SE", "ta-IN", "th-TH", "tr-TR", "vi-VN", "zh-CN", "zh-HK", "zh-TW"};

    private final Binder binder = new Binder(DESCRIPTOR);

    HostTextToSpeech() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    // ---- The service: what TextToSpeechManagerService does for each TextToSpeech.

    /** Binds the engine; its answers come later, on the main thread (the interface is oneway). */
    @Override
    public void createSession(final String engine, final ITextToSpeechSessionCallback callback) {
        if (callback == null) {
            return;
        }
        if (engine == null) {
            HostActivityLauncher.post(new Runnable() {
                @Override public void run() {
                    error(callback, "Engine cannot be null");
                }
            });
            return;
        }
        if (PACKAGE.equals(engine)) {
            refresh(true);
        }
        HostActivityLauncher.post(new Runnable() {
            @Override public void run() {
                Session session = new Session(callback);
                Intent intent = new Intent(Engine.INTENT_ACTION_TTS_SERVICE).setPackage(engine);
                if (HostServiceRecords.bind(intent, null, session, Context.BIND_AUTO_CREATE) != 1) {
                    HostLog.record("tts.session failed " + engine);
                    error(callback, "Failed to bind the engine");
                }
            }
        });
    }

    private static void error(ITextToSpeechSessionCallback callback, String message) {
        try {
            callback.onError(message);
        } catch (RemoteException e) {
            HostLog.record("tts.session " + e);
        }
    }

    /** One TextToSpeech's connection to the engine. */
    private static final class Session extends IServiceConnection.Stub {
        private final ITextToSpeechSessionCallback callback;

        Session(ITextToSpeechSessionCallback callback) {
            this.callback = callback;
        }

        @Override
        public void connected(ComponentName name, final IBinder service, final boolean dead) {
            HostActivityLauncher.post(new Runnable() {
                @Override public void run() {
                    try {
                        if (dead || service == null) {
                            callback.onDisconnected();
                            return;
                        }
                        callback.onConnected(new ITextToSpeechSession.Stub() {
                            @Override public void disconnect() {
                                HostServiceRecords.unbind(Session.this);
                            }
                        }, service);
                    } catch (RemoteException e) {
                        HostLog.record("tts.session " + e);
                    }
                }
            });
        }
    }

    // ---- The package, for PackageManager.

    static String label() {
        String language = Locale.getDefault().getLanguage();
        return "iw".equals(language) || "he".equals(language) ? "הקולות של Windows"
                : "fr".equals(language) ? "Voix de Windows" : "Windows voices";
    }

    static ApplicationInfo applicationInfo() {
        ApplicationInfo app = new ApplicationInfo();
        app.packageName = PACKAGE;
        app.processName = PACKAGE;
        app.uid = UID;
        app.enabled = true;
        app.flags = ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_INSTALLED;
        app.nonLocalizedLabel = label();
        app.targetSdkVersion = Build.VERSION.SDK_INT;
        app.sourceDir = "/system/app/AndroDosTts/AndroDosTts.apk";  // a name only
        app.publicSourceDir = app.sourceDir;
        app.dataDir = "/data/user/0/" + PACKAGE;
        return app;
    }

    static ServiceInfo serviceInfo() {
        ServiceInfo info = new ServiceInfo();
        info.packageName = PACKAGE;
        info.name = HostTextToSpeechService.class.getName();
        info.processName = PACKAGE;
        info.applicationInfo = applicationInfo();
        info.exported = true;
        info.enabled = true;
        return info;
    }

    static PackageInfo packageInfo(long flags) {
        PackageInfo info = new PackageInfo();
        info.packageName = PACKAGE;
        info.versionName = "1.0";
        info.setLongVersionCode(1);
        info.applicationInfo = applicationInfo();
        if ((flags & PackageManager.GET_SERVICES) != 0) {
            info.services = new ServiceInfo[] {serviceInfo()};
        }
        return info;
    }

    static int uid() {
        return UID;
    }

    static boolean is(ComponentName component) {
        return component != null && PACKAGE.equals(component.getPackageName())
                && HostTextToSpeechService.class.getName().equals(component.getClassName());
    }

    /** The engine's service, when the intent is for it; else null. */
    static ResolveInfo resolveService(Intent intent) {
        boolean ours = intent != null && (intent.getComponent() != null ? is(intent.getComponent())
                : Engine.INTENT_ACTION_TTS_SERVICE.equals(intent.getAction()) && to(intent, PACKAGE));
        if (!ours) {
            return null;
        }
        ResolveInfo resolved = new ResolveInfo();
        resolved.serviceInfo = serviceInfo();
        resolved.match = 0x00108000;
        resolved.isDefault = true;
        resolved.nonLocalizedLabel = label();
        return resolved;
    }

    /**
     * What the original ActivityThread creates for the engine's service: the
     * class is the host's, in the app's process and with its context, as the
     * package has no APK.
     */
    static ServiceInfo hosted(ServiceInfo info) {
        if (!PACKAGE.equals(info.packageName)) {
            return info;
        }
        ServiceInfo own = new ServiceInfo(info);
        own.applicationInfo = HostActivityLauncher.applicationInfo();
        own.packageName = own.applicationInfo.packageName;
        own.processName = own.applicationInfo.processName;
        return own;
    }

    // ---- Intents: the engine's check of its data, and the settings of a phone.

    /** ACTION_CHECK_TTS_DATA, which {@link #checked} answers. */
    static boolean checks(Intent intent) {
        return Engine.ACTION_CHECK_TTS_DATA.equals(intent.getAction()) && to(intent, PACKAGE);
    }

    /** Whether Windows' page for voices is what the intent asks for. */
    static boolean settings(Intent intent) {
        return Engine.ACTION_INSTALL_TTS_DATA.equals(intent.getAction()) && to(intent, PACKAGE)
                || TTS_SETTINGS.equals(intent.getAction()) && to(intent, "com.android.settings");
    }

    private static boolean to(Intent intent, String packageName) {
        return intent.getPackage() == null || packageName.equals(intent.getPackage());
    }

    /** The result of ACTION_CHECK_TTS_DATA; waits for the voices (not on the main thread). */
    static Object[] checked() {
        TreeSet<String> available = new TreeSet<>();
        for (Known voice : voices()) {
            available.add(iso(voice.locale));
        }
        TreeSet<String> missing = new TreeSet<>();
        for (String tag : WINDOWS_LANGUAGES) {
            String name = iso(Locale.forLanguageTag(tag));
            if (!available.contains(name)) {
                missing.add(name);
            }
        }
        Intent data = new Intent();
        data.putStringArrayListExtra(Engine.EXTRA_AVAILABLE_VOICES, new ArrayList<>(available));
        data.putStringArrayListExtra(Engine.EXTRA_UNAVAILABLE_VOICES, new ArrayList<>(missing));
        return new Object[] {available.isEmpty() ? Engine.CHECK_VOICE_DATA_FAIL : Engine.CHECK_VOICE_DATA_PASS, data};
    }

    /** eng-USA, as the check names a language. */
    private static String iso(Locale locale) {
        String country = country(locale);
        return language(locale) + (country.isEmpty() ? "" : "-" + country);
    }

    // ---- The PC's voices.

    /** A voice of the PC. */
    static final class Known {
        final int number;  // what the engine knows it by
        final Locale locale;
        final Voice voice;

        Known(int number, Locale locale, Voice voice) {
            this.number = number;
            this.locale = locale;
            this.voice = voice;
        }
    }

    private static final long FRESH = 3_000;
    private static final long LONGEST_WAIT = 10_000;
    private static final Object LOCK = new Object();
    private static List<Known> known;  // null until the engine answered once
    private static String told = "";
    private static boolean reading;
    private static long read;
    private static HostChannel channel;
    private static boolean tried;

    /** The engine's pipes for speech, or null when it has none (then there is no voice). */
    private static synchronized HostChannel channel() {
        if (!tried) {
            channel = HostChannel.open("speech open");
            tried = true;
        }
        return channel;
    }

    /** Asks for the voices again, off this thread, when the last answer is old. */
    private static void refresh(boolean now) {
        synchronized (LOCK) {
            if (reading || !now && known != null && SystemClock.elapsedRealtime() - read < FRESH) {
                return;
            }
            reading = true;
        }
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                String answer = "";
                List<Known> list = Collections.emptyList();
                try {
                    HostChannel engine = channel();
                    answer = engine == null ? "" : engine.exchange(HostChannel.bytes("voices"));
                    list = parse(answer);
                } catch (RuntimeException e) {
                    HostLog.record("tts.voices " + e);
                }
                boolean changed;
                synchronized (LOCK) {
                    changed = known != null && !answer.equals(told);
                    known = list;
                    told = answer;
                    read = SystemClock.elapsedRealtime();
                    reading = false;
                    LOCK.notifyAll();
                }
                HostLog.record("tts.voices " + list.size() + (changed ? " changed" : ""));
                if (changed) {
                    // The user added a voice, or removed one: as when an engine
                    // is changed, which apps that show languages listen to.
                    Context context = ActivityThread.currentApplication();
                    if (context != null) {
                        context.getContentResolver().notifyChange(Settings.Secure.getUriFor(Settings.Secure.TTS_DEFAULT_SYNTH), null);
                    }
                }
            }
        }, "AndroDos voices");
        thread.setDaemon(true);
        thread.start();
    }

    /** "voices <count>", then number, language, gender and name of each, Windows' default first. */
    private static List<Known> parse(String answer) {
        List<Known> list = new ArrayList<>();
        TreeSet<String> names = new TreeSet<>();
        String[] lines = answer.split("\n");
        for (int i = 1; i < lines.length && lines[0].startsWith("voices "); i++) {
            String[] parts = lines[i].split("\t");
            Locale locale = parts.length == 4 ? Locale.forLanguageTag(parts[1]) : Locale.ROOT;
            if (language(locale).isEmpty()) {
                continue;
            }
            // The same in every run, as apps keep the name of the voice the user chose.
            String base = parts[1].toLowerCase(Locale.ROOT) + "-"
                    + parts[3].toLowerCase(Locale.ROOT).replaceAll("[^\\p{L}\\p{N}]+", "-").replaceAll("^-|-$", "");
            String name = base;
            for (int n = 2; !names.add(name); n++) {
                name = base + "-" + n;
            }
            list.add(new Known(Integer.parseInt(parts[0]), locale,
                    new Voice(name, locale, Voice.QUALITY_NORMAL, Voice.LATENCY_NORMAL, false, Collections.<String>emptySet())));
        }
        return list;
    }

    /**
     * The voices. The main thread waits only for the first answer, and is told
     * of a change by the next one; others wait for one that is under way.
     */
    static List<Known> voices() {
        refresh(false);
        long end = SystemClock.elapsedRealtime() + LONGEST_WAIT;
        synchronized (LOCK) {
            while (known == null || reading && Looper.myLooper() != Looper.getMainLooper()) {
                long left = end - SystemClock.elapsedRealtime();
                if (left <= 0) {
                    break;
                }
                try {
                    LOCK.wait(left);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    break;
                }
            }
            return known == null ? Collections.<Known>emptyList() : known;
        }
    }

    /** Whether {@link #voices} would answer at once. */
    static boolean ready() {
        synchronized (LOCK) {
            return known != null;
        }
    }

    // ---- Languages, as TextToSpeechService gives them: ISO 639-2 and ISO 3166 codes of three letters.

    private static String language(Locale locale) {
        try {
            return same(locale.getISO3Language());
        } catch (MissingResourceException e) {
            return "";
        }
    }

    private static String country(Locale locale) {
        try {
            return locale.getISO3Country();
        } catch (MissingResourceException e) {
            return "";
        }
    }

    /** Norwegian is one of its two written languages. */
    private static String same(String language) {
        return "nor".equals(language) || "nno".equals(language) ? "nob" : language;
    }

    /** What fits of a language with this voice: LANG_NOT_SUPPORTED when nothing does. */
    private static int match(Locale voice, String language, String country) {
        // Windows calls Cantonese the Chinese of Hong Kong.
        boolean cantonese = "yue".equals(language) && "zho".equals(language(voice)) && "HKG".equals(country(voice));
        if (!cantonese && !language(voice).equals(same(language))) {
            return TextToSpeech.LANG_NOT_SUPPORTED;
        }
        return country != null && !country.isEmpty() && country.equals(country(voice))
                ? TextToSpeech.LANG_COUNTRY_AVAILABLE : TextToSpeech.LANG_AVAILABLE;
    }

    /** The best voice for a language, Windows' default before others; null without one. */
    static Known find(String language, String country) {
        Known best = null;
        int fits = TextToSpeech.LANG_NOT_SUPPORTED;
        for (Known voice : language == null || language.isEmpty() ? Collections.<Known>emptyList() : voices()) {
            int match = match(voice.locale, language, country);
            if (match > fits) {
                best = voice;
                fits = match;
            }
        }
        return best;
    }

    static Known find(String name) {
        for (Known voice : name == null || name.isEmpty() ? Collections.<Known>emptyList() : voices()) {
            if (voice.voice.getName().equals(name)) {
                return voice;
            }
        }
        return null;
    }

    /**
     * TextToSpeech.isLanguageAvailable: LANG_MISSING_DATA for a language the
     * user can add in Windows' settings, LANG_NOT_SUPPORTED for the rest.
     */
    static int available(String language, String country) {
        Known voice = find(language, country);
        if (voice != null) {
            return match(voice.locale, language, country);
        }
        for (String tag : WINDOWS_LANGUAGES) {
            if (language != null && match(Locale.forLanguageTag(tag), language, country) != TextToSpeech.LANG_NOT_SUPPORTED) {
                return TextToSpeech.LANG_MISSING_DATA;
            }
        }
        return TextToSpeech.LANG_NOT_SUPPORTED;
    }

    // ---- Sound.

    /** What a voice says. */
    static final class Sound {
        int rate;
        int channels;
        int[] words;  // start and end in the text and the first frame, for each word
        byte[] bytes;
        int offset;   // where the 16-bit samples begin
    }

    /** Never logged: the text is the user's. Null when Windows could not say it, or it is too long for one answer. */
    static Sound say(Known voice, String text, int rate, int pitch) {
        HostChannel engine = channel();
        byte[] answer = engine == null ? null : engine.exchangeBytes(HostChannel.bytes("say " + voice.number + " "
                + Math.max(10, Math.min(1000, rate)) + " " + Math.max(10, Math.min(1000, pitch)) + "\n" + text));
        int[] at = {0};
        String[] head = line(answer, at).split(" ");
        if (head.length != 4 || !"audio".equals(head[0])) {
            return null;
        }
        Sound sound = new Sound();
        sound.rate = Integer.parseInt(head[1]);
        sound.channels = Integer.parseInt(head[2]);
        sound.words = new int[3 * Integer.parseInt(head[3])];
        for (int i = 0; i < sound.words.length; i += 3) {
            String[] word = line(answer, at).split(" ");
            for (int j = 0; j < 3; j++) {
                sound.words[i + j] = Integer.parseInt(word[j]);
            }
        }
        sound.bytes = answer;
        sound.offset = at[0];
        return sound;
    }

    private static String line(byte[] bytes, int[] at) {
        int start = at[0];
        int end = start;
        while (bytes != null && end < bytes.length && bytes[end] != '\n') {
            end++;
        }
        at[0] = end + 1;
        return bytes == null || end >= bytes.length ? "" : new String(bytes, start, end - start, StandardCharsets.US_ASCII);
    }
}
