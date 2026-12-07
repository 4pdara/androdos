# Media host: audio playback (first milestone)

Goal: an app plays audio through the original Android path to Windows audio.
First milestone: `android.media.AudioTrack` (PCM, streaming and static
buffers) and the `AudioManager` basics apps call before and while playing
(volume, focus, output properties). Compressed media (`MediaPlayer`,
`MediaCodec`, `SoundPool`) and video are later milestones; what they need is
at the end.

Status: milestone 1 passes on Windows 2022 and 2025 in run 47890267940 at
a101748 (branch `ccr-c55602af-jrd5ji-media`,
`docs/validation/windows-audio-track-2026-12-07.json`): in all three product
runs on both hosts the app's `audio.txt` is exact, the server consumed exactly
the tone (24000 frames) and the static clip (4800 frames) by SHA-256, and the
renderer received the tone unchanged. The renderer was the capture sink:
the hosted runners have no audio endpoint. Inside the AppContainer,
`ActivateAudioInterfaceAsync` answered `0x80070490` (not found, not access
denied) and the MMDevice enumerator was created (`0x0`) and found no default
endpoint (`0x80070490`), with the Windows audio service running. No audible
output is claimed yet; WASAPI initialization on a real endpoint is for the
owner's PC.

## What runs, original and host

```
app ──▶ android.media.AudioTrack / AudioManager / PlayerBase      original Java (framework.jar)
          │ natives                          │ IAudioService (Binder, in process)
          ▼                                  ▼
   android_media_AudioTrack.cpp        HostAudioService (Java)       original JNI | host service
   android_media_AudioAttributes.cpp     players, volume, focus
   android_media_AudioTrackCallback.cpp
   android_media_DeviceCallback.cpp
          │ libaudioclient's AudioTrack API (media/AudioTrack.h)
          ▼
   host AudioTrack (audio_track.cpp)                                  host (libaudioclient's role)
          │ TrackShared: ring buffer or static buffer, states, positions
          ▼
   host audio server (audio_flinger.cpp): mixer thread, 48 kHz        host (AudioFlinger's role)
          │ 16-bit stereo, 10 ms periods
          ▼
   WASAPI shared mode (default render endpoint) | capture sink        Windows
```

Original sources, pinned by commit and SHA-256 in `media-inputs.lock.json`
(fetched by `scripts/framework-native-sources.py --profile media`):

