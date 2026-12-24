// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.media.AudioAttributes;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.speech.tts.TextToSpeech;
import android.speech.tts.UtteranceProgressListener;
import android.speech.tts.Voice;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Text to speech (art/framework/SPEECH-HOST.md) as apps use it.
 * scripts/speech-windows-tests.py writes what the PC has into files/speech:
 * "voices" for Windows' own, "test" for the engine's test source
 * (ANDRODOS_SPEECH_TEST=1: two voices, a known tone for each word), "none" for
 * no voice at all, and answers the question before Windows' settings open.
 */
final class Speech {
    static final int CHECK_DATA = 90;  // no code of another part of the fixture (Sounds has 60 to 66)
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static final String SENTENCE = "In two hundred metres, turn left onto the main road.";
    private static final int WORDS = 10;

    private static Activity activity;
    private static String mode;
    private static TextToSpeech tts;
    private static Locale chosen;  // a language there is a voice for
    private static final List<String> events = new ArrayList<>();
    private static CountDownLatch checked;
    private static int checkResult;
    private static Intent checkData;

    private Speech() {}

    private interface Check {
        /** null when right, else what was wrong. */
        String run() throws Exception;
    }

    private static void check(String name, Check check) {
        String result;
        try {
            result = check.run();
        } catch (Throwable e) {
            result = String.valueOf(e);
        }
        AppsActivity.record(activity, name, result == null ? "ok" : result);
    }

    static void start(Activity in, String kind) {
        activity = in;
        mode = kind.trim();
        TextView view = new TextView(in);
        view.setText("Speech");
        in.setContentView(view);
        Thread thread = new Thread(new Runnable() {
            @Override public void run() {
                try {
                    all();
                } catch (Throwable e) {
                    AppsActivity.record(activity, "speech_failure", String.valueOf(e));
                }
                AppsActivity.record(activity, "speech_end", "1");
            }
        }, "speech");
        thread.start();
    }

    private static final UtteranceProgressListener listener = new UtteranceProgressListener() {
        private void add(String event) {
            synchronized (events) {
                events.add(event);
                events.notifyAll();
            }
        }
        @Override public void onStart(String id) { add("start " + id); }
        @Override public void onDone(String id) { add("done " + id); }
        @Override public void onError(String id) { add("error " + id); }
        @Override public void onError(String id, int code) { add("error " + id + " " + code); }
        @Override public void onStop(String id, boolean interrupted) { add("stop " + id + " " + interrupted); }
        @Override public void onRangeStart(String id, int start, int end, int frame) { add("range " + id + " " + start + " " + end); }
    };

    /** Whether an event that starts so came; waits for it. */
    private static boolean await(String event, int seconds) throws InterruptedException {
        long end = SystemClock.elapsedRealtime() + seconds * 1000L;
        synchronized (events) {
            for (;;) {
                for (String each : events) {
                    if (each.equals(event) || each.startsWith(event + " ")) {
                        return true;
                    }
                }
                long left = end - SystemClock.elapsedRealtime();
                if (left <= 0) {
                    return false;
                }
                events.wait(left);
            }
        }
    }

    /** The events so far without the words', and none from now on. */
    private static String events() {
        synchronized (events) {
            List<String> seen = new ArrayList<>();
            for (String each : events) {
                if (!each.startsWith("range ")) {
                    seen.add(each);
                }
            }
            events.clear();
            return seen.toString();
        }
    }

    private static TextToSpeech open(String engine) throws Exception {
        final CountDownLatch ready = new CountDownLatch(1);
        final int[] status = {99};
        final boolean[] onMain = {false};
        final TextToSpeech[] made = new TextToSpeech[1];
        TextToSpeech.OnInitListener listen = new TextToSpeech.OnInitListener() {
            @Override public void onInit(int result) {
                status[0] = result;
                onMain[0] = Looper.myLooper() == Looper.getMainLooper();
                ready.countDown();
            }
        };
        made[0] = engine == null ? new TextToSpeech(activity, listen) : new TextToSpeech(activity, listen, engine);
        if (!ready.await(60, TimeUnit.SECONDS) || status[0] != TextToSpeech.SUCCESS || !onMain[0]) {
            throw new IllegalStateException("onInit " + status[0] + " on the main thread " + onMain[0]);
        }
        return made[0];
    }

