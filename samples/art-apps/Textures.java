// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.os.Handler;
import android.os.Looper;
import android.view.Surface;
import android.view.TextureView;
import android.widget.LinearLayout;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** SurfaceTexture and TextureView, as video players, maps and Telegram use them. */
final class Textures {
    private Textures() {}

    /** An OpenGL ES 2 context over a pbuffer, or over a SurfaceTexture or a Surface. */
    static final class Gl {
        final EGLDisplay display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
        final EGLContext context;
        final EGLSurface surface;

        Gl(Object window) {
            int[] version = new int[2], count = new int[1];
            EGLConfig[] configs = new EGLConfig[1];
            if (!EGL14.eglInitialize(display, version, 0, version, 1) || !EGL14.eglChooseConfig(display, new int[] {
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT | EGL14.EGL_PBUFFER_BIT,
                    EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8, EGL14.EGL_NONE},
                    0, configs, 0, 1, count, 0) || count[0] == 0) {
                throw new IllegalStateException("EGL config " + EGL14.eglGetError());
            }
            context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT, new int[] {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
            surface = window != null ? EGL14.eglCreateWindowSurface(display, configs[0], window, new int[] {EGL14.EGL_NONE}, 0)
                    : EGL14.eglCreatePbufferSurface(display, configs[0], new int[] {EGL14.EGL_WIDTH, 16, EGL14.EGL_HEIGHT, 16, EGL14.EGL_NONE}, 0);
            if (!EGL14.eglMakeCurrent(display, surface, surface, context)) {
                throw new IllegalStateException("EGL surface " + EGL14.eglGetError());
            }
        }

        void close() {
            EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            EGL14.eglDestroySurface(display, surface);
            EGL14.eglDestroyContext(display, context);
            EGL14.eglTerminate(display);
        }
    }

    private static int shader(int type, String source) {
        int shader = GLES20.glCreateShader(type);
        GLES20.glShaderSource(shader, source);
        GLES20.glCompileShader(shader);
        int[] ok = new int[1];
        GLES20.glGetShaderiv(shader, GLES20.GL_COMPILE_STATUS, ok, 0);
        if (ok[0] == 0) {
            throw new IllegalStateException(GLES20.glGetShaderInfoLog(shader));
        }
        return shader;
    }