- frameworks/base 99b01a65 (the Framework's release): `core/jni`
  `android_media_AudioTrack.cpp/.h`, `android_media_AudioAttributes.cpp/.h`,
  `android_media_AudioErrors.h`, `android_media_AudioFormat.h`,
  `android_media_AudioTrackCallback.cpp/.h`, `android_media_DeviceCallback.cpp/.h`,
  `android_media_JNIUtils.h`; `media/jni` `android_media_PlaybackParams.h`,
  `android_media_VolumeShaper.h`, `android_media_MediaMetricsJNI.h`.
- frameworks/av 4b211188 (android-16.0.0_r1): libaudioclient
  `media/AudioTimestamp.h`, libaudioprocessing `media/AudioResamplerPublic.h`
  (the minimum-buffer formula uses its `sourceFramesNeededWithTimestretch`),
  libmediahelper `media/AudioParameter.h` and `AudioParameter.cpp`.
- system/media f01e84b9 (android-16.0.0_r1): `audio/include` (`system/audio.h`
  and the HAL enums: formats, channel masks, attributes, sessions).

`windows-audio-jni.patch` changes two files: the JNI table of
`android_media_AudioTrack.cpp` goes through `MAKE_JNI_NATIVE_METHOD` (54
natives; the compile-time check found `native_get_playback_params` taking an
extra `jobject` its Java declaration does not pass, removed), and
`android_media_AudioAttributes.h` includes `<memory>` (it relied on Android's
transitive includes for `std::unique_ptr`). Nothing else in the JNI changes.

Host code (`art/framework/windows`):

- `media/` stand-in headers for what the JNI includes from libaudioclient,
  libbinder, libmediametrics and AIDL: `media/AudioTrack.h` (libaudioclient's
  `AudioTrack` class, the methods the JNI calls, same signatures),
  `media/AudioSystem.h`, `media/VolumeShaper.h`, `media/MediaMetricsItem.h`,
  `binder/IMemory.h`, `MemoryBase.h`, `MemoryHeapBase.h`, `Status.h`,
  `PersistableBundle.h`, `android/media/IAudioTrackCallback.h`,
  `BnAudioTrackCallback.h`, `android/content/AttributionSourceState.h`. The
  Parcel bridge is SQLite's (`sqlite/binder/Parcel.h`).
- `audio_track.cpp`: the host `AudioTrack`. It follows libaudioclient's
  `AudioTrack.cpp`: `set()` validation (formats, channel masks, transfer
  types, offload refused), the minimum frame count (`AudioSystem.cpp`'s
  `calculateMinFrameCount` over the host output's 48 kHz, 480-frame period
  and 40 ms latency), states (`ACTIVE`, `STOPPED`, `PAUSED`, `FLUSHED`,
  `STOPPING`), `getPosition()` returning 0 once stopped or flushed (as
  `AudioTrack.cpp` does), a stopped streaming track draining what was written,
  `flush()` clearing marker and period, blocking and non-blocking `write()`,
  static buffers with `setLoop`/`setPosition`/`reload` and their
  preconditions, `getTimestamp` in `CLOCK_MONOTONIC` (the clock of
  `System.nanoTime` here), and a callback thread (libaudioclient's
  `AudioTrackThread`, attached to the VM as a daemon because the JNI's
  callback calls Java) that delivers the marker and periodic positions with
  `processAudioBuffer()`'s rules (marker once when the position passes it;
  `newPosCount = (position - newPosition) / period + 1`). The callback is held
  weakly, as libaudioclient does, so the JNI's storage is released by Java.
- `audio_flinger.cpp`: the host audio server. One mixer thread takes the
  frames of every active track, converts them to float stereo at 48 kHz
  (linear interpolation when the track's rate differs, an exact copy when it
  matches), applies the track volume, mixes, and hands 16-bit stereo to the
  renderer in 10 ms periods. A started streaming track waits until its start
  threshold (the buffer, by default) is filled, as AudioFlinger's `isReady()`;
  underruns are counted per episode.
- `audio_runtime.cpp`: registration (from `AndroDosRegisterFrameworkResources`)
  and the host subset of `android.media.AudioSystem` natives that apps reach
  without the audio service: `getPrimaryOutputSamplingRate`,
  `getPrimaryOutputFrameCount` (`AudioManager.getProperty`), `getOutputLatency`,
  `isStreamActive` (`isMusicActive`), `isStreamActiveRemotely`,
  `newAudioSessionId`, `getMasterVolume`/`getMasterMute`, `isMicrophoneMuted`,
  `checkAudioFlinger`, `getDirectPlaybackSupport` (not supported). The other
  AudioSystem natives are not registered and fail loudly.
- `HostAudioService` (`audio`): `trackPlayer` gives each player its id,
  player events and releases are recorded; stream volumes with Android 16's
  ranges and default indexes, set, adjusted, muted; ringer mode and audio mode
  normal; audio focus as a stack of this app's requests, with loss and regain
  dispatched to the original `AudioManager` focus dispatcher as
  MediaFocusControl does (a permanent loss leaves the stack).

## Why not libaudioclient itself (research)

