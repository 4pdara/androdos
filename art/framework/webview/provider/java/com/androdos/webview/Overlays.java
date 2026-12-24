// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.DrawableContainer;
import android.graphics.drawable.DrawableWrapper;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Handler;
import android.os.SystemClock;
import android.text.TextUtils;
import android.util.Log;
import android.view.SurfaceView;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.webkit.WebView;
import android.widget.ImageView;
import android.widget.Space;
import android.widget.TextView;

import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.WeakHashMap;

/**
 * What the app's own views draw over a page (art/framework/WEBVIEW-HOST.md,
 * "Views over the page"). The page is a window of Windows' over the app's, so
 * it needs a hole wherever a view that Android draws later has something to
 * show: Wikipedia's lead image and search bar, a floating button.
 *
 * Most views say by themselves whether they draw. One that draws by code
 * (Jetpack Compose, a view of the app's own) is drawn once more, small and
 * into memory, to see where; when the page itself is inside such a view, the
 * page is a colour in that picture, and what is not that colour is over it.
 * That happens after the frame, at most five times a second, never in it.
 *
 * What is see-through and covers most of the page (the dark layer behind an
 * open drawer) makes no hole: the page would be gone.
 */
final class Overlays {
    /** The page in the picture of a view that has it inside; {@link View2#onDraw} paints it. */
    static final int PAGE = 0xFF00FF00;
    /** Set while such a picture is made (the UI thread's). */
    static boolean painting;

    private static final int CELL = 8, MOST = 120, EVERY_MILLIS = 200;
    private static final int NOTHING = 0, THIN = 1, SOLID = 2;

    private final WebView webView;
    private final Handler handler;
    private final Runnable changed;
    private final WeakHashMap<View, Picture> pictures = new WeakHashMap<>();
    private final List<View> wanted = new ArrayList<>();
    private boolean waiting;
    private long last;

    /** Where a view drew: rectangles in the window, and where the view and the page were then. */
    private static final class Picture {
        int[] holes = new int[0];
        boolean failed;
        int x, y;
    }

    Overlays(WebView webView, Handler handler, Runnable changed) {
        this.webView = webView;
        this.handler = handler;
        this.changed = changed;
    }

    /** Rectangles (left, top, right, bottom) in the view's window over {@code page}. */
    List<Rect> over(Rect page) {
        List<Rect> found = new ArrayList<>();
        wanted.clear();
        View child = webView;
        for (ViewParent parent = child.getParent(); parent instanceof ViewGroup; parent = parent.getParent()) {
            ViewGroup group = (ViewGroup) parent;
            int own = group.indexOfChild(child);
            for (int i = 0; i < group.getChildCount(); i++) {
                View other = group.getChildAt(i);
                if (other != null && other != child && (other.getZ() > child.getZ() || other.getZ() == child.getZ() && i > own)) {
                    collect(other, page, found);
                }
            }
            if (draws(group)) {
                add(picture(group), group, page, found);
            }
            child = group;
        }
        if (!wanted.isEmpty() && !waiting) {
            waiting = true;
            handler.postDelayed(look, Math.max(1, last + EVERY_MILLIS - SystemClock.uptimeMillis()));
        }
        return found.size() > MOST ? found.subList(0, MOST) : found;
    }

    void stop() {
        handler.removeCallbacks(look);
        waiting = false;
        wanted.clear();
        pictures.clear();
    }