    /** Whether two locales are one language: Hebrew has two names. */
    private static boolean same(Locale a, Locale b) {
        return a.getISO3Language().equals(b.getISO3Language());
    }

    private static void all() throws Exception {
        final PackageManager packages = activity.getPackageManager();
        check("speech_engine", new Check() {
            @Override public String run() throws Exception {
                List<ResolveInfo> services = packages.queryIntentServices(new Intent(TextToSpeech.Engine.INTENT_ACTION_TTS_SERVICE), PackageManager.MATCH_DEFAULT_ONLY);
                if (services.size() != 1) {
                    return services.size() + " services";
                }
                String name = services.get(0).serviceInfo.packageName;
                ApplicationInfo app = packages.getApplicationInfo(name, 0);
                if (packages.getPackageInfo(name, 0).versionName == null || (app.flags & ApplicationInfo.FLAG_SYSTEM) == 0 || app.loadLabel(packages).length() == 0) {
                    return "the package " + name;
                }
                String kept = Settings.Secure.getString(activity.getContentResolver(), Settings.Secure.TTS_DEFAULT_SYNTH);
                int rate = Settings.Secure.getInt(activity.getContentResolver(), Settings.Secure.TTS_DEFAULT_RATE)
                        + Settings.Secure.getInt(activity.getContentResolver(), Settings.Secure.TTS_DEFAULT_PITCH);
                return name.equals(kept) && rate == 200 ? null : "settings " + kept + " " + rate;
            }
        });
        check("speech_init", new Check() {
            @Override public String run() throws Exception {
                tts = open(null);
                tts.setOnUtteranceProgressListener(listener);
                List<TextToSpeech.EngineInfo> engines = tts.getEngines();
                return engines.size() == 1 && engines.get(0).name.equals(tts.getDefaultEngine()) && engines.get(0).label.length() > 0
                        && !engines.get(0).label.equals(engines.get(0).name) ? null : "engines " + engines + " default " + tts.getDefaultEngine();
            }
        });
        if (tts == null) {
            return;
        }
        final boolean none = mode.equals("none");
        check("speech_voices", new Check() {
            @Override public String run() {
                Set<Voice> voices = tts.getVoices();
                TreeSet<String> names = new TreeSet<>();
                for (Voice voice : voices) {
                    names.add(voice.getLocale().toLanguageTag() + ":" + voice.getName());
                    if (tts.isLanguageAvailable(voice.getLocale()) < TextToSpeech.LANG_COUNTRY_AVAILABLE || voice.isNetworkConnectionRequired()) {
                        return "not there: " + voice;
                    }
                    if (chosen == null || same(voice.getLocale(), Locale.US)) {
                        chosen = same(voice.getLocale(), Locale.US) && tts.isLanguageAvailable(Locale.US) == TextToSpeech.LANG_COUNTRY_AVAILABLE
                                ? Locale.US : voice.getLocale();
                    }
                }
                AppsActivity.record(activity, "speech_names", names.toString());
                return voices.isEmpty() == none && tts.getAvailableLanguages().isEmpty() == none && names.size() == voices.size() ? null : voices.size() + " voices";
            }
        });
        check("speech_languages", new Check() {
            @Override public String run() {
                if (tts.isLanguageAvailable(new Locale("he", "IL")) != tts.isLanguageAvailable(new Locale("iw", "IL"))) {
                    return "he and iw";
                }
                if (tts.isLanguageAvailable(new Locale("eo")) != TextToSpeech.LANG_NOT_SUPPORTED || tts.setLanguage(new Locale("eo")) != TextToSpeech.LANG_NOT_SUPPORTED) {
                    return "Esperanto " + tts.isLanguageAvailable(new Locale("eo"));
                }
                String missing = "";
                for (Locale each : new Locale[] {new Locale("he", "IL"), Locale.GERMANY, Locale.JAPAN, new Locale("sk", "SK"), Locale.US}) {
                    boolean there = false;
                    for (Locale have : tts.getAvailableLanguages()) {
                        there |= same(have, each);
                    }
                    int answer = tts.isLanguageAvailable(each);
                    if (there != answer >= TextToSpeech.LANG_AVAILABLE || !there && (answer != TextToSpeech.LANG_MISSING_DATA || tts.setLanguage(each) != answer)) {
                        return each + " " + answer;
                    }
                    missing += there ? "" : each + " ";
                }
                AppsActivity.record(activity, "speech_missing", missing);
                return missing.isEmpty() ? "no language is missing" : null;
            }
        });
        check("speech_check_data", new Check() {
            @Override public String run() throws Exception {
                return data();
            }
        });
        if (none || chosen == null) {
            check("speech_no_voice", new Check() {
                @Override public String run() throws Exception {
                    if (tts.getVoice() != null || tts.getDefaultVoice() != null || tts.setLanguage(Locale.US) != TextToSpeech.LANG_MISSING_DATA) {
                        return "a voice " + tts.getVoice() + " " + tts.getDefaultVoice();
                    }
                    int queued = tts.speak(SENTENCE, TextToSpeech.QUEUE_ADD, null, "none");
                    if (queued != TextToSpeech.SUCCESS || !await("error none", 30)) {
                        return "speak " + queued + " " + events();
                    }
                    String seen = events();
                    File file = new File(activity.getFilesDir(), "none.wav");
                    tts.synthesizeToFile(SENTENCE, new Bundle(), file, "file");
                    boolean told = await("error file", 30);
                    seen += events();
                    for (int i = 0; i < 100 && tts.isSpeaking(); i++) {  // until the service put it away
                        Thread.sleep(20);
                    }
                    return told && !seen.contains("start") && !seen.contains("done") && !tts.isSpeaking() ? null : seen + " speaking " + tts.isSpeaking();
                }
            });
        } else {
            sound();
        }
        check("speech_shutdown", new Check() {
            @Override public String run() throws Exception {
                TextToSpeech second = open(tts.getDefaultEngine());
                second.shutdown();
                if (second.speak("x", TextToSpeech.QUEUE_ADD, null, "x") != TextToSpeech.ERROR) {
                    return "it speaks after its end";
                }
                int still = tts.speak("x", TextToSpeech.QUEUE_FLUSH, null, "x");
                tts.shutdown();
                return still == TextToSpeech.SUCCESS ? null : "the other ended with it";
            }
        });
        check("speech_settings", new Check() {
            @Override public String run() {
                for (String action : new String[] {"com.android.settings.TTS_SETTINGS", TextToSpeech.Engine.ACTION_INSTALL_TTS_DATA}) {
                    if (packages.resolveActivity(new Intent(action), PackageManager.MATCH_DEFAULT_ONLY) == null || new Intent(action).resolveActivity(packages) == null) {
                        return action;
                    }
                }
                AppsActivity.record(activity, "speech_settings_asked", "1");
                main.post(new Runnable() {
                    @Override public void run() {  // the script answers the question
                        activity.startActivity(new Intent("com.android.settings.TTS_SETTINGS").setFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                    }
                });
                return null;
            }
        });
    }

    private static String data() throws Exception {
        checked = new CountDownLatch(1);
        main.post(new Runnable() {
            @Override public void run() {
                Intent intent = new Intent(TextToSpeech.Engine.ACTION_CHECK_TTS_DATA);
                if (tts.getDefaultEngine() != null) {
                    intent.setPackage(tts.getDefaultEngine());  // as many apps do
                }
                activity.startActivityForResult(intent, CHECK_DATA);
            }
        });
        if (!checked.await(30, TimeUnit.SECONDS) || checkData == null) {
            return "no answer";
        }
        List<String> available = checkData.getStringArrayListExtra(TextToSpeech.Engine.EXTRA_AVAILABLE_VOICES);
        List<String> missing = checkData.getStringArrayListExtra(TextToSpeech.Engine.EXTRA_UNAVAILABLE_VOICES);
        boolean none = tts.getVoices().isEmpty();
        if (checkResult != (none ? TextToSpeech.Engine.CHECK_VOICE_DATA_FAIL : TextToSpeech.Engine.CHECK_VOICE_DATA_PASS) || available == null || missing == null
                || available.isEmpty() != none || missing.isEmpty() || !Collections.disjoint(available, missing)) {
            return checkResult + " " + available + " " + missing;
        }
        String english = "eng-USA";
        return available.contains(english) != missing.contains(english) ? null : english + " in " + available;
    }

    static void result(int result, Intent data) {
        checkResult = result;
        checkData = data;
        checked.countDown();
    }

    private static void sound() {
        AppsActivity.record(activity, "speech_language", chosen.toLanguageTag());
        final boolean test = mode.equals("test");
        check("speech_set_language", new Check() {
            @Override public String run() {
                int answer = tts.setLanguage(chosen);
                Voice voice = tts.getVoice();
                if (answer < TextToSpeech.LANG_AVAILABLE || voice == null || !same(voice.getLocale(), chosen) || !same(tts.getLanguage(), chosen)) {
                    return answer + " " + voice + " " + tts.getLanguage();
                }
                for (Voice each : tts.getVoices()) {
                    if (tts.setVoice(each) != TextToSpeech.SUCCESS || !each.equals(tts.getVoice())) {
                        return "setVoice " + each;
                    }
                }
                Voice other = new Voice("no-such-voice", chosen, 300, 300, false, null);
                return tts.setVoice(other) == TextToSpeech.ERROR && tts.setLanguage(chosen) == answer ? null : "a voice that is not there";
            }
        });
        check("speech_speak", new Check() {
            @Override public String run() throws Exception {
                tts.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build());
                Bundle params = new Bundle();
                params.putFloat(TextToSpeech.Engine.KEY_PARAM_VOLUME, 0.8f);
                if (tts.speak(SENTENCE, TextToSpeech.QUEUE_FLUSH, params, "one") != TextToSpeech.SUCCESS || !await("start one", 30)) {
                    return "not started " + events();
                }
                long started = SystemClock.elapsedRealtime();
                boolean speaking = tts.isSpeaking();
                boolean done = await("done one", 60);
                long took = SystemClock.elapsedRealtime() - started;
                int words = 0;
                String wrong = "";
                synchronized (events) {
                    for (String each : events) {
                        if (each.startsWith("range ")) {
                            String[] parts = each.split(" ");
                            int start = Integer.parseInt(parts[2]);
                            int end = Integer.parseInt(parts[3]);
                            words++;
                            if (start < 0 || end <= start || end > SENTENCE.length() || SENTENCE.substring(start, end).indexOf(' ') >= 0) {
                                wrong = each;
                            }
                        }
                    }
                }
                String seen = events();
                AppsActivity.record(activity, "speech_spoken", took + " ms, " + words + " words");
                if (!done || !speaking || !seen.equals("[start one, done one]") || !wrong.isEmpty()) {
                    return seen + " speaking " + speaking + " " + wrong;
                }
                if (test && (words != WORDS || took < 2000 || took > 5000)) {
                    return "the test source: " + words + " words, " + took + " ms";
                }
                return took >= 1000 && took <= 20000 ? null : took + " ms";
            }
        });
        check("speech_queue", new Check() {
            @Override public String run() throws Exception {
                long before = SystemClock.elapsedRealtime();
                tts.speak("One", TextToSpeech.QUEUE_FLUSH, null, "a");
                tts.playSilentUtterance(700, TextToSpeech.QUEUE_ADD, "silence");
                tts.speak("Two", TextToSpeech.QUEUE_ADD, null, "b");
                boolean done = await("done b", 60);
                long took = SystemClock.elapsedRealtime() - before;
                String seen = events();
                return done && took > 900 && seen.equals("[start a, done a, start silence, done silence, start b, done b]") ? null : took + " ms " + seen;
            }
        });
        check("speech_stop", new Check() {
            @Override public String run() throws Exception {
                StringBuilder text = new StringBuilder();
                for (int i = 0; i < 25; i++) {
                    text.append(SENTENCE).append(' ');
                }
                tts.speak(text, TextToSpeech.QUEUE_FLUSH, null, "long");
                tts.speak("never", TextToSpeech.QUEUE_ADD, null, "after");
                if (!await("start long", 30)) {
                    return "not started " + events();
                }
                Thread.sleep(1200);
                long before = SystemClock.elapsedRealtime();
                tts.stop();
                boolean stopped = await("stop long", 10) && await("stop after", 10);
                while (tts.isSpeaking() && SystemClock.elapsedRealtime() - before < 5000) {
                    Thread.sleep(20);
                }
                long took = SystemClock.elapsedRealtime() - before;
                AppsActivity.record(activity, "speech_stopped", took + " ms");
                Thread.sleep(500);
                String seen = events();
                if (!stopped || took > 2000 || !seen.contains("stop long true") || !seen.contains("stop after false") || seen.contains("done") || seen.contains("start after")) {
                    return took + " ms " + seen;
                }
                // The next one takes its place, as a new instruction does.
                tts.speak(text, TextToSpeech.QUEUE_ADD, null, "long");
                if (!await("start long", 30)) {
                    return "not started again " + events();
                }
                tts.speak("Now", TextToSpeech.QUEUE_FLUSH, null, "now");
                boolean done = await("done now", 30);
                seen = events();
                return done && seen.equals("[start long, stop long true, start now, done now]") ? null : seen;
            }
        });
        check("speech_file", new Check() {
            @Override public String run() throws Exception {
                double[] plain = file("plain", 1, 1);
                double[] fast = file("fast", 2, 1);
                double[] high = file("high", 1, 1.5f);
                AppsActivity.record(activity, "speech_seconds", String.format(Locale.ROOT, "%.2f %.2f %.2f level %.0f of %.0f Hz", plain[0], fast[0], high[0], plain[1], plain[2]));
                if (test && (plain[0] != 2.5 || fast[0] != 1.25 || Math.abs(plain[1] - 5793) > 60 || Math.abs(plain[3] - 440) > 10 || Math.abs(high[3] - 660) > 10)) {
                    return "the test source: " + plain[0] + " " + fast[0] + " " + plain[1] + " " + plain[3] + " " + high[3];
                }
                return plain[0] > 1.5 && plain[0] < 10 && fast[0] < plain[0] * 0.8 && plain[1] > 200 && fast[1] > 200 ? null : "seconds or level";
            }
        });
        check("speech_nothing", new Check() {
            @Override public String run() throws Exception {
                tts.speak("  ", TextToSpeech.QUEUE_FLUSH, null, "empty");
                boolean done = await("done empty", 30);
                char[] many = new char[TextToSpeech.getMaxSpeechInputLength() + 1];
                java.util.Arrays.fill(many, 'a');
                int refused = tts.speak(new String(many), TextToSpeech.QUEUE_ADD, null, "many");
                boolean told = await("error many", 10);
                String seen = events();
                return done && told && refused == TextToSpeech.ERROR ? null : refused + " " + seen;
            }
        });
    }

