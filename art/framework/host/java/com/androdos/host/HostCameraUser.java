// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.ICameraService;
import android.hardware.camera2.CameraMetadataInfo;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.ICameraDeviceCallbacks;
import android.hardware.camera2.ICameraDeviceUser;
import android.hardware.camera2.ICameraOfflineSession;
import android.hardware.camera2.impl.CameraMetadataNative;
import android.hardware.camera2.impl.CaptureResultExtras;
import android.hardware.camera2.impl.PhysicalCaptureResultInfo;
import android.hardware.camera2.params.OutputConfiguration;
import android.hardware.camera2.params.SessionConfiguration;
import android.hardware.camera2.utils.SubmitInfo;
import android.hardware.camera2.utils.SurfaceUtils;
import android.hardware.common.fmq.MQDescriptor;
import android.os.RemoteException;
import android.os.SystemClock;
import android.util.Range;
import android.view.Surface;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;

/**
 * One camera opened with camera2 ({@link HostCameraService#connectDevice}): its
 * streams, the requests waiting and the repeating one, as CameraDeviceClient
 * and Camera3Device keep them. One picture answers one request, on the
 * camera's thread; what the app is told goes through a thread of its own, since
 * CameraDeviceImpl calls in here with the lock its callbacks take.
 */
final class HostCameraUser extends ICameraDeviceUser.Stub {
    private static final int JFIF = 0x8C20000;  // system/graphics.h HAL_DATASPACE_V0_JFIF
    private static final int WINDOW = 0;
    private static final int READER = 2;
    private static final long IDLE_MS = 20000;
    private static final long IDLE_TOLD_MS = 50;

    private static final class Stream {
        final List<Surface> surfaces;
        final int width;
        final int height;
        final boolean jpeg;
        final boolean mirror;
        final int degrees;

        Stream(List<Surface> surfaces, int width, int height, boolean jpeg, boolean mirror, int degrees) {
            this.surfaces = surfaces;
            this.width = width;
            this.height = height;
            this.jpeg = jpeg;
            this.mirror = mirror;
            this.degrees = degrees;
        }
    }

    private static final class Target {
        final int stream;
        final Surface surface;

        Target(int stream, Surface surface) {
            this.stream = stream;
            this.surface = surface;
        }
    }

    /** One capture asked for. */
    private static final class Shot {
        final int request;
        final int index;
        final boolean repeating;
        final CameraMetadataNative settings;
        final List<Target> targets;

        Shot(int request, int index, boolean repeating, CameraMetadataNative settings, List<Target> targets) {
            this.request = request;
            this.index = index;
            this.repeating = repeating;
            this.settings = settings;
            this.targets = targets;
        }
    }

    private interface Told {
        void to(ICameraDeviceCallbacks callbacks) throws RemoteException;
    }

    private final HostCameraService service;
    private final ICameraDeviceCallbacks callbacks;
    private final ScheduledExecutorService teller = Executors.newSingleThreadScheduledExecutor(new ThreadFactory() {
        @Override public Thread newThread(Runnable work) {
            Thread thread = new Thread(work, "AndroDos camera2 callbacks");
            thread.setDaemon(true);
            return thread;
        }
    });
    private final Loop loop;
    // Guarded by loop.
    private final Map<Integer, Stream> streams = new TreeMap<>();
    private final ArrayDeque<Shot> waiting = new ArrayDeque<>();
    private List<Shot> repeating = Collections.emptyList();
    private long lastRepeatingFrame = NO_IN_FLIGHT_REPEATING_FRAMES;
    private int nextStream;
    private int nextRequest;
    private long nextFrame;
    private long lastTime;
    private boolean working;
    private boolean active;
    private boolean asked;  // whether to tell that it is idle
    private boolean gone;

    HostCameraUser(HostCameraService service, int id, ICameraDeviceCallbacks callbacks) {
        this.service = service;
        loop = new Loop(id);
        this.callbacks = callbacks;
    }

    /** A result of {@link HostCameraLoop#begin}. */
    int open() {
        return loop.begin();
    }

    private void tell(final Told what) {
        if (gone) {
            return;
        }
        teller.execute(new Runnable() {
            @Override public void run() {
                try {
                    what.to(callbacks);
                } catch (RemoteException | RuntimeException e) {
                    HostLog.record("camera2.callback " + e);
                }
            }
        });
    }

