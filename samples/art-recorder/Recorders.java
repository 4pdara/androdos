// SPDX-License-Identifier: Apache-2.0
package com.androdos.recorderfixture;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.SurfaceTexture;
import android.hardware.Camera;
import android.media.CamcorderProfile;
import android.media.MediaCodec;
import android.media.MediaRecorder;
import android.view.Surface;

import java.io.IOException;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** android.media.MediaRecorder with every source of pictures. */
@SuppressWarnings("deprecation")
final class Recorders {
    private final RecorderActivity activity;

    Recorders(RecorderActivity activity) {
        this.activity = activity;
    }

    private interface Use {
        String with(MediaRecorder recorder) throws Exception;
    }

    private void check(String name, final Use use) {
        activity.check(name, new RecorderActivity.Check() {
            @Override public String run() throws Exception {
                MediaRecorder recorder = new MediaRecorder();
                try {
                    return use.with(recorder);
                } finally {
                    recorder.release();
                }
            }
        });
    }

    /** H.264 alone, as an app sets it without a profile. */
    private void pictures(MediaRecorder recorder, int source, String file, int width, int height) {
        recorder.setVideoSource(source);
        recorder.setOutputFormat(file.endsWith(".3gp") ? MediaRecorder.OutputFormat.THREE_GPP : MediaRecorder.OutputFormat.MPEG_4);
        recorder.setVideoEncoder(MediaRecorder.VideoEncoder.H264);
        recorder.setVideoSize(width, height);
        recorder.setVideoFrameRate(30);
        recorder.setVideoEncodingBitRate(2000000);
        recorder.setOutputFile(activity.movie(file).getPath());
    }

    /** Sound and pictures as a profile says. */
    private void profile(MediaRecorder recorder, int source, String file, int quality) {
        recorder.setAudioSource(MediaRecorder.AudioSource.CAMCORDER);
        recorder.setVideoSource(source);
        recorder.setProfile(CamcorderProfile.get(0, quality));
        recorder.setOutputFile(activity.movie(file).getPath());
    }

    /** Without an encoder in this Windows: refused, not a broken file. */
    void none() {
        check("none", new Use() {
            @Override public String with(MediaRecorder recorder) {
                if (CamcorderProfile.hasProfile(0, CamcorderProfile.QUALITY_HIGH)) {
                    return "a profile";
                }
                try {
                    recorder.setVideoSource(MediaRecorder.VideoSource.SURFACE);
                    return "a source";
                } catch (RuntimeException expected) {
                    return null;
                }
            }
        });
    }

    /** Without the user's decision about the camera and the microphone. */
    void refused() {
        check("camera_refused", new Use() {
            @Override public String with(MediaRecorder recorder) {
                try {
                    recorder.setVideoSource(MediaRecorder.VideoSource.CAMERA);
                    return "accepted";
                } catch (RuntimeException expected) {
                    return null;
                }
            }
        });
        check("microphone_refused", new Use() {
            @Override public String with(MediaRecorder recorder) {
                try {
                    recorder.setAudioSource(MediaRecorder.AudioSource.CAMCORDER);
                    return "accepted";
                } catch (RuntimeException expected) {
                    return null;
                }
            }
        });
    }

    /** The app's own drawing, as screen and slide show makers record it; needs no permission. */
    void painted() {
        check("painted", new Use() {
            @Override public String with(MediaRecorder recorder) throws Exception {
                pictures(recorder, MediaRecorder.VideoSource.SURFACE, "painted.mp4", 640, 480);
                recorder.prepare();
                Surface surface = recorder.getSurface();
                recorder.start();
                Paint paint = new Paint();
                int[] colors = {Color.RED, Color.GREEN, Color.BLUE, Color.WHITE};
                long start = System.nanoTime();
                for (int number = 1; number <= 60; number++) {
                    Canvas canvas = surface.lockCanvas(null);
                    for (int i = 0; i < 4; i++) {
                        paint.setColor(colors[i]);
                        canvas.drawRect(320 * (i % 2), 240 * (i / 2), 320 * (i % 2 + 1), 240 * (i / 2 + 1), paint);
                    }
                    paint.setColor(Color.BLACK);
                    canvas.drawRect(number * 8, 210, number * 8 + 60, 270, paint);
                    surface.unlockCanvasAndPost(canvas);
                    Thread.sleep(Math.max(1, (start + number * 1000000000L / 30 - System.nanoTime()) / 1000000));
                }
                recorder.stop();
                surface.release();
                return null;
            }
        });
    }

    void run() {
        legacy();
        own();
        modern();
        persistent();
        limit();
        lapse();
    }

