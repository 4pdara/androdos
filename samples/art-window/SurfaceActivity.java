// SPDX-License-Identifier: Apache-2.0
package com.androdos.windowfixture;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.widget.FrameLayout;

// The resize fixture (art/framework/WINDOW-HOST.md "A window's new size"): a
// thread draws a red surface with a blue square in its middle, half as wide as
// the surface's shorter side, and the view above it a green square of a
// quarter. Both are square at every size of the window. After a change of size
// the view is late, and the surface's thread later still, so the old pictures
// are what there is to show for a while.
public class SurfaceActivity extends Activity implements SurfaceHolder.Callback {
    private static final int VIEW_LATE = 200, SURFACE_LATE = 500;
    private Drawer drawer;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        FrameLayout layout = new FrameLayout(this);
        SurfaceView surface = new SurfaceView(this);
        surface.getHolder().addCallback(this);
        layout.addView(surface);
        layout.addView(new Square(this));
        setContentView(layout);
    }

    private static final class Square extends View {
        private final Paint paint = new Paint();

        Square(Context context) {
            super(context);
            paint.setColor(Color.GREEN);
        }

        @Override
        protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
            if (oldWidth > 0) {
                SystemClock.sleep(VIEW_LATE);
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int side = Math.min(getWidth(), getHeight()) / 4;
            int left = (getWidth() - side) / 2, top = (getHeight() - side) / 2;
            canvas.drawRect(left, top, left + side, top + side, paint);
        }
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        drawer = new Drawer(holder);
        drawer.start();
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        drawer.resized(width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        drawer.end();
    }

    private static final class Drawer extends Thread {
        private final SurfaceHolder holder;
        private volatile boolean ends;
        private volatile int sizes;
        private int width, height;

        Drawer(SurfaceHolder holder) {
            this.holder = holder;
        }

        void resized(int newWidth, int newHeight) {
            if (newWidth != width || newHeight != height) {
                width = newWidth;
                height = newHeight;
                sizes++;
            }
        }

        void end() {
            ends = true;
            try {
                join(5000);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }

        @Override
        public void run() {
            EGLDisplay display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            int[] version = new int[2];
            EGL14.eglInitialize(display, version, 0, version, 1);
            EGLConfig[] configs = new EGLConfig[1];
            int[] found = new int[1], size = new int[2];
            EGL14.eglChooseConfig(display, new int[] {EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8,
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT, EGL14.EGL_NONE},
                    0, configs, 0, 1, found, 0);
            EGLContext context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT,
                    new int[] {EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE}, 0);
            EGLSurface surface = EGL14.eglCreateWindowSurface(display, configs[0], holder.getSurface(), new int[] {EGL14.EGL_NONE}, 0);
            EGL14.eglMakeCurrent(display, surface, surface, context);
            int drawn = 1;
            while (!ends) {
                if (sizes > drawn) {
                    drawn = sizes;
                    SystemClock.sleep(SURFACE_LATE);
                }
                EGL14.eglQuerySurface(display, surface, EGL14.EGL_WIDTH, size, 0);
                EGL14.eglQuerySurface(display, surface, EGL14.EGL_HEIGHT, size, 1);
                int side = Math.min(size[0], size[1]) / 2;
                GLES20.glDisable(GLES20.GL_SCISSOR_TEST);
                GLES20.glClearColor(1, 0, 0, 1);
                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
                GLES20.glEnable(GLES20.GL_SCISSOR_TEST);
                GLES20.glScissor((size[0] - side) / 2, (size[1] - side) / 2, side, side);
                GLES20.glClearColor(0, 0, 1, 1);
                GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
                if (!EGL14.eglSwapBuffers(display, surface)) {
                    break;
                }
            }
            EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            EGL14.eglDestroySurface(display, surface);
            EGL14.eglDestroyContext(display, context);
            EGL14.eglTerminate(display);
        }
    }
}
