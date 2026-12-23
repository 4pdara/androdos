// SPDX-License-Identifier: Apache-2.0
package com.androdos.recorderfixture;

import android.content.Context;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.os.Handler;
import android.os.HandlerThread;
import android.view.Surface;

import java.util.Arrays;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.TimeUnit;

/** The back camera through camera2, giving its pictures to some surfaces until it is closed. */
final class Eye implements AutoCloseable {
    private final HandlerThread thread = new HandlerThread("camera2");
    private final Handler handler;
    private final BlockingQueue<Object> events = new ArrayBlockingQueue<>(8);
    private final CameraDevice device;
    private final CameraCaptureSession session;

    @SuppressWarnings({"deprecation", "MissingPermission"})
    Eye(Context context, Surface... surfaces) throws Exception {
        thread.start();
        handler = new Handler(thread.getLooper());
        ((CameraManager) context.getSystemService(Context.CAMERA_SERVICE)).openCamera("0", new CameraDevice.StateCallback() {
            @Override public void onOpened(CameraDevice camera) {
                events.offer(camera);
            }

            @Override public void onDisconnected(CameraDevice camera) {
                events.offer("disconnected");
            }

            @Override public void onError(CameraDevice camera, int error) {
                events.offer("error " + error);
            }
        }, handler);
        device = (CameraDevice) next(CameraDevice.class);
        device.createCaptureSession(Arrays.asList(surfaces), new CameraCaptureSession.StateCallback() {
            @Override public void onConfigured(CameraCaptureSession made) {
                events.offer(made);
            }

            @Override public void onConfigureFailed(CameraCaptureSession made) {
                events.offer("configuration failed");
            }
        }, handler);
        session = (CameraCaptureSession) next(CameraCaptureSession.class);
        CaptureRequest.Builder request = device.createCaptureRequest(CameraDevice.TEMPLATE_RECORD);
        for (Surface surface : surfaces) {
            request.addTarget(surface);
        }
        session.setRepeatingRequest(request.build(), null, handler);
    }

    private Object next(Class<?> type) throws InterruptedException {
        Object event = events.poll(30, TimeUnit.SECONDS);
        if (!type.isInstance(event)) {
            thread.quit();
            throw new IllegalStateException("instead of " + type.getSimpleName() + ": " + event);
        }
        return event;
    }

    @Override
    public void close() {
        device.close();
        thread.quitSafely();
    }
}