    private static CaptureResultExtras extras(Shot shot, long frame, int stream) {
        return new CaptureResultExtras(shot.request, shot.index, 0, 0, frame, 1, stream, null, frame - 1, frame - 1, frame - 1, false, 0);
    }

    private void error(final int code, final Shot shot, final long frame, final int stream) {
        tell(new Told() {
            @Override public void to(ICameraDeviceCallbacks to) throws RemoteException {
                to.onDeviceError(code, extras(shot, frame, stream));
            }
        });
    }

    private void check() {
        if (gone) {
            throw HostCameraService.failure(ICameraService.ERROR_DISCONNECTED, "The camera is closed");
        }
    }

    private boolean nothing() {
        return active && !working && waiting.isEmpty() && repeating.isEmpty();
    }

    /**
     * With the lock: tells once that nothing is under way any more. A moment
     * later: a repeating request that replaces another stops it first, and
     * CameraDeviceImpl would take the camera for idle while the new one runs.
     */
    private void idle() {
        loop.notifyAll();
        if (gone || asked || !nothing()) {
            return;
        }
        asked = true;
        teller.schedule(new Runnable() {
            @Override public void run() {
                synchronized (loop) {
                    asked = false;
                    if (gone || !nothing()) {
                        return;
                    }
                    active = false;
                }
                try {
                    callbacks.onDeviceIdle();
                } catch (RemoteException | RuntimeException e) {
                    HostLog.record("camera2.callback " + e);
                }
            }
        }, IDLE_TOLD_MS, TimeUnit.MILLISECONDS);
    }

    // ---- The webcam's pictures.

    private final class Loop extends HostCameraLoop {
        Loop(int id) {
            super(id, "AndroDos camera2");
        }

        @Override
        int[] wants() {
            if (waiting.isEmpty() && repeating.isEmpty() || streams.isEmpty()) {
                return null;
            }
            // The largest stream, or, for streams of several shapes, a wide picture that all are cut from.
            int width = 0;
            int height = 0;
            Stream largest = null;
            boolean same = true;
            for (Stream stream : streams.values()) {
                same &= largest == null || stream.width * largest.height == largest.width * stream.height;
                largest = largest == null || stream.width > largest.width ? stream : largest;
                width = Math.max(width, stream.width);
                height = Math.max(height, stream.height);
            }
            if (same) {
                return new int[] {largest.width, largest.height, 30};
            }
            int[] wide = {1920, 1080};
            for (int[] size : HostCamera.SIZES) {  // the largest first
                if (size[0] * 9 == size[1] * 16 && size[0] >= width && size[1] >= height) {
                    wide = size;
                }
            }
            return new int[] {wide[0], wide[1], 30};
        }

        @Override
        void picture(long time) {
            final Shot shot;
            final long frame;
            List<Stream> to = new ArrayList<>();
            synchronized (this) {
                if (waiting.isEmpty()) {
                    if (repeating.isEmpty()) {
                        return;
                    }
                    waiting.addAll(repeating);
                    lastRepeatingFrame = nextFrame + repeating.size() - 1;
                }
                Range<Integer> rate = waiting.peek().settings.get(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE);
                if (rate != null && rate.getUpper() > 0 && time - lastTime < 900_000_000L / rate.getUpper()) {
                    return;  // slower than the webcam: this picture is not used
                }
                lastTime = time;
                shot = waiting.poll();
                frame = nextFrame++;
                working = true;
                for (Target target : shot.targets) {
                    to.add(streams.get(target.stream));
                }
                if (!shot.repeating && waiting.isEmpty()) {
                    tell(new Told() {
                        @Override public void to(ICameraDeviceCallbacks to) throws RemoteException {
                            to.onRequestQueueEmpty();
                        }
                    });
                }
            }
            try {
                capture(shot, frame, time, to);
            } finally {
                synchronized (this) {
                    working = false;
                    idle();
                }
            }
        }

        @Override
        void stopped(final int why) {
            synchronized (this) {
                drop();
                working = false;
                idle();
                final int code = why == HostCamera.LOST ? ICameraDeviceCallbacks.ERROR_CAMERA_DISCONNECTED
                        : why == HostCamera.DENIED || why == HostCamera.BLOCKED ? ICameraDeviceCallbacks.ERROR_CAMERA_DISABLED
                        : ICameraDeviceCallbacks.ERROR_CAMERA_DEVICE;
                tell(new Told() {
                    @Override public void to(ICameraDeviceCallbacks to) throws RemoteException {
                        to.onDeviceError(code, new CaptureResultExtras(-1, -1, 0, 0, -1, 0, -1, null, -1, -1, -1, false, 0));
                    }
                });
            }
        }
    }