    /** Seconds, level (RMS of the loudest tenth of a second), sample rate and the frequency there. */
    private static double[] file(String name, float rate, float pitch) throws Exception {
        File file = new File(activity.getFilesDir(), "speech-" + name + ".wav");
        tts.setSpeechRate(rate);
        tts.setPitch(pitch);
        int queued = tts.synthesizeToFile(SENTENCE, new Bundle(), file, name);
        boolean done = queued == TextToSpeech.SUCCESS && await("done " + name, 60);
        String seen = events();
        tts.setSpeechRate(1);
        tts.setPitch(1);
        if (!done || !seen.equals("[start " + name + ", done " + name + "]")) {
            throw new IOException(name + " " + queued + " " + seen);
        }
        ByteBuffer wave = ByteBuffer.wrap(Files.readAllBytes(file.toPath())).order(ByteOrder.LITTLE_ENDIAN);
        file.delete();
        int channels = wave.getShort(22);
        int frequency = wave.getInt(24);
        if (wave.getInt(0) != 0x46464952 || wave.getInt(8) != 0x45564157 || wave.getShort(20) != 1 || wave.getShort(34) != 16
                || wave.getInt(4) != wave.capacity() - 8 || wave.getInt(40) != wave.capacity() - 44) {
            throw new IOException("the header of " + wave.capacity() + " bytes");
        }
        int frames = (wave.capacity() - 44) / 2 / channels;
        int window = frequency / 10;
        double level = 0;
        int crossings = 0;
        for (int start = 0; start + window <= frames; start += window / 2) {
            double sum = 0;
            int zero = 0;
            short last = 0;
            for (int i = 0; i < window; i++) {
                short value = wave.getShort(44 + 2 * channels * (start + i));
                sum += (double) value * value;
                zero += last < 0 && value > 0 ? 1 : 0;
                last = value != 0 ? value : last;
            }
            if (Math.sqrt(sum / window) > level) {
                level = Math.sqrt(sum / window);
                crossings = zero;
            }
        }
        return new double[] {frames / (double) frequency, level, frequency, crossings * 10};
    }
}