    // ------------------------------------------------- what a view says itself
    private void collect(View view, Rect page, List<Rect> found) {
        if (view.getVisibility() != View.VISIBLE || view.getAlpha() * view.getTransitionAlpha() < 0.02f || view instanceof WebView) {
            return;
        }
        Rect at = new Rect();
        boolean seen = view.getGlobalVisibleRect(at) && at.intersect(page);
        if (!seen && !(view instanceof ViewGroup && !((ViewGroup) view).getClipChildren())) {
            return;
        }
        if (seen) {
            boolean most = (long) at.width() * at.height() * 2 > (long) page.width() * page.height();
            boolean content = view instanceof ImageView && shows(((ImageView) view).getDrawable())
                    || view instanceof TextView && writes((TextView) view)
                    || view instanceof SurfaceView || view instanceof TextureView;
            if (content || shows(view.getBackground())) {
                if (!most || view.isOpaque() || solid(view.getBackground()) || view instanceof ImageView && solid(((ImageView) view).getDrawable())) {
                    found.add(at);
                    return;
                }
                Picture picture = picture(view);
                if (picture != null && picture.failed && content) {
                    found.add(at);  // a picture only the GPU can draw
                } else {
                    add(picture, view, page, found);
                }
                return;
            }
            if (view instanceof ViewGroup ? draws((ViewGroup) view) : !view.willNotDraw() && !plain(view)) {
                Picture picture = picture(view);
                if (picture != null && picture.failed && !most) {
                    found.add(at);
                } else {
                    add(picture, view, page, found);
                }
                return;
            }
        }
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++) {
                View child = group.getChildAt(i);
                if (child != null) {
                    collect(child, page, found);
                }
            }
        }
    }

    private static boolean plain(View view) {
        return view.getClass() == View.class || view instanceof Space || view instanceof TextView || view instanceof ImageView;
    }

    private static boolean writes(TextView view) {
        if (!TextUtils.isEmpty(view.getText()) || !TextUtils.isEmpty(view.getHint())) {
            return true;
        }
        for (Drawable drawable : view.getCompoundDrawablesRelative()) {
            if (shows(drawable)) {
                return true;
            }
        }
        return false;
    }

    /** Whether the drawable shows anything now; a ripple without a content shows nothing until it is touched. */
    static boolean shows(Drawable drawable) {
        if (drawable == null || drawable.getAlpha() == 0) {
            return false;
        }
        if (drawable instanceof ColorDrawable) {
            return Color.alpha(((ColorDrawable) drawable).getColor()) != 0;
        }
        if (drawable instanceof DrawableContainer) {
            return shows(drawable.getCurrent() == drawable ? null : drawable.getCurrent());
        }
        if (drawable instanceof DrawableWrapper) {
            return shows(((DrawableWrapper) drawable).getDrawable());
        }
        if (drawable instanceof LayerDrawable) {
            LayerDrawable layers = (LayerDrawable) drawable;
            for (int i = 0; i < layers.getNumberOfLayers(); i++) {
                if (!(drawable instanceof RippleDrawable && layers.getId(i) == android.R.id.mask) && shows(layers.getDrawable(i))) {
                    return true;
                }
            }
            return false;
        }
        return drawable.getOpacity() != PixelFormat.TRANSPARENT;
    }

    private static boolean solid(Drawable drawable) {
        return drawable != null && drawable.getAlpha() == 255 && drawable.getOpacity() == PixelFormat.OPAQUE;
    }

    /** Whether the app's class draws its children by code of its own, as Compose's root view does. */
    private static boolean draws(ViewGroup view) {
        for (Class<?> type = view.getClass(); type != null && type != ViewGroup.class; type = type.getSuperclass()) {
            if (type.getClassLoader() == ViewGroup.class.getClassLoader()) {
                return false;
            }
            for (Method method : methods(type)) {
                if ("dispatchDraw".equals(method.getName())) {
                    return true;
                }
            }
        }
        return false;
    }

    private static final WeakHashMap<Class<?>, Method[]> METHODS = new WeakHashMap<>();

    private static Method[] methods(Class<?> type) {
        Method[] methods = METHODS.get(type);
        if (methods == null) {
            try {
                methods = type.getDeclaredMethods();
            } catch (LinkageError e) {
                methods = new Method[0];  // a class that names one the device has not
            }
            METHODS.put(type, methods);
        }
        return methods;
    }

    // --------------------------------------------- what its picture says of it
    /** The view's last picture, or null; a new one is made after this frame. */
    private Picture picture(View view) {
        wanted.add(view);
        return pictures.get(view);
    }

    private static void add(Picture picture, View view, Rect page, List<Rect> found) {
        if (picture == null) {
            return;
        }
        int[] at = new int[2];
        view.getLocationInWindow(at);
        for (int i = 0; i + 3 < picture.holes.length; i += 4) {
            Rect hole = new Rect(picture.holes[i], picture.holes[i + 1], picture.holes[i + 2], picture.holes[i + 3]);
            hole.offset(at[0] - picture.x, at[1] - picture.y);  // it moved since
            if (hole.intersect(page)) {
                found.add(hole);
            }
        }
    }

    private final Runnable look = new Runnable() {
        @Override public void run() {
            waiting = false;
            last = SystemClock.uptimeMillis();
            Rect page = new Rect();
            if (!webView.isAttachedToWindow() || !webView.getGlobalVisibleRect(page)) {
                return;
            }
            boolean other = false;
            for (View view : new ArrayList<>(wanted)) {
                if (!view.isAttachedToWindow()) {
                    continue;
                }
                Picture before = pictures.get(view), now = take(view, page);
                other |= before == null || before.failed != now.failed || before.x != now.x || before.y != now.y || !Arrays.equals(before.holes, now.holes);
                pictures.put(view, now);
            }
            if (other) {
                changed.run();
            }
        }
    };

    private Picture take(View view, Rect page) {
        Picture picture = new Picture();
        int[] at = new int[2];
        view.getLocationInWindow(at);
        picture.x = at[0];
        picture.y = at[1];
        boolean inside = false;
        for (ViewParent parent = webView.getParent(); parent != null && !inside; parent = parent.getParent()) {
            inside = parent == view;
        }
        int width = (page.width() + CELL - 1) / CELL, height = (page.height() + CELL - 1) / CELL;
        if (width <= 0 || height <= 0 || (long) width * height > 1 << 20) {
            return picture;
        }
        Bitmap small = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        int[] pixels = new int[width * height];
        try {
            Canvas canvas = new Canvas(small);
            canvas.scale(1f / CELL, 1f / CELL);
            canvas.translate(at[0] - page.left, at[1] - page.top);
            canvas.translate(-view.getScrollX(), -view.getScrollY());
            painting = inside;
            view.draw(canvas);
            small.getPixels(pixels, 0, width, 0, 0, width, height);
        } catch (RuntimeException e) {
            Log.w("AndroDosWebView", "A view over the page that is drawn only by the GPU: " + e);
            picture.failed = true;
            return picture;
        } finally {
            painting = false;
            small.recycle();
        }
        byte[] kinds = new byte[pixels.length];
        int thin = 0;
        for (int i = 0; i < pixels.length; i++) {
            kinds[i] = (byte) (inside ? overPage(pixels[i]) : Color.alpha(pixels[i]) < 24 ? NOTHING : Color.alpha(pixels[i]) < 200 ? THIN : SOLID);
            thin += kinds[i] == THIN ? 1 : 0;
        }
        picture.holes = holes(kinds, width, height, thin * 2 > kinds.length ? SOLID : THIN, page);
        return picture;
    }

    /** What is left of the page's green in a pixel says how much of the page shows through. */
    private static int overPage(int color) {
        int left = Color.green(color) - Math.max(Color.red(color), Color.blue(color));
        return left > 230 ? NOTHING : left > 40 ? THIN : SOLID;
    }

    /** The cells of at least this kind as few rectangles: rows of cells, equal rows below one another as one. */
    static int[] holes(byte[] kinds, int width, int height, int least, Rect page) {
        for (int step = 1; ; step *= 2) {
            List<int[]> all = new ArrayList<>(), open = new ArrayList<>();
            for (int y = 0; y < height; y += step) {
                List<int[]> row = new ArrayList<>();
                int from = -1;
                for (int x = 0; x <= width; x += step) {
                    boolean on = false;
                    for (int b = y; b < Math.min(height, y + step) && !on; b++) {
                        for (int a = x; a < Math.min(width, x + step) && !on; a++) {
                            on = kinds[b * width + a] >= least;
                        }
                    }
                    if (on && from < 0) {
                        from = x;
                    }
                    if (from >= 0 && (!on || x + step > width)) {
                        int[] run = {from, y, Math.min(width, on ? x + step : x), Math.min(height, y + step)};
                        for (int[] above : open) {
                            if (above[0] == run[0] && above[2] == run[2]) {
                                above[3] = run[3];
                                run = above;
                                break;
                            }
                        }
                        if (run[1] == y) {
                            all.add(run);
                        }
                        row.add(run);
                        from = -1;
                    }
                }
                open = row;
            }
            if (all.size() <= MOST / 2 || step >= 64) {
                int[] result = new int[all.size() * 4];
                for (int i = 0; i < all.size(); i++) {
                    int[] cell = all.get(i);
                    result[4 * i] = page.left + cell[0] * CELL;
                    result[4 * i + 1] = page.top + cell[1] * CELL;
                    result[4 * i + 2] = Math.min(page.right, page.left + cell[2] * CELL);
                    result[4 * i + 3] = Math.min(page.bottom, page.top + cell[3] * CELL);
                }
                return result;
            }
        }
    }
}
