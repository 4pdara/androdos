// SPDX-License-Identifier: Apache-2.0
package com.androdos.recorderfixture;

import android.graphics.SurfaceTexture;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLExt;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

/** Draws a SurfaceTexture's newest picture to an encoder's Surface, with its time. */
final class Painter implements AutoCloseable {
    private static final String VERTEX = "attribute vec4 place; uniform mat4 turn; varying vec2 at;"
            + "void main() { gl_Position = vec4(place.xy * 2.0 - 1.0, 0.0, 1.0); at = (turn * vec4(place.xy, 0.0, 1.0)).xy; }";
    private static final String FRAGMENT = "#extension GL_OES_EGL_image_external : require\nprecision mediump float; uniform samplerExternalOES picture; varying vec2 at;"
            + "void main() { gl_FragColor = texture2D(picture, at); }";
    private static final int RECORDABLE = 0x3142;  // EGL_RECORDABLE_ANDROID
    private final EGLDisplay display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
    private final EGLContext context;
    private final EGLSurface window;
    private final SurfaceTexture texture;
    private final int program;
    private final FloatBuffer corners = ByteBuffer.allocateDirect(32).order(ByteOrder.nativeOrder()).asFloatBuffer();
    private final float[] turn = new float[16];
    private long newest = Long.MIN_VALUE;

    Painter(Surface surface) {
        int[] version = new int[2];
        EGL14.eglInitialize(display, version, 0, version, 1);
        EGLConfig[] configs = new EGLConfig[1];
        int[] count = new int[1];
        EGL14.eglChooseConfig(display, new int[] {EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_RENDERABLE_TYPE,
                EGL14.EGL_OPENGL_ES2_BIT, RECORDABLE, 1, EGL14.EGL_NONE}, 0, configs, 0, 1, count, 0);
        if (count[0] == 0) {
            throw new IllegalStateException("no recordable configuration");
        }
        context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT, new int[] {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
        window = EGL14.eglCreateWindowSurface(display, configs[0], surface, new int[] {EGL14.EGL_NONE}, 0);
        if (!EGL14.eglMakeCurrent(display, window, window, context)) {
            throw new IllegalStateException("eglMakeCurrent " + EGL14.eglGetError());
        }
        int[] name = new int[1];
        GLES20.glGenTextures(1, name, 0);
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, name[0]);
        texture = new SurfaceTexture(name[0]);
        program = GLES20.glCreateProgram();
        attach(GLES20.GL_VERTEX_SHADER, VERTEX);
        attach(GLES20.GL_FRAGMENT_SHADER, FRAGMENT);
        GLES20.glLinkProgram(program);
        int[] linked = new int[1];
        GLES20.glGetProgramiv(program, GLES20.GL_LINK_STATUS, linked, 0);
        if (linked[0] == 0) {
            throw new IllegalStateException(GLES20.glGetProgramInfoLog(program));
        }
        corners.put(new float[] {0, 0, 1, 0, 0, 1, 1, 1}).position(0);
    }

    private void attach(int kind, String source) {
        int shader = GLES20.glCreateShader(kind);
        GLES20.glShaderSource(shader, source);
        GLES20.glCompileShader(shader);
        GLES20.glAttachShader(program, shader);
    }

    SurfaceTexture texture() {
        return texture;
    }

    /** False when the picture was drawn before: the encoder takes no time twice. */
    boolean draw() {
        texture.updateTexImage();
        texture.getTransformMatrix(turn);
        GLES20.glViewport(0, 0, 640, 480);
        GLES20.glUseProgram(program);
        int place = GLES20.glGetAttribLocation(program, "place");
        GLES20.glEnableVertexAttribArray(place);
        GLES20.glVertexAttribPointer(place, 2, GLES20.GL_FLOAT, false, 0, corners);
        GLES20.glUniformMatrix4fv(GLES20.glGetUniformLocation(program, "turn"), 1, false, turn, 0);
        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4);
        long time = texture.getTimestamp();
        EGLExt.eglPresentationTimeANDROID(display, window, time);
        if (!EGL14.eglSwapBuffers(display, window)) {
            throw new IllegalStateException("eglSwapBuffers " + EGL14.eglGetError());
        }
        boolean another = time > newest;
        newest = time;
        return another;
    }

    @Override
    public void close() {
        texture.release();
        EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
        EGL14.eglDestroySurface(display, window);
        EGL14.eglDestroyContext(display, context);
        EGL14.eglReleaseThread();
        EGL14.eglTerminate(display);
    }
}