libaudioclient's `AudioTrack.cpp` creates its track in AudioFlinger through
`IAudioFlinger::createTrack` and drives it through `IAudioTrack` and a shared
`audio_track_cblk_t`. Its Android.bp needs, besides libutils/libcutils/liblog
which the build has: native **libbinder** (the engine has none: Java's Binder
and Parcel are host implementations, `framework_binder.cpp`,
`framework_parcel.cpp`), ten AIDL C++ libraries generated by the **aidl**
compiler (`audioflinger-aidl-cpp`, `audiopolicy-aidl-cpp`,
`audioclient-types-aidl-cpp`, `av-types-aidl-cpp`, `effect-aidl-cpp`,
`shared-file-region-aidl-cpp`, `framework-permission-aidl-cpp`,
`spatializer-aidl-cpp`, `volumegroupcallback-aidl-cpp`, the
`android.media.audio.common` types), two aconfig C++ flag libraries,
libaudiofoundation, libaudioclient_aidl_conversion, libaudiomanager,
libaudiopolicy, libaudioutils, libmedia_helper, libmediametrics,
libmediautils, libnblog, libprocessgroup and libshmemcompat. Each is
buildable in principle, but together they are the native Binder stack plus a
code generator, far beyond one milestone. The smallest path that keeps the
app-facing code original is the one taken: the original Java and the
original JNI, compiled unchanged except for the table, against libaudioclient's
API implemented by the host. The step towards libaudioclient, when native
Binder exists, is to replace the host `AudioTrack` with the original one and
keep the host audio server behind `IAudioFlinger`; a nearer step is the
original `AudioTrackShared.cpp` (the client/server proxies over the control
block) between the host AudioTrack and the host server, with the futex
replaced by `WaitOnAddress`.

## Windows audio inside the AppContainer