    private void capture(final Shot shot, final long frame, final long time, List<Stream> to) {
        tell(new Told() {
            @Override public void to(ICameraDeviceCallbacks told) throws RemoteException {
                told.onCaptureStarted(extras(shot, frame, -1), time);
            }
        });
        // The result first: an app may look for it when the image arrives.
        final CameraMetadataNative result = HostCameraService.result(shot.settings, time);
        tell(new Told() {
            @Override public void to(ICameraDeviceCallbacks told) throws RemoteException {
                told.onResultReceived(CameraMetadataInfo.metadata(result), extras(shot, frame, -1), new PhysicalCaptureResultInfo[0]);
            }
        });
        boolean lost = false;
        for (int i = 0; i < to.size(); i++) {
            Stream stream = to.get(i);
            Target target = shot.targets.get(i);
            int taken = -1;
            if (stream != null && stream.jpeg) {
                Integer turned = shot.settings.get(CaptureRequest.JPEG_ORIENTATION);
                Byte quality = shot.settings.get(CaptureRequest.JPEG_QUALITY);
                byte[] file = HostCamera.jpeg(stream.width, stream.height, turned == null ? 0 : (turned % 360 + 360) % 360, quality == null ? 92 : quality);
                taken = file == null ? 0 : HostCamera.postJpeg(target.surface, file, time);
                HostLog.record("camera2.photo " + stream.width + "x" + stream.height + " -> " + taken);
            } else if (stream != null) {
                taken = HostCamera.post(target.surface, stream.width, stream.height, stream.degrees, stream.mirror);
            }
            if (taken != 1) {
                error(ICameraDeviceCallbacks.ERROR_CAMERA_BUFFER, shot, frame, target.stream);
            }
            lost |= taken < 0;
        }
        if (lost && shot.repeating) {
            // Its surface is gone (the view was removed): as Camera3Device, no more of it.
            synchronized (loop) {
                if (!repeating.isEmpty() && repeating.get(0).request == shot.request) {
                    final long last = lastRepeatingFrame;
                    repeating = Collections.emptyList();
                    lastRepeatingFrame = NO_IN_FLIGHT_REPEATING_FRAMES;
                    tell(new Told() {
                        @Override public void to(ICameraDeviceCallbacks told) throws RemoteException {
                            told.onRepeatingRequestError(last, shot.request);
                        }
                    });
                }
            }
        }
    }

    // ---- Requests.

    @Override
    public SubmitInfo submitRequest(CaptureRequest request, boolean streaming) {
        return submitRequestList(new CaptureRequest[] {request}, streaming);
    }

