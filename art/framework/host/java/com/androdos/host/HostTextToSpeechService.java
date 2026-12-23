// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.media.AudioFormat;
import android.speech.tts.SynthesisCallback;
import android.speech.tts.SynthesisRequest;
import android.speech.tts.TextToSpeech;
import android.speech.tts.TextToSpeechService;
import android.speech.tts.Voice;

import java.text.BreakIterator;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * The text to speech engine {@link HostTextToSpeech#PACKAGE}: the original
 * TextToSpeechService keeps the queue, plays the sound, writes the files and
 * tells the listeners; this class gives it the PC's voices and their sound
 * (art/framework/SPEECH-HOST.md). Public because ActivityThread makes it.
 */
public final class HostTextToSpeechService extends TextToSpeechService {
    /** A long text is said in parts of whole sentences, so that it starts at once and stops soon. */
    private static final int PART = 200;
    private static final int LONGEST_PART = 1000;
    private volatile String[] language = {"", "", ""};
    private volatile int stops;

    @Override
    protected int onIsLanguageAvailable(String lang, String country, String variant) {
        return HostTextToSpeech.available(lang, country);
    }

    @Override
    protected String[] onGetLanguage() {
        return language.clone();
    }

    @Override
    protected int onLoadLanguage(String lang, String country, String variant) {
        language = new String[] {lang == null ? "" : lang, country == null ? "" : country, ""};
        // The service is created on the main thread, which does not wait; nobody reads this answer.
        return HostTextToSpeech.ready() ? HostTextToSpeech.available(lang, country) : TextToSpeech.LANG_MISSING_DATA;
    }

    @Override
    public List<Voice> onGetVoices() {
        List<Voice> voices = new ArrayList<>();
        for (HostTextToSpeech.Known voice : HostTextToSpeech.voices()) {
            voices.add(voice.voice);
        }
        return voices;
    }

    @Override
    public String onGetDefaultVoiceNameFor(String lang, String country, String variant) {
        HostTextToSpeech.Known voice = HostTextToSpeech.find(lang, country);
        return voice == null ? null : voice.voice.getName();
    }

    @Override
    public int onIsValidVoiceName(String voiceName) {
        return HostTextToSpeech.find(voiceName) == null ? TextToSpeech.ERROR : TextToSpeech.SUCCESS;
    }

    @Override
    public int onLoadVoice(String voiceName) {
        HostTextToSpeech.Known voice = HostTextToSpeech.find(voiceName);
        if (voice == null) {
            return TextToSpeech.ERROR;
        }
        onLoadLanguage(voice.locale.getISO3Language(), voice.locale.getISO3Country(), "");
        return TextToSpeech.SUCCESS;
    }

    /** From another thread. The part Windows works on is still finished, and then dropped. */
    @Override
    protected void onStop() {
        stops++;
    }

    @Override
    protected void onSynthesizeText(SynthesisRequest request, SynthesisCallback callback) {
        int before = stops;
        HostTextToSpeech.Known voice = HostTextToSpeech.find(request.getVoiceName());
        if (voice == null) {
            voice = HostTextToSpeech.find(request.getLanguage(), request.getCountry());
        }
        CharSequence text = request.getCharSequenceText();
        if (voice == null || text == null) {
            fail(callback, voice == null ? TextToSpeech.ERROR_NOT_INSTALLED_YET : TextToSpeech.ERROR_INVALID_REQUEST);
            return;
        }
        long frames = 0;
        for (int[] part : parts(text.toString(), voice.locale)) {
            frames = say(voice, text.toString(), part[0], part[1], request, callback, frames, before);
            if (frames < 0) {
                return;
            }
        }
        if (!callback.hasStarted()) {  // nothing to say, which is said at once
            callback.start(16000, AudioFormat.ENCODING_PCM_16BIT, 1);
        }
        callback.done();
    }

    /** The frames so far, or -1 when it is over. */
    private long say(HostTextToSpeech.Known voice, String text, int start, int end, SynthesisRequest request, SynthesisCallback callback,
            long frames, int before) {
        if (stops != before) {
            return -1;
        }
        HostTextToSpeech.Sound sound = HostTextToSpeech.say(voice, text.substring(start, end), request.getSpeechRate(), request.getPitch());
        if (stops != before) {
            return -1;
        }
        if (sound == null) {
            if (end - start <= 100) {
                fail(callback, TextToSpeech.ERROR_SYNTHESIS);
                return -1;
            }
            // Digits and symbols can be much longer said than written.
            int middle = start + (end - start) / 2;
            if (Character.isLowSurrogate(text.charAt(middle))) {
                middle--;
            }
            frames = say(voice, text, start, middle, request, callback, frames, before);
            return frames < 0 ? frames : say(voice, text, middle, end, request, callback, frames, before);
        }
        if (!callback.hasStarted()
                && callback.start(sound.rate, AudioFormat.ENCODING_PCM_16BIT, sound.channels) != TextToSpeech.SUCCESS) {
            callback.done();
            return -1;
        }
        int frame = 2 * sound.channels;
        for (int i = 0; i < sound.words.length; i += 3) {
            callback.rangeStart((int) frames + sound.words[i + 2], start + sound.words[i], start + sound.words[i + 1]);
        }
        int most = callback.getMaxBufferSize() / frame * frame;
        for (int at = sound.offset; at < sound.bytes.length; at += most) {
            if (callback.audioAvailable(sound.bytes, at, Math.min(most, sound.bytes.length - at)) != TextToSpeech.SUCCESS) {
                // Stopped, or its own error (a full disk), which done() tells.
                // An error() here would turn a stop into an error.
                callback.done();
                return -1;
            }
        }
        return frames + (sound.bytes.length - sound.offset) / frame;
    }

    /** The listener hears of an error from done(). */
    private static void fail(SynthesisCallback callback, int code) {
        callback.error(code);
        callback.done();
    }

    /** Start and end of each part: whole sentences together, a longer one between words. */
    private static List<int[]> parts(String text, Locale locale) {
        List<int[]> parts = new ArrayList<>();
        BreakIterator sentences = BreakIterator.getSentenceInstance(locale);
        sentences.setText(text);
        int start = 0;
        for (int end = sentences.next(); end != BreakIterator.DONE; end = sentences.next()) {
            while (end - start > LONGEST_PART) {
                int cut = text.lastIndexOf(' ', start + LONGEST_PART);
                if (cut <= start) {
                    cut = start + LONGEST_PART;
                    if (Character.isLowSurrogate(text.charAt(cut))) {
                        cut--;
                    }
                }
                add(parts, text, start, cut);
                start = cut;
            }
            if (end - start >= PART || end == text.length()) {
                add(parts, text, start, end);
                start = end;
            }
        }
        return parts;
    }

    private static void add(List<int[]> parts, String text, int start, int end) {
        if (!text.substring(start, end).trim().isEmpty()) {
            parts.add(new int[] {start, end});
        }
    }
}