    /** The app's opened android.hardware.Camera, turned a quarter, with a photo while it records. */
    private void legacy() {
        check("legacy", new Use() {
            @Override public String with(MediaRecorder recorder) throws Exception {
                final Camera camera = Camera.open(0);
                SurfaceTexture nowhere = new SurfaceTexture(0);
                try {
                    Camera.Parameters parameters = camera.getParameters();
                    parameters.setPreviewSize(720, 480);
                    parameters.setPictureSize(720, 480);
                    parameters.setRecordingHint(true);
                    camera.setParameters(parameters);
                    camera.setPreviewTexture(nowhere);
                    camera.startPreview();
                    camera.unlock();
                    recorder.setCamera(camera);
                    profile(recorder, MediaRecorder.VideoSource.CAMERA, "legacy.mp4", CamcorderProfile.QUALITY_480P);
                    recorder.setOrientationHint(90);
                    recorder.prepare();
                    recorder.start();
                    Thread.sleep(1500);
                    final ArrayBlockingQueue<byte[]> photo = new ArrayBlockingQueue<>(1);
                    camera.takePicture(null, null, new Camera.PictureCallback() {
                        @Override public void onPictureTaken(byte[] data, Camera from) {
                            photo.offer(data);
                        }
                    });
                    boolean taken = photo.poll(20, TimeUnit.SECONDS) != null;
                    Thread.sleep(2500);
                    recorder.stop();
                    camera.reconnect();
                    final CountDownLatch after = new CountDownLatch(1);
                    camera.setOneShotPreviewCallback(new Camera.PreviewCallback() {
                        @Override public void onPreviewFrame(byte[] data, Camera from) {
                            after.countDown();
                        }
                    });
                    boolean goes = after.await(20, TimeUnit.SECONDS);
                    return taken && goes ? null : "photo " + taken + ", preview after it " + goes;
                } finally {
                    camera.release();
                    nowhere.release();
                }
            }
        });
    }

    /** A camera of the recorder's own, without sound, in a 3GP file. */
    private void own() {
        check("own", new Use() {
            @Override public String with(MediaRecorder recorder) throws Exception {
                pictures(recorder, MediaRecorder.VideoSource.CAMERA, "own.3gp", 640, 480);
                recorder.prepare();
                recorder.start();
                Thread.sleep(2500);
                recorder.stop();
                return null;
            }
        });
    }

    /** camera2 to the recorder's Surface, with a pause. */
    private void modern() {
        check("modern", new Use() {
            @Override public String with(MediaRecorder recorder) throws Exception {
                profile(recorder, MediaRecorder.VideoSource.SURFACE, "modern.mp4", CamcorderProfile.QUALITY_720P);
                recorder.prepare();
                try (Eye eye = new Eye(activity, recorder.getSurface())) {
                    recorder.start();
                    Thread.sleep(2500);
                    recorder.pause();
                    Thread.sleep(1300);
                    recorder.resume();
                    Thread.sleep(2500);
                    recorder.stop();
                }
                return null;
            }
        });
    }

    /** One camera session, two files, through a Surface that outlives the recorders. */
    private void persistent() {
        activity.check("persistent", new RecorderActivity.Check() {
            @Override public String run() throws Exception {
                Surface surface = MediaCodec.createPersistentInputSurface();
                Eye eye = null;
                try {
                    for (int i = 1; i <= 2; i++) {
                        MediaRecorder recorder = new MediaRecorder();
                        try {
                            recorder.setInputSurface(surface);
                            pictures(recorder, MediaRecorder.VideoSource.SURFACE, "persistent" + i + ".mp4", 640, 480);
                            recorder.prepare();
                            if (eye == null) {
                                eye = new Eye(activity, surface);
                            }
                            recorder.start();
                            Thread.sleep(2000);
                            recorder.stop();
                        } finally {
                            recorder.release();
                        }
                        Thread.sleep(300);
                    }
                    return null;
                } finally {
                    if (eye != null) {
                        eye.close();
                    }
                    surface.release();
                }
            }
        });
    }

    /** A recording that ends itself. */
    private void limit() {
        check("limit", new Use() {
            @Override public String with(MediaRecorder recorder) throws Exception {
                final ArrayBlockingQueue<Integer> said = new ArrayBlockingQueue<>(4);
                recorder.setOnInfoListener(new MediaRecorder.OnInfoListener() {
                    @Override public void onInfo(MediaRecorder from, int what, int extra) {
                        said.offer(what);
                    }
                });
                profile(recorder, MediaRecorder.VideoSource.CAMERA, "limit.mp4", CamcorderProfile.QUALITY_QVGA);
                recorder.setMaxDuration(2000);
                recorder.prepare();
                recorder.start();
                Integer what = said.poll(20, TimeUnit.SECONDS);
                recorder.stop();
                return what != null && what == MediaRecorder.MEDIA_RECORDER_INFO_MAX_DURATION_REACHED ? null : "info " + what;
            }
        });
    }

    /** Ten pictures a second, shown at thirty. */
    private void lapse() {
        check("lapse", new Use() {
            @Override public String with(MediaRecorder recorder) throws IOException, InterruptedException {
                recorder.setVideoSource(MediaRecorder.VideoSource.CAMERA);
                recorder.setProfile(CamcorderProfile.get(0, CamcorderProfile.QUALITY_TIME_LAPSE_480P));
                recorder.setCaptureRate(10);
                recorder.setOutputFile(activity.movie("lapse.mp4").getPath());
                recorder.prepare();
                recorder.start();
                Thread.sleep(4000);
                recorder.stop();
                return null;
            }
        });
    }
}
