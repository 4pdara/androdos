# The PC's camera for apps

The camera's part of [DEVICE-ACCESS.md](DEVICE-ACCESS.md) (the user's decision,
the rules on what may be kept). The two uses that decide what is built: taking a
photo, and scanning a barcode with a preview. The stages at the end say what is
in the repository; nothing here has run on Windows until that stage's evidence
says so.

## What the two uses need

| Path | Preview | Pictures the app reads | Photo |
| --- | --- | --- | --- |
| Camera1 (`android.hardware.Camera`), old scanners | `SurfaceHolder` or `SurfaceTexture` | `PreviewCallback`, NV21 | `takePicture`, JPEG |
| Camera2, CameraX | `SurfaceView` or `TextureView` surface | `ImageReader` YUV_420_888 | `ImageReader` JPEG |

Already there: `SurfaceTexture` and the compositor's queues
(`surface_texture.cpp`, `texture_queue.h`, `framework_surface.cpp`), which take
whole pictures from a producer through the native window bridge, as the video
decoder's do. Missing before this work: `ImageReader` (every native), an
`ICameraService`, the `CameraMetadata` natives, and a source of pictures.

## The parts

```
webcam -> engine process (camera.cpp) -> shared ring, NV21 -> app process (camera_host.cpp)
                                                                 -> preview surfaces, ImageReader
                                                                 -> HostLegacyCamera (Camera1)
                                                                 -> HostCameraService (Camera2)
```

**The engine** (`engine/src/camera.cpp`, `camera_frame.h`). One `CameraBroker` for
a run, outside the AppContainer; two inherited pipes, `ANDRODOS_CAMERA`. The app
writes `cameras`, `open <w> <h> <fps>` or `close`. `open` reads the user's decision
anew each time, then opens the first webcam that gives colour pictures with Media
Foundation's source reader (loaded at first use, so Windows N starts without it),
in the webcam's own format nearest to the request. The engine converts to the
size asked for (the middle of the picture, scaled, as Android cuts a stream) and
to NV21, and writes it into a ring of four pictures. The ring is one section of
fixed size made at the first open; the app gets a handle that can only read it
and an event it can only wait for, so nothing the app does reaches the memory the
engine writes. A picture's slot carries its number, zero while it is written: a
reader that was overtaken takes the newer one. The webcam closes at `close`, when
the pipe closes and when the app's process ends.

While the camera is open the engine reads the decision once a second. When the user
took it back, the engine closes the webcam at once, whatever the app does, writes
`ANDRODOS_CAMERA allowed=withdrawn` and gives black pictures at the same rate, as
Android's privacy switch does: the app keeps its camera and hears of no error. When
the user allows it again the webcam opens again (`allowed=again`) and its pictures go
on in the same preview; if another program holds it by then, ten tries a second
apart, then the app loses the camera. (Until beta 7 the app lost it at the block, and
apps froze on the last picture and stayed so.) An app that had the camera in this run
may start a preview anew while it is blocked, also black; opening a camera anew is
refused by the camera service.

**The app's process** (`art/framework/windows/camera_host.cpp`, `HostCamera.java`)
maps the ring, copies out the newest picture and gives it to surfaces.

**ImageReader** (`image_reader.cpp`): a queue of the compositor whose pictures go
to the reader instead of a window. YUV_420_888 planes are as most phones have them
(V and U in turn, pixel stride 2), JPEG is one plane of exactly the file's bytes.
A camera's picture is dropped when the app holds every image; other producers
replace the oldest one waiting.

## What an app sees

