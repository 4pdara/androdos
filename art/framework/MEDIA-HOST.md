# Media host: audio playback (milestone 1), audio decoding (milestone 2), video (milestone 3)

Goal: an app plays audio through the original Android path to Windows audio.
First milestone: `android.media.AudioTrack` (PCM, streaming and static
buffers) and the `AudioManager` basics apps call before and while playing
(volume, focus, output properties). Milestone 2 (below) decodes compressed
audio through `MediaExtractor`, `MediaCodec` and `SoundPool`; milestone 3
(at the end) decodes video, extracts WebM and writes with `MediaMuxer`, and
plays files with `MediaPlayer` (a required gate since the MediaPlayer step,
merged at 89550ed, at the end of milestone 3).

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
  `android_media_AudioTrack.cpp/.h`, `android_media_AudioRecord.cpp`, `android_media_AudioAttributes.cpp/.h`,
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

`windows-audio-jni.patch` changes three files: the JNI tables of
`android_media_AudioRecord.cpp` ("The microphone", below) and
`android_media_AudioTrack.cpp` go through `MAKE_JNI_NATIVE_METHOD` (54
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
HRESULT, so such a refusal is visible). Capture has such a broker ("The
microphone", at the end).

Without an endpoint (hosted runners have no audio device; the workflow
starts the Windows audio service where the image has it), the server renders
to a **capture sink** that keeps the 48 kHz clock from `CLOCK_MONOTONIC`, so
positions, markers and blocking writes advance in real time exactly as with
a device.

## The output device

Until beta 11 the server opened its device once. When that went away
(headphones pulled out, Bluetooth headphones switched off, the audio service
restarted) it took no more frames, and every track stood still until the app was
closed. Now (`audio_output.h`, `Output`; `audio_flinger.cpp`, `Devices`):

- **Any failure of the endpoint**, or a full endpoint that takes nothing for three
  seconds, closes it. The capture sink's clock takes over at that moment:
  positions, timestamps, markers and blocking writes go on in real time and
  never back. What was in the device's buffer (40 ms) is not heard.
- **Another one** is opened by a thread of its own, so the mixer never waits for
  Windows: at once, then after 0.5, 1 and every 2 seconds, and only while
  something plays. When Windows names another default device it is tried at once
  (`IMMNotificationClient`). A PC that gets its first output later is the same
  case.
- **`ACTION_AUDIO_BECOMING_NOISY`** (`HostAudioService.becomingNoisy`) goes to
  the app's run-time receivers when Windows says that the default output is no
  longer active and that it was headphones or a headset (its form factor). For
  anything else, and where Windows does not say, nothing is sent. A Bluetooth
  device that Windows calls a speaker is a speaker.
- `ANDRODOS_AUDIO_DEVICE` in the log: `watch=<HRESULT> default=<0|1> worn=<0|1>`
  (whether Windows tells the app of changes), `failed=<HRESULT>`, `lost`,
  `opened … failed_tries=N`, `noisy=told`. No name or identity of a device.
- `ANDRODOS_AUDIO_TEST` (tests; the engine passes on `lost` and `late` only) puts
  a device of the test's own in place of Windows': `lost`, headphones that go
  away after half a second of sound, two failed tries and another device; `late`,
  none until the second try. It plays into nothing.
- The microphone had no such fault: the engine opens a lost capture device again
  ("The microphone").

Tests: `engine/tests/audio_output_tests.cpp` (the clock through every change,
each call failing, the times of the tries) and `sound_run` in
`scripts/apps-windows-tests.py`. **Only a real PC can show** the change from one
real device to another, and Windows' notifications inside an AppContainer.

## Proof lines (stderr)

- `ANDRODOS_AUDIO_OUTPUT sink=wasapi|capture|test rate=48000 channels=2 period=480
  buffer=… com=… activate=… enumerator=… endpoint=… initialize=… service=…
  open_us=… at_us=…`: the renderer chosen, the HRESULT of every activation step
  (`0x00000001` = not tried), how long opening took and when it was done.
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
- A player's own volume (`MediaPlayer.setVolume`) and what its sound is for (usage)
  reach its track since 23 December 2026; before, both were dropped: a muted
  player was heard, and an alarm that grows louder began at full volume.
- Stream volume indexes are kept and reported but not applied to the mix
  (Windows' volume is what the user hears); no volume shapers, no time
  stretching (`setPlaybackParams` with speed or pitch other than 1 is
  refused), no aux effects, no dual-mono or audio description mixing.
- Offload, direct and compressed playback are refused (`set()` fails, as on a
  device without such outputs); `isDirectPlaybackSupported` is false.
- No output ports or devices are listed to `AudioManager`
  (`AudioSystem.listAudioPorts` lists the microphone alone, if there is one), so a player's
  `getRoutedDevice()` is null and `setPreferredDevice` accepts only none.
- Audio focus is per app process; other Android apps and Windows apps do not
  take it. No `AudioPlaybackConfiguration` callbacks.
- AAudio is not served (`AudioRecord`: see "The microphone" at the end); an NDK library
  that links `libaaudio.so` or `libOpenSLES.so` is still refused at load.

## Milestone 2: compressed audio through MediaExtractor, MediaCodec and SoundPool

Goal: an app decodes compressed audio through the original Java
`android.media.MediaExtractor` and `MediaCodec`, over the original JNI and the
original AOSP extractors and Codec2 software decoders, built from pinned AOSP
source for Windows x64 and run in process inside the AppContainer; and plays
a sound through the original SoundPool.

Status: milestone 2 passes on Windows 2022 and 2025 in run 48133057996 at
e2f198c (all nine probes; compiler workflow run 48133062048 also green),
`docs/validation/windows-media-codec-2026-12-08.json`. On both hosts:
`media-codec-reference.exe` (the Windows build of the decoders, outside the
app) gives the Linux reference PCM for all seven sounds; in all nine product
runs (three CPU, three with a failing GPU self-check, three with a lost
device) the app's `media.txt` lists exactly the six decoders, every
extractor + decoder path gives the reference PCM bit for bit (eight decodes:
seven through `MediaDataSource` with a synchronous codec, the AAC again
through a file descriptor with an asynchronous one), the audio server
received the decoded AAC stream in full (49152 frames, reference SHA-256),
and SoundPool's Vorbis sound arrived at the server as a static track of
44100 frames with the reference SHA-256. Markor, KeePassDroid and MetroVault
pass unchanged; none of them loads the media JNI or builds MediaCodecList at
startup (no `ANDRODOS_MEDIA_JNI` line in any run); KeePassDroid makes one
`media` content-provider call (`scan_file`) through the host services, not
the media stack. The branch was then merged with the base branch (original
libc.so) and passed again at 9c33ec8 with the same results on both hosts:
run 48151401709 (all nine probes), compiler run 48151406618.

```
app ──▶ android.media.MediaExtractor / MediaCodec / MediaCodecList / SoundPool    original Java
          │ natives (System.loadLibrary "media_jni" / "soundpool")
          ▼
   android_media_MediaExtractor.cpp  android_media_MediaCodec.cpp                 original JNI
   android_media_MediaCodecList.cpp  android_media_Streams.cpp
   android_media_MediaDataSource.cpp soundpool/*.cpp (SoundPool, Sound, Stream…)
          │                                │ SoundPool decodes with libmediandk
          │                                ▼
          │                      NdkMediaExtractor / NdkMediaCodec / NdkMediaDataSource   original
          ▼                                │
   NuMediaExtractor ─ MediaExtractorFactory ─ extractors (mp4, ogg, mp3, wav, flac, aac)  original
          │ (libdatasource FileSource / CallbackDataSource / DataURISource)
          ▼
   host MediaCodec (jni/media_codec.cpp): libstagefright's MediaCodec API     host (CCodec's role)
          │ C2Work, linear blocks, csd as codec config, sync and async modes
          ▼
   C2Store platform component store (C2Store.cpp)                              original
          │ dlopen of libcodec2_soft_*.so → host table (media_modules.cpp)
          ▼
   c2.android.aac/mp3/opus/vorbis/flac/raw.decoder (SimpleC2Component)       original
          │ libFraunhoferAAC, libstagefright_mp3dec, libopus, libvorbisidec (Tremolo), libFLAC
          ▼
   PCM ─▶ app (ByteBuffer) ─▶ android.media.AudioTrack ─▶ host audio server (milestone 1)
   SoundPool's Stream ─▶ host AudioTrack (static buffer) ─▶ host audio server
```

### Original sources and how they are built

All inputs are pinned by commit and SHA-256 in `media-codec-inputs.lock.json`
(52 archives, 69 files; fetched and verified by
`scripts/framework-native-sources.py --profile mediacodec`): frameworks/av
4b211188 (android-16.0.0_r1), frameworks/base 99b01a65, frameworks/native
2827a4a1, system/media f01e84b9, hardware/libhardware cd2b68d7, external/aac
46faeaba, external/libopus 0e4b55f9, external/tremolo bda690e4, external/flac
600f14f4, external/libyuv 741c3875, external/piex 6d3d1e7d. The test sounds
are pinned in `media-fixture.lock.json`.

`scripts/media-codec-build.py` reads the modules' own `Android.bp`
(`scripts/android_bp.py`: defaults, x86_64 arch and SSE blocks) for sources,
flags and include directories, and builds them with the core build's
clang-18/MinGW flags (`--target windows`), or with the host compiler
(`--target linux`) for the CI reference:

- Codec2: `core/C2.cpp`, vndk `C2Store.cpp`, `C2Buffer.cpp`, `C2Config.cpp`,
  `C2Fence.cpp`, `C2DmaBufAllocator.cpp`, `C2AllocatorIon.cpp`,
  `C2PlatformStorePluginLoader.cpp`, `util/*`; components base
  (`SimpleC2Component`, `SimpleC2Interface`), aac, mp3, opus, vorbis, flac,
  raw; sfplugin utils (`Codec2BufferUtils`, `Codec2CommonUtils`,
  `Codec2Mapper`).
- Decoder libraries: FDK-AAC (decoder directories only), mp3dec, libopus,
  Tremolo (libvorbisidec), libFLAC and the flac decoder wrapper, libyuv
  (Codec2BufferUtils' converters; no NEON/MSA/RVV/JPEG).
- Extractors: mp4, ogg, mp3, wav, flac, aac, with ESDS, ID3 and
  MetaDataUtils; libstagefright `MediaExtractorFactory`, `NuMediaExtractor`,
  `MediaExtractor`, `MediaTrack`, `MediaSource`, `RemoteMediaExtractor`,
  `RemoteMediaSource`, `InterfaceUtils`, `CallbackDataSource`,
  `CallbackMediaSource`, `Utils`, `HevcUtils`; libdatasource; foundation
  (`AMessage`, `ALooper`, `ABuffer`, …); libmedia `MediaCodecInfo` and the
  native capabilities, `MediaCodecBuffer`; `MediaCodecListWriter`,
  `CodecErrorLog`; libmediandk `NdkMediaFormat`, `NdkMediaExtractor`,
  `NdkMediaCodec`, `NdkMediaDataSource`(`Callbacks`).
- JNI (frameworks/base `media/jni`): `android_media_MediaCodec.cpp`,
  `android_media_MediaExtractor.cpp`, `android_media_MediaCodecList.cpp`,
  `android_media_Streams.cpp`, `android_media_MediaDataSource.cpp`, and
  `soundpool/` (`SoundPool`, `Sound`, `SoundDecoder`, `SoundManager`,
  `Stream`, `StreamManager`, `android_media_SoundPool.cpp`).
- aconfig flag headers are generated from the pinned `.aconfig` files with
  every flag false (the release's defaults for what these files read).

The Windows output is one archive, `libAndroDosMediaCodec.a`, linked into
`AndroDosFrameworkResources.dll` (`framework-jni-windows-build.py --media-codec`)
with the milestone-1 audio code, so the process has one AudioTrack and one
audio server. `libmedia_jni.so` and `libsoundpool.so` beside the engine are
stubs that export only `JNI_OnLoad` and forward it to
`AndroDosMediaJniOnLoad` / `AndroDosSoundPoolOnLoad` in that DLL
(`mediacodec/stub/media_jni_stub.cpp`; staged by `engine/src/sandbox.cpp`).
The build also writes `media-codec-reference.exe`, the reference decoder tool
below.

### What is replaced (host code in `art/framework/windows/mediacodec`)

Only the service and Binder surface, and what Windows lacks:

- **No media.extractor / media.codec services.** `media.stagefright.extractremote`
  is false (a supported Android configuration: extraction in the app
  process), and `MediaExtractorFactory::LoadExtractors()` runs once in
  process over a virtual APEX extractor directory
  (`extractor-factory/dirent.h`, `media_modules.cpp`): each extractor's
  `GETEXTRACTORDEF` is linked under its own name. Codec2's
  `C2PlatformComponentStore` is the original; its `dlopen` of
  `libcodec2_soft_*.so` resolves to a table of the linked components
  (`CreateCodec2Factory` renamed per component); the libraries C2Store lists
  but this build does not link answer with no factory and are skipped, as a
  device without them. RemoteMediaExtractor closes data sources at once
  (`debug.mediaextractor.delayedclose=0`, a scheme it supports) instead of
  on its own "mediaCloser" thread: on Android the app's `MediaDataSource`
  is released over Binder by the app's VM-attached threads; here that raw
  pthread would delete the JNI's Java references unattached (it crashed the
  app in run 48114524378).
- **CCodec's role** (`jni/media_codec.cpp`): libstagefright's `MediaCodec`
  is not built (CCodec needs the Codec2 HIDL/AIDL client, gralloc, buffer
  queues, the resource manager). A host class with libstagefright's
  `MediaCodec` API (the header the JNI includes) drives the C2 component
  directly: configure maps the format (sample rate, channel count, PCM
  encoding, ADTS) to C2 parameters, csd buffers are queued as codec-config
  work, input is copied into C2 linear blocks, output arrives as
  `MediaCodecBuffer`s after one `INFO_OUTPUT_FORMAT_CHANGED`; synchronous
  dequeue/queue and asynchronous `setCallback` (flush, stop, release, EOS)
  as MediaCodec does. The deprecated buffer arrays (`getOutputBuffers`,
  which libmediandk's synchronous `AMediaCodec_getOutputBuffer` and
  SoundPool's decoder use) are the slots made so far, as CCodec gives its
  flexible output buffers as an array; a slot or buffer the client's array
  lacks is announced with `INFO_OUTPUT_BUFFERS_CHANGED`. Refused (as
  unsupported): surfaces, crypto (encoders and their input
  surfaces came later: CAMERA-HOST.md, "Recording video"),
  the block model, tunnelling.
- **MediaCodecList** (`jni/media_codec_list.cpp`): built from the component
  store with the original `MediaCodecListWriter` and `MediaCodecInfo`;
  capabilities from the components' C2 supported values (sample rates,
  channel counts, bit rates, AAC profiles via `Codec2Mapper`), written as
  the string details media_codecs.xml would give (the SDK reads them with
  `getString`), bounds past `INT32_MAX` as `INT32_MAX`. It reports exactly
  the six decoders, software only, and the encoders of "The microphone" and
  CAMERA-HOST.md, "Recording video".
- **Linear buffers**: the original `C2DmaBufAllocator` over a host
  `BufferAllocator` (`dmabuf_heap.cpp`): per buffer zeroed, page-aligned
  memory of the process (the codecs and their client run in it) under a
  descriptor of the heap's own, which the host `mmap` (`win32/mman.cpp`) and
  libcutils' `native_handle.cpp` (its `close` and `dup`, renamed for that
  unit) know; it lives until its last descriptor is closed and its last view
  unmapped. Linux uses a memfd. Until 22 December 2026 each buffer was a
  temporary file, since the C runtime refuses to own a pagefile section
  (`_open_osfhandle`, run 48121057079): see "Pictures late at the start"
  below. A file MediaMuxer maps is still a view of a section over it.
  Graphic allocators (gralloc, AHardwareBuffer, BufferQueue) fail cleanly (`c2_graphic.cpp`).
- **Binder**: in-process `IInterface`/`BnInterface` stand-ins without
  transactions (`binder_media.cpp`, `art/framework/windows/media/binder`),
  shared with milestone 1; MediaMetrics items are kept, not sent.
- **App descriptors**: `MediaExtractor.setDataSource(FileDescriptor)` and
  `SoundPool.load(FileDescriptor…)` pass the app's libcore descriptors, which
  are not C runtime descriptors. NuMediaExtractor's `dup` is
  `AndroDosMediaGuestDup` (`jni/guest_fd.cpp`): a new handle to the same file
  from libcore (`AndroDosGuestFileHandle`, `owned_files.cpp`) as a C runtime
  descriptor; Sound's `fcntl(F_DUPFD_CLOEXEC)` the same
  (`jni/soundpool_fd.h`). `AMediaExtractor_setDataSourceFd` takes a native
  descriptor, so `jni/ndk_host.cpp` marks its calls as C runtime ones.
- **App paths**: `MediaExtractor.setDataSource(String)` gives the path to
  `FileSource`, whose `open` is `AndroDosMediaGuestOpen` (`jni/guest_fd.cpp`):
  libcore resolves the guest's name (`AndroDosGuestOpenForReading`,
  `owned_files.cpp`). Until beta 7 every such path failed ("Failed to instantiate
  extractor"); found by the microphone gate, which reads its recordings back.
- **Threads**: libutils threads created with `canCallJava` (the JNI's
  looper threads that call `MediaCodec.Callback`, SoundPool's workers) are
  attached to the VM as daemons (`androidSetCreateThreadFunc`).
- **SoundPool's AudioTrack**: the host AudioTrack gains libaudioclient's
  static-buffer constructor and `EVENT_BUFFER_END` (`audio_track.cpp`).
- **Variants and static initialization**: the media modules are built as
  their APEX variants (`__ANDROID_APEX__`), except `C2Store.cpp`, built as
  libcodec2_vndk's platform variant (also an AOSP build of it): the APEX
  variant reads system properties from a static initializer, and in one
  Windows image that ran before libbase's property store existed (the
  resource provider failed DLL initialization in run 48100628784). The
  properties it reads are never set on this host.
- **Binary files**: the Windows C runtime opens files in text mode by
  default; bionic's `O_LARGEFILE`, which libdatasource's `FileSource` passes
  to `open()`, stands for `_O_BINARY` (found by running the Windows
  reference tool under Wine: Ctrl-Z ended the reads).
- Bionic gaps for the MinGW build (`win32/androdos_media_prelude.h`,
  `posix_compat.cpp`, `mman.cpp`): `strcasestr`, `memrchr`, `memmem`,
  `strlcpy`, `getloadavg` (none: -1), `lstat`, `readlink`; FDK-AAC is
  built with `__LP64__` defined (its 64-bit type selection keys on it, and
  Windows x64, LLP64, does not define it), libFLAC with `FLAC__NO_DLL` and its own
  `win_utf8_io.c`; the NDK media units with a 32-bit `off_t`, the NDK ABI
  (`static_assert` in `NdkMediaCodec.h`).

JNI natives added (all through `MAKE_JNI_NATIVE_METHOD`, checked against
their signatures at compile time; no `@CriticalNative` among them):
MediaCodec 52, MediaExtractor 26, MediaCodecList 9, SoundPool 15: **102**.
`windows-media-jni.patch` converts the four tables and corrects four
signatures the checker found (`native_init` of MediaExtractor and
MediaCodecList take `jclass`; `getAttributes` returns `jint`;
MediaCodec `getName` returns `jstring`).

### Proof

- `scripts/media-fixture-generate.py` synthesizes a 1 s integer chord
  (stereo) and encodes it with FFmpeg: `tone-aac.m4a` (AAC-LC 48 kHz),
  `tone-mp3.mp3`, `tone-vorbis.ogg`, `tone-opus.ogg` (48 kHz), `tone-flac.flac`,
  `tone-flac.mp4` (FLAC in MP4), `tone-pcm.wav`. No recorded or third-party
  material; the files and their hashes are in `media-fixture.lock.json`, and
  `framework-apk-fixture.py` verifies them before packing `assets/media`.
- Linux reference (CI, `art-dex-windows.yml`): the same sources built for
  Linux x86_64 with the host compiler; `media-codec-reference` decodes each
  file through the original extractor and C2 component and writes the PCM's
  size and SHA-256 (`reference.json`).
  The tool ends with `_Exit` after flushing, as an Android process ends:
  glibc's `exit()` destroys RemoteMediaExtractor's static condition variable
  while its detached `mediaCloser` thread waits on it and blocks forever
  (run 48056202307 timed out there; reproduced locally on one CPU).
- On Windows, the test first runs `media-codec-reference.exe` (the Windows
  build of the same tool) on the files: it must equal the Linux reference.
- The app (`samples/art-resource/MediaProbe.java`, run by ResourceActivity
  after the audio checks) lists `MediaCodecList.ALL_CODECS`, decodes every
  file with `MediaExtractor` over a `MediaDataSource` and a synchronous
  `MediaCodec`, decodes the AAC again from a file descriptor with an
  asynchronous codec (`setCallback` on a `HandlerThread`), plays the AAC
  PCM through a streaming `AudioTrack`, then loads `tone-vorbis.ogg` into a
  `SoundPool` through a file descriptor, waits for `OnLoadComplete`, plays
  it once and releases the pool; it writes `media.txt`.
- `framework-windows-tests.py` (`media_check`, every product run) requires:
  the codec list to be exactly the six decoders, software only; for every
  file, the decoder named, the output format (2 channels, 16-bit) and the
  PCM's size and SHA-256 equal to the Linux reference; the played line; the
  audio server's `ANDRODOS_AUDIO_TRACK` line for the AAC stream
  (`id=3 … mode=stream frames=49152 sha256=<AAC reference>`) and one static
  track at 44100 Hz with `frames=44100` and the Vorbis reference SHA-256
  (SoundPool's decode, received in full by the server).

Stderr lines: `ANDRODOS_MEDIA_JNI library=media_jni|soundpool` when a
media library loads, `ANDRODOS_MEDIA_CODEC_LIST codecs=N` when the codec list
is built (once per process). `scripts/app-windows-run.py` records them for
every real app run (not required either way).

Bit-exactness (PCM SHA-256, Windows app = Windows tool = Linux build):

| File | Extractor | Decoder | PCM bytes | SHA-256 |
|---|---|---|---|---|
| tone-aac.m4a | mp4 | c2.android.aac.decoder | 196608 | 95e146c4… |
| tone-mp3.mp3 | mp3 | c2.android.mp3.decoder | 184320 | 8b93916a… |
| tone-opus.ogg | ogg | c2.android.opus.decoder | 194592 | a2ac241e… |
| tone-vorbis.ogg | ogg | c2.android.vorbis.decoder | 176400 | 5abb5b42… |
| tone-flac.mp4 | mp4 | c2.android.flac.decoder | 176400 | dd32fac6… |
| tone-flac.flac | flac (decodes to PCM itself) | c2.android.raw.decoder | 176400 | dd32fac6… |
| tone-pcm.wav | wav | c2.android.raw.decoder | 176400 | dd32fac6… |

`dd32fac6…` is the source PCM itself: the lossless paths are exact against
the input as well. The lossy decoders are compared with the same code built
on Linux; against the source chord their SNR is AAC 28 dB, MP3 26 dB, Opus
31.9 dB, Vorbis 38.1 dB (128 kbit/s encodes of an integer triangle chord).
Google's prebuilt codecs were not used.

### Licences of the decoders

| Component | Licence | Notes |
|---|---|---|
| frameworks/av, frameworks/base, libstagefright, Codec2, extractors, libmediandk, SoundPool | Apache-2.0 | |
| mp3dec (PacketVideo) | Apache-2.0 | MP3 patents have expired |
| libopus | BSD-3-Clause | royalty-free; IETF IPR declarations |
| Tremolo (libvorbisidec) | BSD-style (Xiph.Org) | royalty-free |
| libFLAC | BSD-3-Clause (Xiph.Org) | only `src/libFLAC`, `win_utf8_io`; the GPL parts of the repository (tools, grabbag) are not built |
| libyuv | BSD-3-Clause | |
| piex | Apache-2.0 | |
| **FDK-AAC** (external/aac) | Fraunhofer FDK AAC licence (AOSP class `legacy_by_exception_only`) | **may block distribution, see below** |

FDK-AAC: the copyright licence allows redistribution without fees, but a
binary distribution must carry the full licence text in its documentation
and make the complete FDK source (and any changes) available free of charge;
no fees may be charged for the codec. The licence grants **no patent
licence**: AAC patent licences (Via LA) are, by its own words, normally held
by Android device makers, not by a Windows application. Shipping
`c2.android.aac.decoder` in a Windows installer therefore needs the owner's
decision: either obtain AAC patent coverage (or confirm it is not needed in
the target markets), or build without FDK-AAC (MediaCodecList would then not
report AAC). Both installers carry the licence texts, FDK's in full, with the
address of its complete source at the pinned revision, in
`packaging/THIRD-PARTY-NOTICES.txt` (`scripts/third-party-notices.py`). The FDK
sources are compiled as they are, without a patch; a patch to them would have to
be named there and be public. Releases made before that file did not carry it.
The FSF considers the FDK licence incompatible with the GPL; nothing GPL is
linked with it here.

### Gaps (second milestone)

- The engine keeps no `thread_local` with a destructor (one run at thread
  exit caused an intermittent heap corruption). The host code here has none;
  the original sources have three, on paths this milestone does not run:
  `android_media_MediaCodec.cpp` (`sp<MemoryDealer>`, secure linear blocks),
  `NdkMediaCodec.cpp` (frame-rendered times, surface output) and
  audio_utils' `mutex.h` (not used by these units). They need a decision
  before those paths are enabled.

- Audio decoders only: no AMR-NB/WB, G.711, MPEG-H, AC-3/E-AC-3 (not in AOSP's
  software set). Encoders came later: AAC, and Windows' H.264 encoder.
- Extractors mp4, ogg, mp3, wav, flac, aac; not mkv, amr, midi, mpeg2 ts/ps.
- The host MediaCodec: byte-buffer mode only (no `Surface`, no block model,
  no crypto/descrambler, no tunnelling, no `setParameters` beyond the
  configure keys); metrics and `getMetrics` are local.
- Checked data sources: `MediaDataSource` and file descriptors. File paths
  and `AssetFileDescriptor` reach the same `FileSource` but are not checked;
  http(s) URLs need the media HTTP service (not served).
- SoundPool: tested for one sound, one stream, no loop and rate 1.0;
  `autoPause`/`setRate`/priorities use the original code but are not checked.
- Android 16 also has an in-process software codec path
  (`ApexCodecs`, flag `in_process_sw_audio_codec_support`); it still runs
  through CCodec, so it does not remove the need for the host MediaCodec
  above, but a future host could use its `ApexCodec_*` C API instead of
  driving C2 components itself.

## Milestone 3: video decoding, WebM, MediaMuxer; MediaPlayer (merged at 22e900a; MediaPlayer a gate: merged at 89550ed)

Goal: video through the original Android code paths. An app decodes video
with `MediaExtractor` + `MediaCodec` (byte buffers and an output `Surface`)
and writes MP4/WebM with `MediaMuxer`; and, as an experiment that is not
yet a gate, plays a file with `android.media.MediaPlayer` into a
`SurfaceView` with its sound on the host AudioTrack.

Status: the gate passes on Windows 2022 and 2025 in run 49142769600
at c0328ba (all nine probes; compiler workflow run 49142771670 also
green; branch `ccr-c55602af-jrd5ji-media3`, main e5a4635 merged;
`docs/validation/windows-media-video-2026-12-13.json`). On both hosts, in
all nine product runs (three CPU, three with a failing GPU self-check,
three with a lost device) the app's `video.txt` is identical and exact:
MediaCodecList lists the four video decoders; the AVC, VP8, VP9 and AV1
clips decode through MediaExtractor + MediaCodec to the Linux reference's
client buffers, pictures and times, which equal FFmpeg's own decode;
MediaMuxer's MP4 and WebM remuxes are the Linux writers' (every sample's
data unchanged; MP4 times 100 us at most from the original's), and the
remuxed MP4 decodes to the original pictures. `media-codec-reference.exe`
gives the Linux reference for every clip and sound outside the app.
Markor, KeePassDroid and MetroVault pass unchanged on CPU and GPU.
MediaPlayer was a reported experiment at the merge; it is a required gate
since the MediaPlayer step (below, merged at 89550ed).

### What is added

- **Video decoders** (Codec2 software components from pinned AOSP source):
  `c2.android.avc.decoder` (external/libavc), `c2.android.vp8.decoder` and
  `c2.android.vp9.decoder` (external/libvpx, its generic C configuration),
  `c2.android.av1.decoder` (external/libgav1; dav1d is not built). A host
  gralloc allocator (`c2_graphic.cpp`) gives C2AllocatorGralloc's layouts
  (YV12 with Android's stride alignment, P010, RGBA). Byte-buffer output is
  what CCodec's RawGraphicOutputBuffers give an app (the original
  `GraphicView2MediaImageConverter`, `image-data`, stride, slice height,
  crop), so `getOutputImage` and `getOutputBuffer` see Android's bytes.
  MediaCodecList reports profiles, levels, size ranges and colour formats as
  Codec2InfoBuilder does.
- **Extractor**: Matroska/WebM (`libmkvextractor` over libwebm's parser).
- **MediaMuxer** with its MPEG-4, WebM and Ogg writers (libogg) and its JNI
  (8 natives, `MAKE_JNI_NATIVE_METHOD`). The writers and the JNI's
  descriptor checks (`fcntl(F_GETFL)`, `lseek64` in
  `MediaWriter::isFdOpenModeValid`) go through the app's libcore descriptor
  (`jni/guest_fd.cpp`), the writers then write through a C runtime
  duplicate of it.
- **Output Surface**: `MediaCodec.configure(surface)`,
  `releaseOutputBuffer(index, render/timestamp)` and `setOutputSurface` on
  the host MediaCodec. A picture is shown no earlier than its timestamp,
  converted with the stream's colour aspects (libyuv), scaled to the
  queue's size as SurfaceFlinger scales a buffer, and queued to the
  compositor (`ANDRODOS_FRAME_STATS producer=` counts these apart from the
  view hierarchy's frames). The compositor composes SurfaceView layers
  below the window (the window's punched hole) with the geometry
  SurfaceControl transactions set (position, crop, z order and relative
  layer, ordered as SurfaceFlinger orders siblings, alpha, matrix; 33
  natives). With A6's GPU presenter, a window with such layers is composed
  on the CPU (`paint_layer`; GPU-HOST.md).

### Proof (the gate)

- Linux (CI build job, `media-codec-build.py --target linux`): the
  reference decode of every clip equals FFmpeg's own decode, picture for
  picture; MediaMuxer remuxes the AVC clip to MP4 and the VP9 clip to WebM
  with every sample's data unchanged, and the remuxed MP4 decodes to the
  original's client buffers and pictures (its sample times are
  MPEG4Writer's, rounded to its timescale: up to 100 us apart).
- Windows, outside the app: `media-codec-reference.exe` decodes every clip
  to the Linux reference's pictures, bit for bit.
- Windows, in the app (the resource fixture's `VideoProbe.java`,
  `video.txt`, checked by `framework-windows-tests.py`'s `video_check` in
  every product run): MediaCodecList lists exactly the four video decoders
  with their capabilities; every clip decoded through MediaExtractor +
  MediaCodec to byte buffers equals the Linux reference (client buffers,
  pictures through `Image` planes, presentation times); MediaMuxer remuxes
  AVC to MP4 and VP9 to WebM exactly as the Linux build of the same writers
  does, and the app's remuxed MP4 decodes to the original's buffers and
  pictures with the Linux remux's times.

### MediaPlayer: in process, a required gate

`android.media.MediaPlayer` runs over the original MediaPlayer JNI (49
natives), libmedia's MediaPlayer client and libmediaplayerservice's
NuPlayer (GenericSource, the decoders over the host MediaCodec, the
renderer, MediaClock), with an in-process media.player service
(`player/player_service.cpp`). The CI step "Run the MediaPlayer fixture
... (MediaPlayer gate)" runs the signed fixture (`samples/art-media-player`)
on the CPU fallback and on HWUI over WARP and decides the job (it ran with
`continue-on-error` until the MediaPlayer step, below). The Linux
reference tool plays the same clip through the same code (`--play`); its
verdict (`reference.json`, `player`) fails the build again.

Design choice: **in process, not a separate media process.** On Android
the player runs in mediaserver: the app's MediaPlayer is a Binder client
of `IMediaPlayerService`, and `MediaPlayerService::Client` owns the
NuPlayer. Here NuPlayer runs in the app's process, inside its AppContainer,
behind an in-process `IMediaPlayerService` whose `Client` plays
`MediaPlayerService::Client`'s role.

- Why: the engine has no Binder between processes (A1 keeps Binder in
  process), and the decoders, extractors, host MediaCodec, compositor queue
  and AudioTrack all run in the app's process already (milestones 1 and 2).
  A separate media process would need a Binder transport, a second process
  the job admits (as WebView2 needs), shared memory for buffers and a
  cross-process Surface; it would buy isolation of a crashing decoder from
  the app, at the cost of all of that.
- What stays as on Android: `android.media.MediaPlayer`, its JNI,
  libmedia's MediaPlayer client (state machine, listener) and NuPlayer.
  Player events reach the client as Binder's oneway
  `IMediaPlayerClient::notify` would: in order, on a separate thread
  attached to the VM, never from inside a call the client makes with its
  lock held.
- The `Client` is the seam: moving NuPlayer out later puts a Binder proxy
  where the direct calls are, without touching the original code on either
  side. A decoder fault is an app fault (as for MediaCodec in milestone 2);
  the AppContainer still confines it to the app.

Host parts of the player (`art/framework/windows/mediacodec/player/`):
network and stream sources (HTTP live streaming, RTSP, RTP, MPEG-2 TS)
fail `prepare` with `MEDIA_ERROR_UNSUPPORTED`; the DRM framework client
opens no session; the wake lock holds nothing; the video frame scheduler
takes the host display's refresh rate as the vsync period (no phase);
`MediaPlayer.getMetadata` writes no records. The AudioSink
(`jni/audio_output.cpp`) is `MediaPlayerService::AudioOutput`'s role over
the host AudioTrack.

#### The player's start-up; MediaPlayer as a gate (merged at 89550ed)

Branch `ccr-c55602af-jrd5ji-mediaplayer` (from `ccr-c55602af-jrd5ji` at
c82f16c; main 178cab2 merged). At the merge the fixture showed 24-25 of the first 30 pictures
(all 15 after the seek) and once reported 512 ms at the second completion.

**Cause, measured.** Run 49161459976 timed the sink's calls
(`ANDRODOS_PLAYER_AUDIO_CLOCK event=`) and each picture's render decision
(`ANDRODOS_VIDEO_FRAME`). On windows-2025 (CPU; GPU alike): the sink opens,
starts and takes its first frames at 0 ms, the first picture is shown at
7.7 ms, the sink's 24000 frames are written by 36.7 ms, the first
timestamp with a position reaches NuPlayer at 300.7 ms (270 ms played),
and pictures 1-6 (33-200 ms) are dropped together at 301.3-301.9 ms
(`render=0`), picture 7 shown 29 ms late. NuPlayer asks its AudioSink for
500 ms (`media.stagefright.audio.sink`), writes until it is full and then
drains again only after half of what is pending (250 ms); a streaming
track presents nothing until its start threshold is filled, by default its
whole buffer (AudioFlinger: `ServerProxy` sets it to the frame count,
`Track::isReady()`; the host server does the same, milestone 1); its
`getTimestamp` has no position before (`getTimestamp_l`: WOULD_BLOCK after
a start from stopped or flushed); and NuPlayer's renderer starts its clock
updates only on a timestamp with a position above 0, read when it drains
(`onNewAudioMediaTime`). So MediaClock had no anchor for 300 ms; the
pictures waited on its timers and were judged more than 40 ms late
(`onDrainVideoQueue`) the moment it got one. The earlier diagnosis was
right about this mechanism, not about a device: at the pinned source a
device's track behaves as the host's did, and NuPlayer drops the same
pictures there whenever the sound reaches its renderer before the first
picture (here 0.3 ms against 7.7 ms). After the seek only 23552 frames
were left, under the threshold: the track never started, NuPlayer's
`stop()` at the end discarded them (host fault: a stopped mixer track that
is still on AudioFlinger's active list is mixed until empty), and the clock
was driven by the pictures alone, whose maximum media time NuPlayer sets
from them (512 ms and 1054 ms were reported at the second completion).

**Fix.**
- `jni/audio_output.cpp` (the AudioSink, `MediaPlayerService::AudioOutput`'s
  role): the track's start threshold is one mixer period at the track's
  rate (the output's frame count, 480 frames at 48 kHz: what
  `prepareTracks_l` asks of a ready track each cycle), set with
  `setStartThresholdInFrames` (API 31). Host choice: AOSP's AudioOutput
  leaves the whole buffer. NuPlayer's first 1024-frame AAC buffer starts the
  track, its position counts from the first frames and its timestamps start
  as soon as the server consumes; NuPlayer's buffer and thresholds are
  unchanged. (A threshold of the minimum frame count, 1928 frames, waited
  for NuPlayer's second buffer, 15-20 ms later on windows-2025: the two
  pictures shown before the sound anchored the clock then drifted 53 ms
  from the rest, run 49181223673.) `getPlayedOutDurationUs` is
  AudioOutput's (WOULD_BLOCK: none played; another failure: the position,
  half the latency ahead; no cap at what was written).
- `audio_track.cpp`, as libaudioclient and AudioFlinger: `stop()` of a
  started streaming track still filling plays out what was written; a track
  started from stopped or flushed has no timestamp until the server takes
  a new one (`clearTimestamp()`; the previous run's was returned with
  position 0); a stopping track's `getTimestamp` is INVALID_OPERATION.
- `audio_flinger.cpp`: tracks still filling below their threshold keep the
  output idle (AudioFlinger's mixer has no ready track); the output starts
  when one is ready, empty, and takes its first period at once (WASAPI its
  buffer, the capture sink one period: its clock starts a period back), so
  a ready track has a position at once. Client state changes are counted
  under their own lock, so an idle mixer misses no wake-up.
- `jni/media_codec.cpp`, `media_host.cpp`: the Surface renderer waits for a
  picture's present time on a high-resolution waitable timer (a sleep woke
  at the system timer's tick, up to 15.6 ms late).
- `reference.cpp` (Linux `--play`, required again): its sink was idealised
  (4096 frames, every frame presented the moment the wall clock passed it);
  it now gives NuPlayer what the Windows sink, host AudioTrack and server
  give it (NuPlayer's buffer, the one-period threshold, 10 ms periods from
  the start, positions and timestamps from the frames taken, stop and pause
  as above; `ANDRODOS_REFERENCE_SINK=ideal` keeps the old sink for
  comparison), and the tool asks for the position every 10 ms while it
  plays, as an app with a progress bar does (NuPlayer's renderer starts its
  clock from the sink's timestamp when asked before the sound anchored it,
  `Renderer::getCurrentPosition`). Locally, with the tool CI built, the
  old sink under CPU load lost the 533 ms picture after the seek in 9 of
  20 runs (NuPlayer resumed with a half-written buffer and drained again
  43 ms later); with the modelled sink and no position requests the first
  run lost 5 pictures as Windows did (runs 49177559527, 49179523860).
- `media-player-windows-tests.py`: the expected presentation times are the
  clip's (truncated, 966666 us for the last picture, as the reference decode
  records; rounding gave 966667, so the picture checks could never pass);
  `main()` requires them to equal the reference decode's. No check removed
  or loosened.

**Gate.** The CI step decides the job (no `continue-on-error`), and the
Linux reference's MediaPlayer verdict fails the build again. Evidence:
three full gates (all nine probes) at 92ee655 (main 178cab2 merged; last
code commit 92ee655): 49245547741, 49245562989 and 49245578300, green on
windows-2022 and windows-2025; compiler workflow 49245592299 green. In
each, on both hosts, CPU and GPU, the MediaPlayer step passed: 30 pictures
(0 to 966666 us) in the first playback and 15 (500000 to 966666 us) after
the seek, none late, drift 13-44 ms (limit 50); the first playback's PCM
equals the reference decode (49152 frames, SHA-256 95e146c4...), the 23552
frames after the seek are played; positions at completion, seek,
completion 1003, 500, 1004-1017 ms; the window shows the red patch and
the last picture's grey (236). The Linux reference passed each time (30
and 15 pictures, position 1003 ms); the GPU window stress passed 4 of 4 on
both hosts in all three. Before (at 63e6c68, gates 49230529298,
49234391147, 49234405973) the MediaPlayer step was also green everywhere,
but 49234391147's windows-2025 GPU window stress failed 3 of 4: a race in
the window input checks, fixed in 92ee655 (below). Validation record:
`docs/validation/windows-media-player-2026-12-14.json`.

**The window input checks (GPU window stress).** Stress run 1 on
windows-2025 in 49234391147 exited 0 without the click, Hebrew typing, keys
and UI stages: the launcher took frame 3 as the click's frame and frame 3
was the first frame's picture (hash 01b21f2c). `HostActivityLauncher` took
the first frame committed after the poll that saw the listener's new text,
but with HWUI a frame is drawn on the RenderThread after the UI thread has
moved on, and the frame recorded for the button's release, before the
listener ran, was committed after that poll. In the 19 other stress runs
read (49169805756 and 49181225572 on main, and that run, both hosts) the
click's frame was the 4th or 5th: the race was won, not absent; the typed
and keys checks had the same race (a stale frame there shows part of the
edit and passed). `DrawnFrame` now marks the first traversal whose
pre-draw sees the new state and waits until that traversal's frame is
committed (the frame commit callback, run after the swap, which commits
the frame to the layer here; with software rendering a message after the
traversal). In the three gates the typed frame came two frames after that
traversal's count more than once (frame 9, drawn after 7): the stale frame
in between is now never taken. The checks on the frames, the stress count
and the timeouts are unchanged; nothing is retried.

**Again in beta 6 (run 50963639760, both hosts, CPU).** The decoder filled the
500 ms buffer within 20 ms of the sound's start, before a position past AAC's
21 ms encoder delay had played. NuPlayer's one anchor attempt was negative and
rejected ("reject anchor time since it is negative"), its next is at least
20 ms later and only while it writes, so the clock again had no anchor for
250 ms and pictures 1-6 were dropped. The sink now takes at most 100 ms of a
run of sound until 25 ms of it have played (`startAllowance`,
`mediacodec/jni/audio_output.cpp`); NuPlayer returns after half of what is
pending and anchors then. NuPlayer's sources stay unchanged.

**Pictures late at the start: the decoders' temporary files (22 December
2026).** The step still failed now and then. Read again: the logs of 16 runs
since 2cbae59 (both hosts, CPU and GPU: 64 passes). 6 were over a limit, not
only windows-2025 with CPU drawing: 50968890400 (2025 CPU, skew 54 ms),
50971654518 (2025 GPU, 28 pictures), 50973254494 (2022 CPU, 28 pictures; 2025
GPU, skew 79), 50975080864 (2025 CPU, skew 66, 1 late) and 50980332368 (2025
CPU, skew 91, 4 late). Three causes:

1. *Both decoders stand still* (4 of the 6), for 60-500 ms within the first
   tenths of a second. In 50980332368 pictures 1-4 were rendered
   (`render=1`), though released 80-167 ms late: the player's renderer, which
   drops what is over 40 ms late when it decides, had decided in time, and the
   video decoder's looper passed them on only at 228 ms; no sound was
   decoded meanwhile either. (So it was not the player's renderer thread, as
   first thought.) What the two decoder chains share, and no thread that went
   on uses, is the linear block of each access unit and each decoded sound
   buffer: a temporary file, created, extended, mapped and deleted through
   the file system and its filters, over 100 of them in the first 60 ms. Sound
   buffers also came 3-3.5 ms apart, though decoding one takes about 0.1 ms.
   The stall's place is certain; that the files caused it is inferred (no
   run timed them), and a decoder thread without a processor is not excluded.
   The heap is memory now (above).
2. *No anchor on the sound for 250 ms* (skew 79, and part of the dropped
   pictures). NuPlayer tries to anchor its clock only when it begins to write
   a decoded buffer, at most every 20 ms. A try at 28 ms came too early (the
   encoder delay), and the sink's limit ended with the next write after 25 ms
   of sound, 19 ms later: the other 400 ms were taken without a try. The
   limit now ends with the try itself, and until then is 100 ms ahead of what
   has played (`startAllowance`).
3. *The sound starts after the pictures* (skew 54). The first picture starts
   the clock, the sound corrects it. The audio output was opened only with
   the first track: in 9 of 68 passes the server took the first frame 5-45 ms
   after it was written (median: at once), and of those 9 five had a skew of
   35 ms or more, two over the limit. The output now opens when the player
   gets its data source (`androdos::audio::openOutput`), so a player's first
   sound does not wait for Windows' audio endpoint either.

Two differences from a device made each of these worse and are gone too:
libutils' `Threads.cpp` drops a thread's priority on Windows, so NuPlayer's
loopers (`ANDROID_PRIORITY_AUDIO`) and the components' (`_VIDEO`) competed
with the drawing as equals (`windows-threads.patch` applies raised
priorities, with `media_host.cpp`'s levels; the Surface renderer has
SurfaceFlinger's), and timed waits ended at Windows' 15.6 ms tick (1 ms ticks
while a player plays or the mixer has sound: `timer_resolution.h`).
NuPlayer's sources, the limits and the checks are unchanged.

For the next failure, should one come: `ANDRODOS_VIDEO_FRAME` has the
processors' idle time and the process's own (`idle_us`, `cpu_us`; over a
gap, idle grows if the threads waited and does not if they had no
processor), `ANDRODOS_MEDIA_CODEC_STATS` the time spent making input blocks
(`block_us`, `block_max_us`) and the longest work (`work_max_us`, which for
video includes the wait for display order), `ANDRODOS_AUDIO_OUTPUT` the
output's opening (`open_us`), `ANDRODOS_PLAYER_AUDIO_CLOCK event=anchored`
the accepted try. The first and third are in report.json as `timing_lines`.

### Fixtures

`scripts/media-video-fixture.py` synthesizes 30 frames of 320x240 in YUV
4:2:0 with integer arithmetic (no recording, no third-party material) and
encodes them with the distribution's FFmpeg, pinned by its version line
(6.1.1-3ubuntu5) and every output's SHA-256
(`art/framework/media-video-fixture.lock.json`), in the CI jobs that use
them. FFmpeg is used in CI only, never built into or shipped with
AndroDos. The VP9 clip was first made with an Opus track: CI's libopus gave
a different encode of the same chord than the local build (same size,
other bytes; run 48301622455), so the VP9 clip is now video only and its
pin moved with that change (the AVC clip keeps its AAC track, which CI
reproduces).

### Licences of the milestone 3 sources

| Component | Licence | Notes |
|---|---|---|
| libavc (H.264 decoder) | Apache-2.0 | **H.264 is patent-encumbered** (Via LA AVC pool): like AAC, shipping `c2.android.avc.decoder` in a Windows installer needs the owner's decision |
| libvpx (VP8, VP9) | BSD-3-Clause | with Google's patent grant (PATENTS file) |
| libgav1 (AV1) | Apache-2.0 | AV1 royalty-free (AOMedia patent licence) |
| libwebm | BSD-3-Clause | |
| libogg | BSD-3-Clause (Xiph.Org) | |
| libmediaplayerservice (NuPlayer), libmedia, libstagefright, frameworks/base media JNI | Apache-2.0 | |
| FFmpeg | LGPL/GPL | CI only, to make and check the fixtures; never built into or shipped |

No source with an unclear licence was added; the FDK-AAC question
(milestone 2) is unchanged and still open. Their notices (with libvpx's and
libwebm's PATENTS) are in `packaging/THIRD-PARTY-NOTICES.txt` too.

### Gaps (third milestone)

- MediaPlayer's sink starts its track from the minimum buffer, not from
  its whole buffer as AOSP's AudioOutput does (host choice, below); the
  host track's timestamps are the server's (the capture sink presents what
  it takes; WASAPI's queued frames are not subtracted, and the renderer is
  reset when no track plays, which cuts the last queued milliseconds).
- Video pictures reach the window through a CPU conversion (libyuv) and
  the compositor's CPU composition (also with the GPU presenter): no
  zero-copy path (YUV textures, a D3D11 video processor) yet.
  `TextureView` and `SurfaceTexture` take a decoder's pictures through the
  same queue (GPU-HOST.md); `ImageReader` on a codec is not served.
- Decoders: no HEVC, MPEG-4/H.263. Encoders: AAC and H.264 only
  (CAMERA-HOST.md, "Recording video"). Extractors: no MPEG-2 TS/PS.
- MediaPlayer: files and descriptors (and `MediaDataSource`) only; http(s),
  HLS and RTSP fail `prepare`; timed text events carry no data across the
  in-process service; `MediaSync` and `JetPlayer` are absent and say so; a
  playback speed other than 1 is refused.
- ExoPlayer/Media3 was not run (it uses MediaCodec with a Surface, the
  path the gate covers, but no Media3 app is in the gate).

## MediaMetadataRetriever (beta 11)

`android.media.MediaMetadataRetriever` is the original JNI, `StagefrightMetadataRetriever`,
`FrameDecoder` and `ColorConverter` (`media-codec-inputs.lock.json`;
`windows-media-retriever-jni.patch`, `windows-media-retriever.patch`), over the same
extractors and codecs. The service's side, album art included, is in this process:
`windows/mediacodec/retriever/metadata_retriever.cpp`. Files, descriptors and
`MediaDataSource`; `setDataSource` of an http(s) URL fails (no media HTTP service).
No HEIC or HEVC, and an HDR picture is not tone-mapped.
`MediaCodecList::findMatchingCodecs` gives every software codec of the type; one that
cannot take the format refuses it in `configure`.

## Camera

An app's camera is the PC's webcam when the user allows it: CAMERA-HOST.md.
`art/framework/windows/camera_runtime.cpp` (media profile, every entry through
`MAKE_JNI_NATIVE_METHOD`) binds the natives of `android.hardware.Camera` to it.
On a PC without a webcam each answers as the original JNI does when the service
reports no camera: `getNumberOfCameras()` is 0, `getCameraInfo` throws "Unknown
camera ID", `Camera.open(id)` throws and `Camera.open()` returns null. (Until
then every PC was such a device; Open Camera had stopped on
`UnsatisfiedLinkError`, matrix run 50664023962.)

## The microphone (beta 7)

An app records only after the Windows user allowed it (DEVICE-ACCESS.md). The
AppContainer gets no `microphone` capability and the app's process never opens a
device: the engine's process does, and hands over sound.

```
AudioRecord / MediaRecorder / OpenSL ES           the app's process
  host AudioRecord (audio_record.cpp), microphone_client.cpp
        | requests and answers (pipes), PCM (shared memory and an event)
MicrophoneBroker (engine/src/microphone.cpp)      the engine's process
  device_allowed(home, Microphone), then WASAPI shared-mode capture
```

- **Broker.** One per run-app. The app's side gets four inherited handles
  (`ANDRODOS_MICROPHONE`): requests, answers, a section and an event. The
  protocol (`engine/src/microphone_protocol.h`, portable, tested by
  `engine/tests/microphone_tests.cpp`) has info, start and stop, 32-byte requests
  and 16-byte answers; every field is checked, and an invalid request ends the
  broker's service. The section holds four rings of 512 KiB; the engine writes
  them and keeps its own positions, so nothing the app writes there moves the
  engine's pointers; the app checks the header it reads.
- **When.** The default capture device (Windows' communications device for
  `VOICE_COMMUNICATION`) is opened at start and closed at stop, so Windows' own
  microphone indicator is on exactly while the app records. The decision is read
  at every start and once a second while the app records: taken back, the device
  is closed and the app hears silence, as on Android. When the app's process ends,
  all recordings end.
- **Formats.** 4-192 kHz, mono or stereo, 16-bit or float; Windows converts
  (`AUTOCONVERTPCM`). Other formats are converted in the app. A device that
  disappears gives silence and is opened again when there is one.
- **AudioRecord.** The original JNI over the host's libaudioclient class: minimum
  buffer of two 20 ms periods, blocking and non-blocking reads of every kind,
  overruns, markers, periodic callbacks, timestamps, session ids, the routed
  device. A PC without a microphone answers as a device without one:
  `ERROR_BAD_VALUE`, no `FEATURE_MICROPHONE`, no input device. Without the
  decision the recorder is `STATE_UNINITIALIZED` and `MediaRecorder.setAudioSource`
  throws, as Android answers without the permission. An app for API 22 or older
  asks at that moment (from its main thread: this start fails and the question
  shows; the next one is answered).
- **Audio service.** The microphone's mute, the app's own active recordings and
  their callbacks, the microphone as an input device (`TYPE_BUILTIN_MIC`, without
  the hardware's name).
- **MediaRecorder** (its pictures: CAMERA-HOST.md, "Recording video"): the original JNI and client over an in-process
  recorder (`mediacodec/jni/media_recorder.cpp`): AAC-LC, HE-AAC and AAC-ELD in
  MP4 and 3GP, and AAC-LC and HE-AAC in ADTS, with pause, limits, amplitude and location. The encoder
  is the FDK AAC encoder of the external/aac snapshot already pinned for the
  decoder; the files are MediaMuxer's. **Missing:** AMR-NB and AMR-WB (their encoders are
  not in the snapshot; `prepare()` fails), Opus and Vorbis, the next output file.
  `AudioEncoder.DEFAULT` is AAC (AMR-NB on Android).
- **MediaCodec's AAC encoder**, `c2.android.aac.encoder` (alias
  `OMX.google.aac.encoder`): the same encoder, 8 to 48 kHz, one or two channels,
  16-bit input; no ADTS output.
- **OpenSL ES:** an audio recorder into a simple buffer queue (NDK-HOST.md).
  AAudio is not served. WebView pages stay denied the microphone.
- **Log.** `ANDRODOS_MICROPHONE start|stop|lost ...` of the engine: stream, rate, channels, answer,
  frames. Never sound, never the device's name.
- **Test tone.** `ANDRODOS_MICROPHONE_TEST=1` in the engine's environment replaces
  the device: a 1000 Hz sine from the recording's first frame, a quarter of full
  scale in the first channel (8192 of 32768), half of that in the second. The user's
  decision is still required. `=2` is the same with a rest in every second
  (CAMERA-HOST.md, "The test source").

Checks: `androdos-microphone-tests` (CTest `microphone-protocol`);
`media-codec-build.py --target linux` records the tone through the encoder and the
muxer into six files and decodes them with the original decoders (length, level at
1000 Hz); `scripts/microphone-windows-tests.py` (microphone gate). Not run on
Windows yet (22 December 2026), and no real microphone was heard.

## The media index (22 December 2026)

`HostMediaProvider` answers the `media` authority (MediaStore) over the app's
own shared storage (`/storage/emulated/0`): images, video, audio and
downloads, indexed in memory from the files there; inserting (for example
`MediaStore.Downloads`) makes the file, `IS_PENDING` hides it until done. It
never sees the user's Windows folders. The manager's "העתקת קבצים מהמחשב
לאפליקציה…" copies files into the app's Download folder, where VLC and others
find them.

## Media sessions and routes (after the owner's beta 7 test, 22 December 2026)

`HostMediaSessionService` keeps the whole session: the queue
(`MediaSession.setQueue` sends it through a binder of its own, which was null
and ended the app), its title, extras, events, every transport control, media
buttons and the volume. `HostMediaRouterService` (`media_router`) has one route,
the PC's own sound, always selected: apps that can cast open with MediaRouter or
MediaRouter2 and failed without the service. No other device is ever found.
`HostVpnManager` (`vpn_management`) never prepares an app: the question of
`VpnService.prepare` is answered as a user who refused.
Checks `bitmap_parcel` and `media_router` of `samples/art-apps`.

## The buttons of headphones and keyboards (after the owner's word on Bluetooth earbuds, 24 December 2026)

A press on earbuds changes nothing in Windows' sound: it is a command (play, pause, next) that Windows gives to the program whose
media controls (`SystemMediaTransportControls`) played last, as it does with the media keys of a keyboard. The volume needs no
program. AndroDos had no such controls, so a press reached no app.

- **App side** (`HostMediaControls`, called by `HostMediaSessionService`): of the app's active media sessions the one that played last
  is current. Its state, title and artist go to the engine on a thread of their own, only when they change; before an app first
  plays nothing is opened. A button comes to the session as MediaSessionService sends it: the key down and up, through
  `ISessionCallback.onMediaButton`, from the system (`isTrusted` says so of nobody else).
- **Engine side** (`engine/src/media_controls.cpp`, outside the AppContainer, over a pair of pipes like the notifications'): the controls of a window
  that is never shown, with the identity of the app's own windows. The texts are bounded and cleaned, and never logged.
- Windows shows the title and the artist beside the volume and on the lock screen, and other programs on the PC can ask for them,
  as with every player.
- An app without a media session (some games and simple players) gets no button. Pictures, the place in the song and seeking are not passed on.
- **Check:** `media_run` in `scripts/apps-windows-tests.py` with `samples/art-apps/MediaKeys.java`: what Windows shows, pause and stop through Windows'
  own interface, and the media keys. Run [51673540255](https://github.com/4pdara/androdos/actions/runs/51673540255): on windows-2025 every
  button reached the app and Windows showed what it played. On windows-2022 Windows' own interface did, the keys did not. The app's window kept
  them, which was a fault (it leaves the volume and media keys to Windows now, `windows_key` in `framework_surface.cpp`), but that was not the reason: **Windows Server 2022 gives the media keys to no player at all**, not to Windows'
  own (`Windows.Media.Playback.MediaPlayer`) either, whatever its window and identity, while windows-2025 gives them to every one
  ([51694388890](https://github.com/4pdara/androdos/actions/runs/51694388890), `tools/research/media-keys`). So the check presses the buttons through Windows' own controls there, and the keys on
  Windows 11 and later. **The media keys on a real Windows 10 are not checked**, and real earbuds are for a person to try.

## A decoder and its Surface

Two things that Android's `MediaCodec` does and players rely on (found by MDY's videos, REPORTS.md):

- **The size.** On Android the decoder decides the size of the buffers it queues. A window's layer scales them, so here a picture is scaled to the size of the window's queue before it is posted. An `ImageReader` gets the picture in the
  video's own size, whatever size it was made with: Flutter's video player makes it 1x1. An encoder's input Surface keeps the size it was configured with, and the picture is scaled to it.
- **The pace.** Android's software decoders have about 16 output buffers, and wait when the player holds them. Here a decoder's input buffers stay with it while 12 pictures wait for the player or are with it, or 20 together with
  those still in the decoder (`kMostPictures`, `kMostInVideo`); at the start, before the first picture, up to 24 frames go in, as a decoder may need 17 of them for it. Sound decoders have no such limit (their buffers are small).

**A PC that draws slower than the video runs** (25 December 2026, after beta 16): pictures waited in a queue without a limit (`SurfaceRenderer`), and the picture fell behind the sound. Now a window leaves out a picture when the next one is
due as well, as `BufferQueueConsumer::acquireBuffer` does; an `ImageReader` gets them all, as on Android. `ANDRODOS_VIDEO_RENDER` says how many (`dropped`). Check on Linux: `media-codec-reference --play-slow` with a window that needs 150 ms for
a picture: before, 6 and 7 pictures of a second's video came after the end of the sound; now none, and 8 are shown on time. On Windows the media player gate passes on both servers and goes on asking for every picture there (full gate [51773744955](https://github.com/4pdara/androdos/actions/runs/51773744955)); a slow PC itself was not measured.

Check: `video_images` (`samples/art-apps/VideoImages.java`), a reader of 1x1, `PRIVATE` with callbacks and `YUV_420_888` without; and `media-codec-reference --pace` on Linux, with the clips of the media tests: at most 24 pictures for a client
that gives none back, and every picture for one that keeps none, one or three. The first form of the limit counted only the pictures that were out, and 44 to 46 came on Windows (51694810680); the present one passes on Linux and, on both servers, on Windows ([51701967282](https://github.com/4pdara/androdos/actions/runs/51701967282)). MDY itself has not run with it: its file is not taken to GitHub.

## Text to speech

In a file of its own: [SPEECH-HOST.md](SPEECH-HOST.md).

## Which device plays (`getAudioDevicesForAttributes`)

`HostAudioService` answers with one device: the first output, or for voice the communication device. The default answer was null,
which Media3 (ExoPlayer) does not expect: every stream ended in an error. Check: `audio_devices` in the apps fixture.
