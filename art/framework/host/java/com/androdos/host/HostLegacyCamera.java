// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.graphics.SurfaceTexture;
import android.hardware.Camera;
import android.view.Surface;

import java.io.IOException;
import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * {@code android.hardware.Camera} over the PC's webcam (CAMERA-HOST.md): what
 * the camera service and its device do for one opened Camera. The original
 * class's natives (art/framework/windows/camera_runtime.cpp) call the static
 * methods with the token that {@link #setup} gave its object; events go back
 * through its own postEventFromNative. A fixed-focus camera without a flash:
 * a focus, flash or scene mode it does not have is ignored, a size it does not
 * have fails, as setParameters does.
 */
final class HostLegacyCamera extends HostCameraLoop {
    private static final int EACCES = 13;
    private static final int ENODEV = 19;
    // Camera.java's CAMERA_MSG_*.
    private static final int ERROR = 0x001;
    private static final int SHUTTER = 0x002;
    private static final int FOCUS = 0x004;
    private static final int PREVIEW_FRAME = 0x010;
    private static final int POSTVIEW_FRAME = 0x040;
    private static final int RAW_IMAGE = 0x080;
    private static final int COMPRESSED_IMAGE = 0x100;
    private static final int SERVER_DIED = 100;
    private static final int DISABLED = 3;  // the app hears CAMERA_ERROR_EVICTED, or this if it asked for details
    private static final int PENDING = -1;

    private static HostLegacyCamera current;
    private static long tokens;

    private final Object camera;  // WeakReference<Camera>
    private final long token;
    private final Map<String, String> parameters = defaults();
    private Surface preview;
    private boolean previewOwned;  // made here from a SurfaceTexture
    private Surface callbackSurface;
    private boolean previewing;
    private boolean callback;
    private boolean withBuffers;
    private final ArrayDeque<byte[]> buffers = new ArrayDeque<>();
    private int photo;  // CAMERA_MSG_* wanted of a photo not yet taken
    private Surface recorded;  // a video encoder's input, while MediaRecorder records
    private int[] recordedSize;  // {width, height, pictures a second}
    private int degrees;
    private int started = HostCamera.OPENED;

    private HostLegacyCamera(Object camera, int id, long token) {
        super(id, "AndroDos camera");
        this.camera = camera;
        this.token = token;
    }

    /** Camera.postEventFromNative. */
    private static native void event(Object camera, int what, int arg1, int arg2, Object data);

    // ---- android.hardware.Camera's natives.

    static int count() {
        return HostCamera.number();
    }

    static boolean info(int id, Camera.CameraInfo info) {
        if (!HostCamera.exists(id)) {
            return false;
        }
        info.facing = id == HostCamera.FRONT ? Camera.CameraInfo.CAMERA_FACING_FRONT : Camera.CameraInfo.CAMERA_FACING_BACK;
        info.orientation = 0;
        info.canDisableShutterSound = true;
        return true;
    }

    /** The token of the opened camera, or a negative errno: EACCES for every refusal, as the original JNI. */
    static long setup(Object camera, int id) {
        if (!HostCamera.exists(id)) {
            return -ENODEV;
        }
        if (!HostCamera.allowed()) {
            HostLog.record("camera1.open denied");
            return -EACCES;
        }
        HostLegacyCamera made;
        synchronized (HostLegacyCamera.class) {
            made = new HostLegacyCamera(camera, id, ++tokens);
            int result = made.begin();
            if (result != HostCamera.OPENED) {
                HostLog.record("camera1.open " + id + " -> " + result);
                return -EACCES;
            }
            current = made;
        }
        HostLog.record("camera1.open " + id);
        return made.token;
    }

    private static HostLegacyCamera of(long token) {
        synchronized (HostLegacyCamera.class) {
            if (current == null || current.token != token) {
                throw new RuntimeException("Camera is being used after Camera.release() was called");
            }
            return current;
        }
    }

    static void release(long token) {
        HostLegacyCamera camera;
        synchronized (HostLegacyCamera.class) {
            if (current == null || current.token != token) {
                return;
            }
            camera = current;
            current = null;
        }
        camera.end();
        camera.show(null, false);
        camera.record(null, null);
        HostLog.record("camera1.release");
    }

    private void show(Surface surface, boolean owned) {
        Surface old;
        synchronized (this) {
            old = previewOwned ? preview : null;
            preview = surface;
            previewOwned = owned;
        }
        if (old != null) {
            old.release();
        }
    }

    static void setPreviewSurface(long token, Surface surface) {
        of(token).show(surface, false);
    }

    static void setPreviewTexture(long token, SurfaceTexture texture) {
        of(token).show(texture == null ? null : new Surface(texture), texture != null);
    }

    static void setPreviewCallbackSurface(long token, Surface surface) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            camera.callbackSurface = surface;
        }
    }

    static void startPreview(long token) {
        of(token).startPreview();
    }

    private void startPreview() {
        int result;
        boolean interrupted = false;
        synchronized (this) {
            if (previewing) {
                return;
            }
            previewing = true;
            started = PENDING;
            notifyAll();
            // Until the first picture: the caller learns whether the webcam opened.
            long end = System.nanoTime() + 25_000_000_000L;
            while (started == PENDING && System.nanoTime() < end) {
                try {
                    wait(100);
                } catch (InterruptedException e) {
                    interrupted = true;
                }
            }
            result = started;
            if (result != HostCamera.OPENED) {
                previewing = false;
            }
        }
        if (interrupted) {
            Thread.currentThread().interrupt();
        }
        if (result != HostCamera.OPENED) {
            throw new RuntimeException("startPreview failed");
        }
    }

    static void stopPreview(long token) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            camera.previewing = false;
            camera.photo = 0;
        }
    }

    static boolean previewEnabled(long token) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            return camera.previewing;
        }
    }

    static void setHasPreviewCallback(long token, boolean installed, boolean manualBuffer) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            camera.callback = installed;
            camera.withBuffers = manualBuffer;
            if (!manualBuffer) {
                camera.buffers.clear();
            }
        }
    }

    static void addCallbackBuffer(long token, byte[] buffer, int type) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            if (buffer != null && type == PREVIEW_FRAME) {
                camera.buffers.add(buffer);
            }
        }
    }

    static void autoFocus(long token) {
        of(token).tell(FOCUS, 1, null);  // fixed focus: it is where it always is
    }

    static void takePicture(long token, int types) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            if (!camera.previewing) {
                throw new RuntimeException("takePicture failed");
            }
            camera.photo = types == 0 ? COMPRESSED_IMAGE : types;
            camera.notifyAll();
        }
    }

    // ---- MediaRecorder (art/framework/windows/mediacodec/jni/media_recorder.cpp).

    static boolean allowed() {
        return HostCamera.allowed();
    }

    /** A camera for a recorder the app gave none: its token, or a negative errno. */
    static long openRecorder(int id, Surface preview) {
        long token = setup(null, id);
        if (token > 0 && preview != null) {
            of(token).show(preview, true);
        }
        return token;
    }

    /**
     * Every picture goes to a video encoder too, as the camera sees it (its
     * preview starts if there is none), until this is called without a surface.
     */
    static boolean record(long token, Surface surface, int width, int height, int fps) {
        HostLegacyCamera camera;
        synchronized (HostLegacyCamera.class) {
            camera = current != null && current.token == token ? current : null;
        }
        if (camera == null || surface != null && !HostCamera.offered(width, height)) {
            if (surface != null) {
                surface.release();
            }
            return false;
        }
        camera.record(surface, surface == null ? null : new int[] {width, height, Math.max(1, Math.min(60, fps))});
        HostLog.record("camera1.record " + (surface == null ? "off" : width + "x" + height));
        if (surface != null) {
            try {
                camera.startPreview();
            } catch (RuntimeException e) {
                camera.record(null, null);
                return false;
            }
        }
        return true;
    }

    private void record(Surface surface, int[] size) {
        Surface old;
        synchronized (this) {
            old = recorded;
            recorded = surface;
            recordedSize = size;
            notifyAll();
        }
        if (old != null) {
            old.release();
        }
    }

    /** To the app's Camera; a recorder's own has none. */
    private void tell(int what, int arg1, Object data) {
        if (camera != null) {
            event(camera, what, arg1, 0, data);
        }
    }

    static void setDisplayOrientation(long token, int degrees) {
        if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) {
            throw new RuntimeException("set display orientation failed");
        }
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            camera.degrees = degrees;
        }
    }

    static void unsupported(long token, String what) {
        of(token);
        throw new RuntimeException(what + " failed");
    }

    /** What only needs an opened camera: lock, unlock, reconnect, cancelAutoFocus ... */
    static void nothing(long token) {
        of(token);
    }

    static void reconnect(long token) throws IOException {
        of(token);
    }

    // ---- Parameters: Camera.Parameters' text, "key=value;key=value".

    private static String sizes() {
        StringBuilder text = new StringBuilder();
        for (int[] size : HostCamera.SIZES) {
            text.append(text.length() == 0 ? "" : ",").append(size[0]).append('x').append(size[1]);
        }
        return text.toString();
    }

    private static Map<String, String> defaults() {
        String[] pairs = {
            "preview-size", "640x480", "preview-size-values", sizes(),
            "preview-format", "yuv420sp", "preview-format-values", "yuv420sp,yuv420p",
            "preview-frame-rate", "30", "preview-frame-rate-values", "15,30",
            "preview-fps-range", "15000,30000", "preview-fps-range-values", "(15000,15000),(15000,30000),(30000,30000)",
            "picture-size", "1280x720", "picture-size-values", sizes(),
            "picture-format", "jpeg", "picture-format-values", "jpeg",
            "jpeg-thumbnail-width", "0", "jpeg-thumbnail-height", "0", "jpeg-thumbnail-size-values", "0x0",
            "jpeg-thumbnail-quality", "90", "jpeg-quality", "92", "rotation", "0",
            "focus-mode", "fixed", "focus-mode-values", "fixed", "focus-distances", "0.5,1.5,Infinity", "max-num-focus-areas", "0",
            "focal-length", "3.6", "horizontal-view-angle", "60", "vertical-view-angle", "36",
            "whitebalance", "auto", "whitebalance-values", "auto", "antibanding", "auto", "antibanding-values", "auto",
            "effect", "none", "effect-values", "none", "scene-mode", "auto", "scene-mode-values", "auto",
            "exposure-compensation", "0", "min-exposure-compensation", "0", "max-exposure-compensation", "0", "exposure-compensation-step", "0",
            "auto-exposure-lock-supported", "false", "auto-whitebalance-lock-supported", "false", "max-num-metering-areas", "0",
            "zoom-supported", "false", "smooth-zoom-supported", "false", "zoom", "0", "max-zoom", "0",
            "max-num-detected-faces-hw", "0", "max-num-detected-faces-sw", "0",
            "video-snapshot-supported", "true", "video-stabilization-supported", "false", "recording-hint", "false",
        };
        Map<String, String> map = new LinkedHashMap<>();
        for (int i = 0; i < pairs.length; i += 2) {
            map.put(pairs[i], pairs[i + 1]);
        }
        return map;
    }

    /** What the camera says and the app cannot change. */
    private static final Set<String> FIXED = new HashSet<>(Arrays.asList("focus-distances", "max-num-focus-areas", "focal-length", "horizontal-view-angle",
            "vertical-view-angle", "min-exposure-compensation", "max-exposure-compensation", "exposure-compensation-step", "max-num-metering-areas",
            "max-zoom", "max-num-detected-faces-hw", "max-num-detected-faces-sw", "exposure-compensation", "zoom"));

    static String getParameters(long token) {
        HostLegacyCamera camera = of(token);
        StringBuilder text = new StringBuilder();
        synchronized (camera) {
            for (Map.Entry<String, String> entry : camera.parameters.entrySet()) {
                text.append(text.length() == 0 ? "" : ";").append(entry.getKey()).append('=').append(entry.getValue());
            }
        }
        return text.toString();
    }

    static void setParameters(long token, String text) {
        HostLegacyCamera camera = of(token);
        synchronized (camera) {
            Map<String, String> made = new LinkedHashMap<>(camera.parameters);
            for (String pair : text.split(";")) {
                int equals = pair.indexOf('=');
                if (equals > 0) {
                    set(made, pair.substring(0, equals), pair.substring(equals + 1));
                }
            }
            String rate = made.get("preview-frame-rate");  // the older way to say it
            if (!rate.equals(camera.parameters.get("preview-frame-rate")) && made.get("preview-fps-range").equals(camera.parameters.get("preview-fps-range"))) {
                made.put("preview-fps-range", rate + "000," + rate + "000");
            }
            if (number(made.get("preview-fps-range").split(",")[1]) < number(made.get("preview-fps-range").split(",")[0])) {
                throw new RuntimeException("setParameters failed");
            }
            camera.parameters.clear();
            camera.parameters.putAll(made);
        }
    }

    private static void set(Map<String, String> map, String key, String value) {
        if (key.startsWith("gps-") || key.endsWith("-values") || key.endsWith("-supported") || FIXED.contains(key)) {
            return;  // a photo here says no place
        }
        boolean valid = true;
        switch (key) {
            case "preview-size":
            case "picture-size":
                valid = Arrays.asList(sizes().split(",")).contains(value);
                break;
            case "preview-format":
            case "picture-format":
                valid = Arrays.asList(map.get(key + "-values").split(",")).contains(value);
                break;
            case "preview-fps-range": {
                String[] ends = value.split(",");
                valid = ends.length == 2 && number(ends[0]) >= 1000 && number(ends[1]) >= 1000 && number(ends[1]) <= 60000;
                break;
            }
            case "preview-frame-rate":
                valid = number(value) >= 1 && number(value) <= 60;
                break;
            case "rotation":
                valid = Arrays.asList("0", "90", "180", "270").contains(value);
                break;
            case "jpeg-quality":
                valid = number(value) >= 1 && number(value) <= 100;
                break;
            case "focus-mode":
            case "flash-mode":
            case "scene-mode":
            case "whitebalance":
            case "antibanding":
            case "effect": {
                String offered = map.get(key + "-values");
                if (offered == null || !Arrays.asList(offered.split(",")).contains(value)) {
                    return;
                }
                break;
            }
            default:
                break;
        }
        if (!valid) {
            throw new RuntimeException("setParameters failed");
        }
        map.put(key, value);
    }

    private static int number(String text) {
        try {
            return Integer.parseInt(text.trim());
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    private int[] size(String key) {
        String[] parts = parameters.get(key).split("x");
        return new int[] {Integer.parseInt(parts[0]), Integer.parseInt(parts[1])};
    }

    // ---- The webcam's pictures.

    @Override
    int[] wants() {
        if (!previewing) {
            return null;
        }
        // Large enough for a photo too, so that taking one does not open the webcam again.
        int[] shown = size("preview-size");
        int[] taken = size("picture-size");
        int[] larger = shown[0] * shown[1] >= taken[0] * taken[1] ? shown : taken;
        int rate = Math.max(1, number(parameters.get("preview-fps-range").split(",")[1]) / 1000);
        if (recordedSize != null) {
            // A recorder's own camera has nobody else to see it.
            larger = camera == null || recordedSize[0] * recordedSize[1] > larger[0] * larger[1] ? recordedSize : larger;
            rate = Math.max(rate, recordedSize[2]);
        }
        return new int[] {larger[0], larger[1], rate};
    }

    @Override
    void picture(long time) {
        Surface surface;
        Surface second;
        Surface third;
        int[] video;
        int[] size;
        int turned;
        boolean yv12;
        byte[] data = null;
        boolean wanted = false;
        int types;
        int[] photoSize;
        int rotation;
        int quality;
        int bytes;
        synchronized (this) {
            if (!previewing) {
                return;
            }
            started = HostCamera.OPENED;
            notifyAll();
            surface = preview;
            second = callbackSurface;
            third = recorded;
            video = recordedSize;
            size = size("preview-size");
            turned = degrees;
            yv12 = "yuv420p".equals(parameters.get("preview-format"));
            int row = yv12 ? (size[0] + 15) / 16 * 16 : size[0];
            bytes = row * size[1] + (yv12 ? (row / 2 + 15) / 16 * 16 * size[1] : size[0] * size[1] / 2);
            if (callback) {
                if (withBuffers) {
                    data = buffers.poll();
                    wanted = data != null && data.length >= bytes;  // one too small is dropped, as on Android
                } else {
                    callback = false;  // Camera.java asks again when the app has seen this one
                    wanted = true;
                }
            }
            types = photo;
            photo = 0;
            photoSize = size("picture-size");
            rotation = number(parameters.get("rotation"));
            quality = number(parameters.get("jpeg-quality"));
            if (types != 0 && recorded == null) {
                previewing = false;  // a photo ends the preview, but not a video
            }
        }
        if (third != null) {
            HostCamera.post(third, video[0], video[1], 0, false);
        }
        if (surface != null) {
            HostCamera.post(surface, size[0], size[1], turned, id == HostCamera.FRONT);
        }
        if (second != null) {
            HostCamera.post(second, size[0], size[1], 0, false);
        }
        if (wanted) {
            if (data == null) {
                data = new byte[bytes];
            }
            if (HostCamera.copy(data, size[0], size[1], yv12)) {
                tell(PREVIEW_FRAME, 0, data);
            }
        }
        if (types == 0) {
            return;
        }
        if ((types & SHUTTER) != 0) {
            tell(SHUTTER, 0, null);
        }
        if ((types & RAW_IMAGE) != 0) {
            tell(RAW_IMAGE, 0, null);
        }
        if ((types & POSTVIEW_FRAME) != 0) {
            tell(POSTVIEW_FRAME, 0, null);
        }
        if ((types & COMPRESSED_IMAGE) != 0) {
            byte[] file = HostCamera.jpeg(photoSize[0], photoSize[1], rotation, quality);
            HostLog.record("camera1.photo " + photoSize[0] + "x" + photoSize[1] + " " + (file == null ? "failed" : "taken"));
            tell(COMPRESSED_IMAGE, 0, file);
        }
    }

    @Override
    void stopped(int why) {
        boolean running;
        synchronized (this) {
            running = previewing && started == HostCamera.OPENED;
            previewing = false;
            photo = 0;
            started = why;
            notifyAll();
        }
        if (running) {
            tell(ERROR, why == HostCamera.DENIED ? DISABLED : SERVER_DIED, null);
        }
    }
}