The renderer runs in the app's process, inside its AppContainer, with no
extra capability. Rendering audio needs none on Windows (UWP apps are
AppContainers and render through WASAPI; only capture needs the
`microphone` capability). The activation is the one AppContainer apps use:
`ActivateAudioInterfaceAsync` on the default render device interface
(`DEVINTERFACE_AUDIO_RENDER`, which follows Windows' default device), and the
MMDevice enumerator (`IMMDeviceEnumerator::GetDefaultAudioEndpoint`) if that
fails. `IAudioClient::Initialize` asks for shared mode, 48 kHz 16-bit stereo,
40 ms, with `AUTOCONVERTPCM | SRC_DEFAULT_QUALITY`, so Windows' engine
converts to the device's mix format. A broker in the engine's controller
process is not needed for playback; it becomes the design if a Windows build
refuses activation from AppContainers (the proof line records every step's
HRESULT, so such a refusal is visible) or when capture (`AudioRecord`) comes,
where the broker would hold the microphone capability instead of the app.

Without an endpoint (hosted runners have no audio device; the workflow
starts the Windows audio service where the image has it), the server renders
to a **capture sink** that keeps the 48 kHz clock from `CLOCK_MONOTONIC`, so
positions, markers and blocking writes advance in real time exactly as with
a device.

## Proof lines (stderr)

- `ANDRODOS_AUDIO_OUTPUT sink=wasapi|capture rate=48000 channels=2 period=480
  buffer=… com=… activate=… enumerator=… endpoint=… initialize=… service=…`:
  the renderer chosen and the HRESULT of every activation step (`0x00000001` =
  not tried).
- `ANDRODOS_AUDIO_TRACK id=… rate=… channels=… format=… mode=stream|static
  frames=N sha256=… underruns=…`: when a track is released, the number of
  frames the server consumed from it and the SHA-256 of those bytes in order.
- `ANDRODOS_AUDIO_RENDER sink=… frames=… track_frames=M track_sha256=…`: when
  the server goes idle, the frames the renderer received in that period and
  the SHA-256 of the frames that carried track audio (16-bit stereo as handed
  to WASAPI or the sink).

## Test

`samples/art-resource/AudioProbe.java` (in every run of the fixture) writes
`audio.txt`:

- a streaming `AudioTrack` (built with `AudioTrack.Builder`, media
  attributes, 48 kHz 16-bit stereo, twice `getMinBufferSize`), marker at
  24000 frames and a 4800-frame notification period on the main looper,
  `play()`, a 0.5 s integer triangle tone written with blocking `write`
  calls; the marker, five periodic notifications on the main thread,
  `getPlaybackHeadPosition()` 24000, `getTimestamp` at 24000 within 5 s of
  `System.nanoTime()`, `isMusicActive()` true while it plays, `stop()` then
  position 0 (libaudioclient's rule), `release()`;
- audio focus: the player's `AUDIOFOCUS_GAIN`, a transient request that takes
  it (the player's listener gets `-2`, `AUDIOFOCUS_LOSS_TRANSIENT`) and is
  abandoned (the player gets `1`, `AUDIOFOCUS_GAIN`); music volume `5/15`;
  `PROPERTY_OUTPUT_SAMPLE_RATE` 48000, `PROPERTY_OUTPUT_FRAMES_PER_BUFFER` 480;
- a static `AudioTrack` (44.1 kHz mono, `MODE_STATIC`, the shared-memory path
  of the JNI, resampled to 48 kHz): no static data until written, marker at
  4800, position 4800.

`scripts/framework-windows-tests.py` (`product_run`, all three runs) requires
the exact `audio.txt` line, with the tone's and the clip's SHA-256 computed
by the test itself, and from the host's own lines: one output line, the
stream track with `frames=24000` and the tone's SHA-256, the static track
with `frames=4800` and the clip's SHA-256, and the first render period with
`track_frames=24000` and the tone's SHA-256 (the renderer got the samples
unchanged: same rate, unity volume, one track).

## Gaps (first milestone)

- No audible proof yet: hosted runners have no endpoint; the owner's PC run
  is the place to hear it and to see `sink=wasapi` with `activate=0x00000000`.
- Stream volume indexes are kept and reported but not applied to the mix
  (Windows' volume is what the user hears); no volume shapers, no time
  stretching (`setPlaybackParams` with speed or pitch other than 1 is
  refused), no aux effects, no dual-mono or audio description mixing.
- Offload, direct and compressed playback are refused (`set()` fails, as on a
  device without such outputs); `isDirectPlaybackSupported` is false.
- No audio ports or devices are listed to `AudioManager`
  (`AudioSystem.listAudioPorts` and the device natives are not served), so
  `getRoutedDevice()` is null and `setPreferredDevice` accepts only none.
- Audio focus is per app process; other Android apps and Windows apps do not
  take it. No `AudioPlaybackConfiguration` callbacks.
- `AudioRecord`, AAudio and OpenSL ES (NDK) are not served; an NDK library
  that links `libaaudio.so` or `libOpenSLES.so` is still refused at load.

## Next: MediaPlayer, MediaCodec, SoundPool, video

- **SoundPool** (`frameworks/base/media/jni/soundpool`): decodes with the NDK
  media API (`AMediaExtractor`, `AMediaCodec` from libmediandk) and plays with
  libaudioclient's `AudioTrack`, which the host now provides; it needs the
  decoders below.
- **MediaCodec / MediaExtractor**: `android_media_MediaCodec.cpp` and
  `android_media_MediaExtractor.cpp` over libstagefright's `MediaCodec`
  (CCodec) and the Codec2 software components, in process (the platform
  component store without the HIDL/AIDL service): audio `c2.android.aac`
  (libFraunhoferAAC), `mp3` (libstagefright_mp3dec), `vorbis`
  (libvorbisidec), `opus` (libopus), `flac`, `amrnb/amrwb`, `g711`, `raw`;
  video `avc` (libavc), `hevc` (libhevc), `vp8/vp9` (libvpx), `av1`
  (libgav1/dav1d), `mpeg4/h263`. Extractors from frameworks/av
  `media/extractors` (mp4, mkv, ogg, mp3, wav, flac, aac, amr, mpeg2).
  These are original C/C++ with few OS dependencies; the native Binder and
  AIDL surface is again what has to be replaced or built.
- **MediaPlayer**: `android_media_MediaPlayer.cpp` talks to `IMediaPlayerService`
  in mediaserver; the host would run NuPlayer (libmediaplayerservice) in
  process with an `AudioSink` over the host AudioTrack, so the same decoders
  serve it.
- **Video**: decoded frames go to the app's `Surface`; the host buffer queue
  (`framework_surface.cpp`) takes CPU YUV frames first (converted to RGBA),
  later D3D11 textures shared with the GPU presenter (GPU-HOST.md).
