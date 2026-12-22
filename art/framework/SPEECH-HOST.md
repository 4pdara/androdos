# Text to speech with Windows' voices (22 December 2026)

`android.speech.tts.TextToSpeech` in every app, over the voices Windows has.
Before this there was no engine: Organic Maps greyed its voice instructions out
and said that no speech synthesis was found (the owner's beta 7 test). Written
without a Windows machine; see "Evidence".

## Parts

| Part | Where |
| --- | --- |
| Broker outside the AppContainer | `engine/src/speech.{h,cpp}`, opened by `speech open` of `desktop_request.cpp` |
| Windows' voices | `engine/src/speech_windows.cpp` |
| Messages, WAV reading, the test source | `engine/src/speech_text.{h,cpp}` (portable, `engine/tests/speech_tests.cpp`) |
| `texttospeech` service, the engine's package, intents | `HostTextToSpeech.java` |
| The engine | `HostTextToSpeechService.java`, a `TextToSpeechService` |
| Gate | `scripts/speech-windows-tests.py`, `samples/art-apps/Speech.java` |

Android's own classes do the rest unchanged: `TextToSpeech`, the queue and
stopping of `TextToSpeechService`, playback through `AudioTrack`, and the WAV
files of `synthesizeToFile`. The service runs in the app's own process, created
by the original `ActivityThread`. No new native methods: the messages go through
the pipes of `HostChannel`, as the clipboard's do.

## Why a broker

`Windows.Media.SpeechSynthesis` needs no package identity by Microsoft's
documentation, but nothing found says that it works in an AppContainer without a
package. The engine's process already uses C++/WinRT without a package
(notifications, location), SAPI 5 works there as in any desktop program, and
Windows' speech libraries stay out of a process that runs an app's native code.
Synthesis inside the container was **not tried**, so this is not a claim that it
fails.

## The engine

- `voices` answers with each voice's number, language, gender and name, Windows'
  default voice first. `say <voice> <rate> <pitch>` and a text answers with
  16-bit PCM and the place of each word, or `long` or `failed`. At most 4000
  characters in, 12 MiB of sound out, 60 seconds of work. The app gets sound
  and plays it itself, so volume, focus and usage stay Android's.
- The text is data from an app: it goes to Windows as plain text, never as SSML.
- **SAPI 5** voices are listed only for languages without one of Windows' own
  voices. They have no pitch and no word positions here.
- The text and the sound are in memory only. The log has counts:
  `ANDRODOS_SPEECH voices windows=<n> sapi=<n>` and
  `ANDRODOS_SPEECH end said=<n> failed=<n>`.
- `ANDRODOS_SPEECH_TEST` in the engine's own environment: `1` gives two voices
  (English and Hebrew) whose words are tones of a known length, `off` a PC
  without any voice. The manager never sets it.

## The app

- One engine, `com.androdos.tts`, "Windows voices" ("הקולות של Windows"), a
  system package. `tts_default_synth` names it; rate and pitch are 100.
- A language with a voice is available. One that Windows offers a voice for, but
  this PC does not have, is `LANG_MISSING_DATA`; any other is
  `LANG_NOT_SUPPORTED`. `he` and `iw` are one language. The list of what Windows
  offers is Microsoft's published one, kept in `HostTextToSpeech`.
- The list of voices is asked for again after 3 seconds, so a voice added in
  Windows is there without a restart; apps that observe `tts_default_synth` are
  told.
- `ACTION_CHECK_TTS_DATA` answers with the languages that are there and those
  that could be. `ACTION_INSTALL_TTS_DATA` and `com.android.settings.TTS_SETTINGS`
  open Windows' speech page (`settings speech`): the engine asks the user first,
  and the address is fixed in the engine.
- A long text is made in parts of whole sentences, so it starts early.

## Gaps

- `stop()` is silent at once, but the part Windows works on is finished and then
  dropped; the next text waits for it.
- `TtsSpan` and other marks in a text are not used, and earcons are the app's
  own files, as on Android.
- Only voices Windows lists to programs are there. Narrator's "natural" voices
  are probably not among them (not checked).
- WebView's `speechSynthesis` was not looked at.

## Evidence

| Checked | How |
| --- | --- |
| Messages, limits, WAV reading, test source | `speech_tests.cpp` on Linux, also with ASan and UBSan |
| All checks of `Speech.java` with the test source and without voices | under Wine with the original framework, by hand, with the same broker code. The sound reached the audio engine's capture sink, not a loudspeaker |
| `speech_windows.cpp` | compiled (Clang, Windows SDK 26100 headers). Under Wine 9 it answers "no voice" without failing, because Wine does not implement Windows' voices |

Under Wine there is no AppContainer. **Not proven yet:** the MSVC build, any real
voice of Windows (OneCore or SAPI), sound from a loudspeaker, Windows' settings
page, and Organic Maps itself.

The speech gate reads from the registry which voices the Windows has. With one,
an app must speak with it; without any, the run says `windows_voices_proven:
false` and has proven only the behaviour without voices and the test source.
`--need-voices` makes that a failure. Which voices GitHub's Windows Server
images have is not known here; the first run's report tells.
