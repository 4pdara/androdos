// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

/**
 * One opened camera (either API) and its thread: opens the webcam when pictures
 * are wanted, hands over each one, and closes the webcam when none was wanted
 * for a moment (so that a preview that starts again after a photo does not wait
 * for the webcam) or the camera is closed. The app has one camera open at a
 * time. State of a subclass is guarded by this object's monitor, and
 * {@code notifyAll} after a change.
 */
abstract class HostCameraLoop {
    private static final long LINGER_MS = 2000;
    private static HostCameraLoop inUse;

    /** The camera's id. */
    final int id;
    private final Thread thread;
    private boolean ended;

    HostCameraLoop(int id, String name) {
        this.id = id;
        thread = new Thread(new Runnable() {
            @Override public void run() {
                loop();
            }
        }, name);
        thread.setDaemon(true);
    }

    /** With the monitor held: {width, height, pictures a second} to have now, or null. */
    abstract int[] wants();

    /** A new current picture (HostCamera), on this thread. */
    abstract void picture(long time);

    /**
     * No pictures come: a result of HostCamera.open, or LOST. DENIED: the user
     * took the permission back since the app opened the camera. {@link #wants} must answer
     * null after it.
     */
    abstract void stopped(int why);

    /** OPENED; BUSY when this camera is open already, OTHER when the other one is. */
    final int begin() {
        synchronized (HostCameraLoop.class) {
            if (inUse != null) {
                return inUse.id == id ? HostCamera.BUSY : HostCamera.OTHER;
            }
            inUse = this;
        }
        thread.start();
        return HostCamera.OPENED;
    }

    /** Closes the webcam; when it returns no surface is used any more. */
    final void end() {
        synchronized (this) {
            ended = true;
            notifyAll();
        }
        if (Thread.currentThread() != thread) {
            HostCamera.join(thread, 15000);
        }
    }

    private static long now() {
        return System.nanoTime() / 1000000;
    }

    private void loop() {
        int[] open = null;
        long wantedAt = 0;
        long last = 0;
        try {
            while (true) {
                int[] want;
                synchronized (this) {
                    want = ended ? null : wants();
                    if (ended) {
                        return;
                    }
                    if (want == null) {
                        long left = open == null ? 0 : wantedAt + LINGER_MS - now();
                        if (open == null || left > 0) {
                            wait(left);
                            continue;
                        }
                    }
                }
                if (open != null && (want == null || want[0] != open[0] || want[1] != open[1] || want[2] != open[2])) {
                    open = null;
                    HostCamera.close();
                }
                if (want == null) {
                    continue;
                }
                wantedAt = now();
                if (open == null) {
                    int result = HostCamera.open(want[0], want[1], want[2]);
                    HostLog.record("camera.open " + want[0] + "x" + want[1] + " -> " + result);
                    if (result != HostCamera.OPENED) {
                        if (result == HostCamera.BLOCKED) {
                            HostCamera.explainBlocked();
                        }
                        stopped(result);
                        continue;
                    }
                    open = want;
                }
                long number = HostCamera.next(last, 200);
                if (number < 0) {
                    open = null;
                    HostCamera.close();
                    HostLog.record("camera.stopped " + number);
                    stopped(number == -2 ? HostCamera.DENIED : HostCamera.LOST);
                } else if (number > 0) {
                    last = number;
                    try {
                        picture(HostCamera.time());
                    } catch (RuntimeException | OutOfMemoryError e) {  // that picture is lost, not the camera
                        HostLog.record("camera.picture " + e);
                    }
                }
            }
        } catch (InterruptedException e) {
            HostLog.record("camera.interrupted");
        } finally {
            if (open != null) {
                HostCamera.close();
            }
            synchronized (HostCameraLoop.class) {
                inUse = null;
            }
        }
    }
}