Two cameras on the one webcam, as Android's emulator has them: id `0` faces back
(`Camera.open()` without a number, scanners, CameraX's `DEFAULT_BACK_CAMERA`), id `1`
faces the user (selfies, calls). `FEATURE_CAMERA_ANY`, `FEATURE_CAMERA` and
`FEATURE_CAMERA_FRONT` are all there. Both have sensor orientation 0, fixed focus and
no flash, and give the same picture; only the front one's preview is mirrored, never
the pictures for reading and photos, as on Android. Without a webcam there is no
camera at all, as before.

One of them is open at a time, and `getConcurrentCameraIds` is empty. Opening the
other one meanwhile fails as Android's camera service makes it for cameras that
cannot run together in one app: `CameraAccessException` with `MAX_CAMERAS_IN_USE`, or
"Fail to connect to camera service" from Camera1. Its availability is not reported as
changed, as there. Opening the same one again fails too (`CAMERA_IN_USE`); Android
would close the first one instead.

When the user takes the permission back while a camera is open, the app hears that
the camera was taken from it: Camera1's `onError` with `CAMERA_ERROR_EVICTED`,
Camera2's `onError` with `ERROR_CAMERA_DISABLED`, as Android 16. After that it cannot open one ("Fail to connect to camera
service", `SecurityException`). The same is told when the decision changed between
opening the camera and its first picture; Camera1's `startPreview` then throws.

The sizes offered are fixed (up to 1920x1080). A smaller webcam's picture is
scaled up. Photos have no EXIF position; the bytes hold no name of the webcam.

If Windows' own privacy setting keeps desktop programs from the camera, opening
fails as a camera that is disabled, and a message says which setting it is.

## Camera1

`Camera.open(id)` asks `HostDeviceAccess.use` (which asks the user for an app of
API 22 or older) and opens no webcam yet; `HostCameraLoop`, one thread for an opened
camera, opens it at the first preview, in the larger of the preview's and the
photo's size, and closes it two seconds after the last picture was wanted, at
`release` and with the app. `startPreview` returns at the first picture, or throws
"startPreview failed" as Android does. `takePicture` uses the next picture of the
preview, ends the preview and compresses the photo itself; `rotation` turns its
pixels. `setDisplayOrientation` turns the preview. Focus is fixed, so `autoFocus`
succeeds at once; a focus, flash or white balance mode the camera does not list is
ignored, a size it does not list fails. Smooth zoom and face detection fail as they
do on a camera without them.

## Camera2

`HostCameraService` is `media.camera`; `HostCameraUser` is one opened camera: its
streams, the requests waiting and the repeating one. One picture answers one
request; its image and its result carry the same time. The app is told things on a
thread of its own, because `CameraDeviceImpl` calls the service with the lock its
callbacks take. The webcam opens with the first request, in the largest stream's
size (a wide picture when the streams' shapes differ), and closes as under Camera1.
What fails then arrives as `onError` or `onDisconnected`.

The camera calls itself LIMITED: automatic exposure and white balance, fixed focus,
no flash, zoom, RAW, reprocessing, high speed or shared sessions. Focal length,
aperture and sensor size are a usual webcam's, since Windows does not tell them.
`JPEG_ORIENTATION` turns the photo's pixels. A picture for a reader whose images the
app all holds is reported as a lost buffer; a repeating request whose surface is gone
is stopped. The metadata natives (`camera_metadata.cpp`) keep a table of tag and
bytes; the tags come from the platform's own list (`camera_metadata_tags.inc`).

`CamcorderProfile` answers that there is no profile, since no video can be recorded;
`SCALER_MANDATORY_STREAM_COMBINATIONS`, which the framework derives from it, is
therefore null. Extensions (`CameraExtensionSession`) and `DngCreator` are not here.

## The test source

`ANDRODOS_CAMERA_TEST=1` in the engine's environment gives a known picture
instead of a webcam (`test_picture` in `camera_frame.h`): red and green above blue
and white, and a black square that moves 8 pixels with every picture. The user's
decision is needed all the same. The app's process never sees the variable.

## Not here: recording video

Recording needs an encoder that takes a camera's surface, which nothing in AndroDos
has: `MediaRecorder` records sound only (MEDIA-HOST.md, "The microphone"). It would
need `MediaCodec.createInputSurface` or `MediaRecorder`'s video source over Media
Foundation's H.264 encoder, and an MP4 file of picture and sound. `ImageReader`'s
producer side is what the encoder's surface could
be built on.

## Stages

| Stage | State |
| --- | --- |
| 1. The engine's broker | written; protocol, ring and pictures checked off Windows |
| 2. ImageReader | written; compiled and linked into the resource module; its checks run in the camera gate |
| 3. Camera1 | written; compiled, linked and its method tables compared with the classes; its checks run in the camera gate |
| 4. Camera2 | written; compiled, linked and its method tables compared with the classes; sessions, requests and results of the original framework classes run on a desktop JVM against stand-ins for the webcam and the surfaces; its checks run in the camera gate |