    /**
     * What is drawn into a Surface of a SurfaceTexture, sampled in OpenGL ES
     * (a player's effects, a game's video): blue above, red below. Null when right.
     */
    static String image() throws Exception {
        Gl gl = new Gl(null);
        try {
            int[] name = new int[1];
            GLES20.glGenTextures(1, name, 0);
            SurfaceTexture texture = new SurfaceTexture(name[0]);
            texture.setDefaultBufferSize(32, 32);
            final CountDownLatch frame = new CountDownLatch(1);
            android.os.HandlerThread thread = new android.os.HandlerThread("frames");
            thread.start();
            texture.setOnFrameAvailableListener(new SurfaceTexture.OnFrameAvailableListener() {
                @Override public void onFrameAvailable(SurfaceTexture t) {
                    frame.countDown();
                }
            }, new Handler(thread.getLooper()));
            Surface surface = new Surface(texture);
            Canvas canvas = surface.lockCanvas(null);
            canvas.drawColor(Color.RED);
            canvas.clipRect(0, 0, 32, 16);
            canvas.drawColor(Color.BLUE);
            surface.unlockCanvasAndPost(canvas);
            boolean told = frame.await(5, TimeUnit.SECONDS);
            texture.updateTexImage();
            float[] matrix = new float[16];
            texture.getTransformMatrix(matrix);
            int program = GLES20.glCreateProgram();
            GLES20.glAttachShader(program, shader(GLES20.GL_VERTEX_SHADER,
                    "attribute vec4 p;uniform mat4 m;varying vec2 t;void main(){gl_Position=p;t=(m*vec4(p.xy*0.5+0.5,0.0,1.0)).xy;}"));
            GLES20.glAttachShader(program, shader(GLES20.GL_FRAGMENT_SHADER,
                    "#extension GL_OES_EGL_image_external : require\nprecision mediump float;varying vec2 t;uniform samplerExternalOES s;void main(){gl_FragColor=texture2D(s,t);}"));
            GLES20.glLinkProgram(program);
            GLES20.glUseProgram(program);
            GLES20.glUniformMatrix4fv(GLES20.glGetUniformLocation(program, "m"), 1, false, matrix, 0);
            FloatBuffer quad = ByteBuffer.allocateDirect(32).order(ByteOrder.nativeOrder()).asFloatBuffer();
            quad.put(new float[] {-1, -1, 1, -1, -1, 1, 1, 1}).position(0);
            int position = GLES20.glGetAttribLocation(program, "p");
            GLES20.glEnableVertexAttribArray(position);
            GLES20.glVertexAttribPointer(position, 2, GLES20.GL_FLOAT, false, 0, quad);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_NEAREST);
            GLES20.glTexParameteri(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_NEAREST);
            GLES20.glViewport(0, 0, 16, 16);
            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
            ByteBuffer pixels = ByteBuffer.allocateDirect(16 * 16 * 4).order(ByteOrder.LITTLE_ENDIAN);
            GLES20.glReadPixels(0, 0, 16, 16, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, pixels);
            // GLUtils, as games load their pictures: blue read back through a framebuffer.
            android.graphics.Bitmap picture = android.graphics.Bitmap.createBitmap(4, 4, android.graphics.Bitmap.Config.ARGB_8888);
            picture.eraseColor(Color.BLUE);
            int[] loaded = new int[2];
            GLES20.glGenTextures(1, loaded, 0);
            GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, loaded[0]);
            android.opengl.GLUtils.texImage2D(GLES20.GL_TEXTURE_2D, 0, picture, 0);
            GLES20.glGenFramebuffers(1, loaded, 1);
            GLES20.glBindFramebuffer(GLES20.GL_FRAMEBUFFER, loaded[1]);
            GLES20.glFramebufferTexture2D(GLES20.GL_FRAMEBUFFER, GLES20.GL_COLOR_ATTACHMENT0, GLES20.GL_TEXTURE_2D, loaded[0], 0);
            ByteBuffer one = ByteBuffer.allocateDirect(4).order(ByteOrder.LITTLE_ENDIAN);
            GLES20.glReadPixels(1, 1, 1, 1, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, one);
            if (one.getInt(0) != 0xffff0000) {
                return "GLUtils.texImage2D gives " + Integer.toHexString(one.getInt(0));
            }
            int below = pixels.getInt((3 * 16 + 8) * 4), above = pixels.getInt((12 * 16 + 8) * 4), error = GLES20.glGetError();
            surface.release();
            texture.release();
            thread.quitSafely();
            return told && texture.isReleased() && below == 0xff0000ff && above == 0xffff0000 && error == 0 ? null
                    : "told=" + told + " above=" + Integer.toHexString(above) + " below=" + Integer.toHexString(below) + " error=" + error;
        } finally {
            gl.close();
        }
    }

    private static final class Drawn implements TextureView.SurfaceTextureListener {
        final Activity activity;
        final TextureView view;
        final String name;
        boolean updated;

        Drawn(Activity activity, TextureView view, String name) {
            this.activity = activity;
            this.view = view;
            this.name = name;
        }

        @Override public void onSurfaceTextureAvailable(final SurfaceTexture texture, int width, int height) {
            if (name.equals("texture_canvas")) {
                Canvas canvas = view.lockCanvas();
                canvas.drawColor(Color.RED);
                view.unlockCanvasAndPost(canvas);
                return;
            }
            new Thread(new Runnable() {
                @Override public void run() {
                    try {
                        Gl gl = new Gl(texture);
                        for (int i = 0; i < 3; i++) {
                            GLES20.glClearColor(0, 1, 0, 1);
                            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
                            if (!EGL14.eglSwapBuffers(gl.display, gl.surface)) {
                                throw new IllegalStateException("swap " + EGL14.eglGetError());
                            }
                        }
                        gl.close();
                    } catch (Throwable e) {
                        AppsActivity.record(activity, "texture_gl_thread", String.valueOf(e));
                    }
                }
            }, "gl").start();
        }

        @Override public void onSurfaceTextureSizeChanged(SurfaceTexture texture, int width, int height) {}

        @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture texture) {
            return true;
        }

        @Override public void onSurfaceTextureUpdated(SurfaceTexture texture) {
            if (!updated) {
                updated = true;
                AppsActivity.record(activity, name, "ok");
            }
        }
    }

    /** Two TextureViews, red drawn with a Canvas and green drawn with OpenGL ES, and below them an engine's frames, blue at last. */
    static void show(final Activity activity) {
        LinearLayout rows = new LinearLayout(activity);
        rows.setOrientation(LinearLayout.VERTICAL);
        for (String name : new String[] {"texture_canvas", "texture_gl"}) {
            TextureView view = new TextureView(activity);
            view.setSurfaceTextureListener(new Drawn(activity, view, name));
            rows.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        }
        rows.addView(new HardwareImages.FrameView(activity), new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        activity.setContentView(rows);
        new Handler(Looper.getMainLooper()).postDelayed(new Runnable() {
            @Override public void run() {
                AppsActivity.record(activity, "end", "1");
            }
        }, 5000);
        // An Exit button, pressed by the test through the file "quit": the app
        // ends its own process, which is no crash.
        final Handler quit = new Handler(Looper.getMainLooper());
        quit.postDelayed(new Runnable() {
            @Override public void run() {
                if (new java.io.File(activity.getFilesDir(), "quit").exists()) {
                    android.os.Process.killProcess(android.os.Process.myPid());
                }
                quit.postDelayed(this, 500);
            }
        }, 500);
    }
}