    @Override
    public SubmitInfo submitRequestList(CaptureRequest[] requests, boolean streaming) {
        synchronized (loop) {
            check();
            if (requests == null || requests.length == 0) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Empty request list");
            }
            int id = nextRequest;
            List<Shot> shots = new ArrayList<>();
            for (int i = 0; i < requests.length; i++) {
                if (requests[i].isReprocess()) {
                    throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Reprocessing is not supported");
                }
                List<Target> targets = new ArrayList<>();
                for (Surface surface : requests[i].getTargets()) {
                    targets.add(new Target(stream(surface), surface));
                }
                if (targets.isEmpty()) {
                    throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Request has no target");
                }
                shots.add(new Shot(id, i, streaming, requests[i].getNativeCopy(), targets));
            }
            nextRequest++;
            active = true;
            long last;
            if (streaming) {
                last = lastRepeatingFrame;
                lastRepeatingFrame = NO_IN_FLIGHT_REPEATING_FRAMES;
                repeating = shots;
            } else {
                waiting.addAll(shots);
                last = nextFrame + waiting.size() - 1;
            }
            loop.notifyAll();
            return new SubmitInfo(id, last);
        }
    }

    /** The stream a request's surface belongs to. */
    private int stream(Surface surface) {
        for (Map.Entry<Integer, Stream> entry : streams.entrySet()) {
            if (entry.getValue().surfaces.contains(surface)) {
                return entry.getKey();
            }
        }
        long id = SurfaceUtils.getSurfaceId(surface);
        for (Map.Entry<Integer, Stream> entry : streams.entrySet()) {
            for (Surface known : entry.getValue().surfaces) {
                if (known.isValid() && SurfaceUtils.getSurfaceId(known) == id) {
                    return entry.getKey();
                }
            }
        }
        throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Request targets a surface that is not part of the session");
    }

    @Override
    public SubmitInfo startStreaming(int[] streamIds, int[] surfaceIds) {
        throw HostCameraService.failure(ICameraService.ERROR_INVALID_OPERATION, "Shared sessions are not supported");
    }

    @Override
    public long cancelRequest(int request) {
        synchronized (loop) {
            check();
            if (repeating.isEmpty() || repeating.get(0).request != request) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Request " + request + " is not repeating");
            }
            long last = lastRepeatingFrame;
            repeating = Collections.emptyList();
            lastRepeatingFrame = NO_IN_FLIGHT_REPEATING_FRAMES;
            idle();
            return last;
        }
    }

    /** With the lock: every request not yet taken fails; the repeating one stops. Its last frame. */
    private long drop() {
        long last = lastRepeatingFrame;
        repeating = Collections.emptyList();
        lastRepeatingFrame = NO_IN_FLIGHT_REPEATING_FRAMES;
        while (!waiting.isEmpty()) {
            error(ICameraDeviceCallbacks.ERROR_CAMERA_REQUEST, waiting.poll(), nextFrame++, -1);
        }
        return last;
    }

    @Override
    public long flush() {
        synchronized (loop) {
            check();
            long last = drop();
            idle();
            return last;
        }
    }

    @Override
    public void waitUntilIdle() {
        boolean interrupted = false;
        synchronized (loop) {
            check();
            if (!repeating.isEmpty()) {
                throw HostCameraService.failure(ICameraService.ERROR_INVALID_OPERATION, "A repeating request is active");
            }
            long end = SystemClock.uptimeMillis() + IDLE_MS;
            while (!gone && (working || !waiting.isEmpty())) {
                long left = end - SystemClock.uptimeMillis();
                if (left <= 0) {
                    throw HostCameraService.failure(ICameraService.ERROR_TIMED_OUT, "The camera is still busy");
                }
                try {
                    loop.wait(left);
                } catch (InterruptedException e) {
                    interrupted = true;
                }
            }
        }
        if (interrupted) {
            Thread.currentThread().interrupt();
        }
    }

    // ---- Streams.

    @Override
    public void beginConfigure() {
        synchronized (loop) {
            check();
        }
    }

    @Override
    public int[] endConfigure(int mode, CameraMetadataNative parameters, long startTime) {
        synchronized (loop) {
            check();
            if (mode != NORMAL_MODE) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Session type " + mode + " is not supported");
            }
            HostLog.record("camera2.configure " + streams.size() + " streams");
            return new int[0];
        }
    }

    private static Stream made(OutputConfiguration output, boolean front) {
        List<Surface> surfaces = new ArrayList<>(output.getSurfaces());
        Stream stream = null;
        for (Surface surface : surfaces) {
            int[] facts = surface == null ? null : HostCamera.facts(surface);
            if (facts == null) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Surface was abandoned");
            }
            int width = facts[0];
            int height = facts[1];
            boolean reader = facts[3] == READER;
            boolean jpeg = reader && facts[2] == HostCameraService.BLOB && facts[4] == JFIF;
            if (reader) {
                if (!jpeg && facts[2] != HostCameraService.YUV && facts[2] != HostCameraService.PRIVATE || !HostCamera.offered(width, height)) {
                    throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT,
                            "The camera gives no pictures of " + width + "x" + height + " in format " + facts[2]);
                }
            } else {
                int[] size = nearest(width, height);
                width = size[0];
                height = size[1];
            }
            // The front camera's preview is mirrored unless the app says otherwise; what it reads is not.
            int mode = output.getMirrorMode(surface);
            boolean mirror = mode == OutputConfiguration.MIRROR_MODE_AUTO ? !reader && front : mode != OutputConfiguration.MIRROR_MODE_NONE;
            if (stream != null && (stream.width != width || stream.height != height || stream.jpeg != jpeg)) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Shared surfaces differ");
            }
            stream = new Stream(surfaces, width, height, jpeg, mirror && !reader, !reader && mode == OutputConfiguration.MIRROR_MODE_V ? 180 : 0);
        }
        if (stream == null) {  // a deferred one: its surface comes with finalizeOutputConfigurations
            int[] size = output.getConfiguredSize() == null ? null : nearest(output.getConfiguredSize().getWidth(), output.getConfiguredSize().getHeight());
            if (size == null || !output.isDeferredConfiguration()) {
                throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Output without a surface");
            }
            stream = new Stream(surfaces, size[0], size[1], false, false, 0);
        }
        return stream;
    }

    /** The stream for a window of any size: the size nearest to it, as CameraService rounds it. */
    private static int[] nearest(int width, int height) {
        int[] best = null;
        long least = Long.MAX_VALUE;
        for (int[] size : HostCamera.SIZES) {
            long far = (long) (size[0] - width) * (size[0] - width) + (long) (size[1] - height) * (size[1] - height);
            if (far < least) {
                least = far;
                best = size;
            }
        }
        return best;
    }

    static boolean supported(SessionConfiguration session) {
        if (session.getSessionType() != SessionConfiguration.SESSION_REGULAR || session.getInputConfiguration() != null) {
            return false;
        }
        try {
            for (OutputConfiguration output : session.getOutputConfigurations()) {
                made(output, false);
            }
            return session.getOutputConfigurations().size() <= 4;
        } catch (RuntimeException e) {
            return false;
        }
    }

    @Override
    public boolean isSessionConfigurationSupported(SessionConfiguration session) {
        return supported(session);
    }

    @Override
    public int createStream(OutputConfiguration output) {
        Stream stream = made(output, loop.id == HostCamera.FRONT);
        synchronized (loop) {
            check();
            for (Surface surface : stream.surfaces) {
                for (Stream other : streams.values()) {
                    if (other.surfaces.contains(surface)) {
                        throw HostCameraService.failure(ICameraService.ERROR_ALREADY_EXISTS, "Surface already has a stream");
                    }
                }
            }
            streams.put(nextStream, stream);
            return nextStream++;
        }
    }

    @Override
    public void deleteStream(int id) {
        synchronized (loop) {
            check();
            known(id);
            streams.remove(id);
        }
    }

    private void known(int id) {
        if (!streams.containsKey(id)) {
            throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Unknown stream " + id);
        }
    }

    @Override
    public void updateOutputConfiguration(int id, OutputConfiguration output) {
        Stream stream = made(output, loop.id == HostCamera.FRONT);
        synchronized (loop) {
            check();
            known(id);
            streams.put(id, stream);
        }
    }

    @Override
    public void finalizeOutputConfigurations(int id, OutputConfiguration output) {
        updateOutputConfiguration(id, output);
    }

    @Override
    public int createInputStream(int width, int height, int format, boolean multiResolution) {
        throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Reprocessing is not supported");
    }

    @Override
    public Surface getInputSurface() {
        throw HostCameraService.failure(ICameraService.ERROR_INVALID_OPERATION, "Reprocessing is not supported");
    }

    @Override
    public void prepare(final int id) {
        synchronized (loop) {
            check();
            known(id);
            tell(new Told() {
                @Override public void to(ICameraDeviceCallbacks to) throws RemoteException {
                    to.onPrepared(id);
                }
            });
        }
    }

    @Override
    public void prepare2(int count, int id) {
        prepare(id);
    }

    @Override
    public void tearDown(int id) {
        synchronized (loop) {
            check();
            known(id);
        }
    }

    // ---- The device.

    @Override
    public void disconnect() {
        synchronized (loop) {
            if (gone) {
                return;
            }
            gone = true;
            waiting.clear();
            repeating = Collections.emptyList();
            loop.notifyAll();
        }
        loop.end();
        teller.shutdown();
        HostLog.record("camera2.close");
        service.setOpen(loop.id, false);
    }

    @Override
    public CameraMetadataNative createDefaultRequest(int template) {
        return HostCameraService.template(template);
    }

    @Override
    public CameraMetadataNative getCameraInfo() {
        return HostCameraService.characteristics(loop.id);
    }

    /** Never written: every result is handed over as an object. */
    @Override
    public MQDescriptor<Byte, Byte> getCaptureResultMetadataQueue() {
        return new MQDescriptor<>();
    }

    @Override public void setCameraAudioRestriction(int mode) {}

    @Override
    public int getGlobalAudioRestriction() {
        return AUDIO_RESTRICTION_NONE;
    }

    @Override
    public ICameraOfflineSession switchToOffline(ICameraDeviceCallbacks to, int[] offline) {
        throw HostCameraService.failure(ICameraService.ERROR_ILLEGAL_ARGUMENT, "Offline sessions are not supported");
    }

    @Override
    public boolean isPrimaryClient() {
        return true;
    }
}
