package com.androdos.mediaplayerfixture;

import android.app.Activity;
import android.graphics.Color;
import android.media.MediaPlayer;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

// MediaPlayer as an app plays a video (art/framework/MEDIA-HOST.md,
// milestone 3): the AVC + AAC clip of assets/video
// (art/framework/media-video-fixture.lock.json) from a file path into a
// SurfaceView, through android.media.MediaPlayer: prepareAsync, start, the
// video size, the first rendered frame, the completion callback, then a seek
// to 500 ms and playback to the end again. It writes player.txt with what the
// callbacks reported (as they come) and the SurfaceView's place in the
// window (the Windows test samples the window's pixels there), then
// done.txt. The player is released only when the window closes, so the last
// frame stays shown.
public class PlayerActivity extends Activity implements SurfaceHolder.Callback {
    static final int VIEW_LEFT = 40, VIEW_TOP = 100, VIEW_WIDTH = 640, VIEW_HEIGHT = 480;

    private final StringBuilder log = new StringBuilder();
    private SurfaceView view;
    private MediaPlayer player;
    private boolean started;
    private int completions;
    private long startedAt;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.WHITE);
        TextView title = new TextView(this);
        title.setText("AndroDos MediaPlayer");
        title.setTextColor(Color.BLACK);
        title.setTextSize(24);
        root.addView(title, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.LEFT));
        view = new SurfaceView(this);
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(VIEW_WIDTH, VIEW_HEIGHT, Gravity.TOP | Gravity.LEFT);
        params.leftMargin = VIEW_LEFT;
        params.topMargin = VIEW_TOP;
        root.addView(view, params);
        setContentView(root);
        view.getHolder().addCallback(this);
    }

    // Each line is also written at once (player.txt), so a run that stops
    // early still shows how far it got; done.txt marks the end.
    synchronized void record(String line) {
        log.append(line).append('\n');
        write("player.txt", log.toString());
    }

    void write(String name, String text) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
            out.write(text.getBytes("UTF-8"));
        } catch (Exception ignored) {
        }
    }

    File copyClip() throws Exception {
        File file = new File(getFilesDir(), "clip-avc.mp4");
        try (InputStream in = getAssets().open("video/clip-avc.mp4"); FileOutputStream out = new FileOutputStream(file)) {
            byte[] buffer = new byte[16384];
            for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
        }
        return file;
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        if (started) return;
        started = true;
        try {
            File clip = copyClip();
            player = new MediaPlayer();
            player.setDisplay(holder);
            player.setOnVideoSizeChangedListener((mp, width, height) -> record("video_size=" + width + "x" + height));
            player.setOnInfoListener((mp, what, extra) -> {
                if (what == MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START) record("rendering_start=1");
                return false;
            });
            player.setOnErrorListener((mp, what, extra) -> {
                record("error=" + what + ":" + extra);
                finishRun();
                return true;
            });
            player.setOnPreparedListener(mp -> {
                record("prepared=1 duration_ms=" + mp.getDuration() + " video=" + mp.getVideoWidth() + "x" + mp.getVideoHeight());
                startedAt = SystemClock.elapsedRealtime();
                mp.start();
                record("playing=" + mp.isPlaying());
            });
            player.setOnSeekCompleteListener(mp -> {
                record("seek_complete=1 position_ms=" + mp.getCurrentPosition());
                startedAt = SystemClock.elapsedRealtime();
                mp.start();
            });
            player.setOnCompletionListener(mp -> {
                completions++;
                record("completion=" + completions + " position_ms=" + mp.getCurrentPosition() + " elapsed_ms="
                        + (SystemClock.elapsedRealtime() - startedAt));
                if (completions == 1) {
                    mp.seekTo(500);
                } else {
                    finishRun();
                }
            });
            player.setDataSource(clip.getPath());
            player.prepareAsync();
            record("prepare_async=1");
        } catch (Throwable t) {
            record("error=" + t.getClass().getName() + ": " + t.getMessage());
            finishRun();
        }
    }

    void finishRun() {
        int[] at = new int[2];
        view.getLocationInWindow(at);
        record("geometry=" + at[0] + "," + at[1] + "," + view.getWidth() + "," + view.getHeight());
        write("done.txt", "done");
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        record("surface=" + width + "x" + height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {}

    @Override
    protected void onDestroy() {
        if (player != null) player.release();
        super.onDestroy();
    }
}
