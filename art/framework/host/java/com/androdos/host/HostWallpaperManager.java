// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.IWallpaperManager;
import android.app.WallpaperColors;
import android.app.WallpaperManager;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Binder;
import android.os.IBinder;
import android.view.SurfaceControl;
import android.view.WindowManager;
import java.io.IOException;
import java.io.InputStream;

/**
 * Host side of {@code IWallpaperManager} ({@code wallpaper}): the device's
 * wallpaper is its factory default, as WallpaperManagerService has it before
 * anyone sets one. Launchers draw over it (KISS and Fossify Launcher ask for
 * FLAG_SHOW_WALLPAPER and showed an almost blank window without it, matrix
 * run 49607919329), and apps that theme themselves from it read its colours
 * (Read You's dynamic palette).
 *
 * <ul>
 * <li>The image is the default WallpaperManager itself opens
 * ({@link WallpaperManager#openDefaultWallpaper}: the framework's
 * {@code default_wallpaper} drawable). The service returns no wallpaper file,
 * so {@code getDrawable()} and {@code peekDrawable()} give that default, as
 * the original client does when no wallpaper is set. Without a default image
 * the wallpaper is a solid image of SystemUI's default seed colour (monet's
 * GOOGLE_BLUE, #1B6EF3).</li>
 * <li>Its colours ({@code getWallpaperColors}, system and lock) are
 * {@link WallpaperColors#fromBitmap} of that image, as ImageWallpaper reports
 * them for a static image.</li>
 * <li>A window with FLAG_SHOW_WALLPAPER gets the wallpaper below it from the
 * compositor ({@link HostCompositor#showWallpaper}): the image scaled to
 * cover the window, centred, as ImageWallpaper draws it.</li>
 * <li>Wallpapers are supported; setting one is not allowed (the desktop's
 * wallpaper is not the app's: as with DISALLOW_SET_WALLPAPER), and there is
 * no live wallpaper, no separate lock wallpaper and no dimming.</li>
 * </ul>
 */
final class HostWallpaperManager extends IWallpaperManager.Default {
    static final String DESCRIPTOR = "android.app.IWallpaperManager";
    static final String SERVICE = "wallpaper";
    /** SystemUI's default seed colour (monet ColorScheme GOOGLE_BLUE). */
    private static final int DEFAULT_SEED = 0xFF1B6EF3;
    /** The longest side the image is decoded at (the compositor scales it). */
    private static final int MAX_SIDE = 1600;
    private static final Object LOCK = new Object();
    private static Bitmap image;
    private static boolean loaded;
    private static boolean sent;
    private static WallpaperColors colors;
    private final Binder binder = new Binder(DESCRIPTOR);

    HostWallpaperManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** The default wallpaper image, decoded once (null only if decoding fails entirely). */
    static Bitmap image() {
        synchronized (LOCK) {
            if (loaded) {
                return image;
            }
            loaded = true;
            Context context = android.app.ActivityThread.currentApplication();
            String source = "default_wallpaper";
            try {
                if (context != null) {
                    BitmapFactory.Options bounds = new BitmapFactory.Options();
                    bounds.inJustDecodeBounds = true;
                    try (InputStream in = WallpaperManager.openDefaultWallpaper(context, WallpaperManager.FLAG_SYSTEM)) {
                        if (in != null) {
                            BitmapFactory.decodeStream(in, null, bounds);
                        }
                    }
                    if (bounds.outWidth > 0 && bounds.outHeight > 0) {
                        BitmapFactory.Options options = new BitmapFactory.Options();
                        options.inPreferredConfig = Bitmap.Config.ARGB_8888;
                        while (Math.max(bounds.outWidth, bounds.outHeight) / (options.inSampleSize > 0 ? options.inSampleSize : 1) > MAX_SIDE) {
                            options.inSampleSize = options.inSampleSize > 0 ? options.inSampleSize * 2 : 2;
                        }
                        try (InputStream in = WallpaperManager.openDefaultWallpaper(context, WallpaperManager.FLAG_SYSTEM)) {
                            image = in != null ? BitmapFactory.decodeStream(in, null, options) : null;
                        }
                    }
                }
            } catch (IOException | RuntimeException e) {
                HostLog.record("wallpaper.default " + e);
                image = null;
            }
            if (image == null) {
                source = "seed";
                image = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
                image.eraseColor(DEFAULT_SEED);
            }
            HostLog.record("wallpaper.image " + source + " " + image.getWidth() + "x" + image.getHeight());
            return image;
        }
    }

    /** Shows (or stops showing) the wallpaper below a top-level window, by its attributes. */
    static void show(SurfaceControl layer, WindowManager.LayoutParams attrs) {
        boolean wants = attrs != null && (attrs.flags & WindowManager.LayoutParams.FLAG_SHOW_WALLPAPER) != 0;
        if (wants) {
            synchronized (LOCK) {
                if (!sent) {
                    Bitmap bitmap = image();
                    int width = bitmap.getWidth();
                    int height = bitmap.getHeight();
                    int[] pixels = new int[width * height];
                    bitmap.getPixels(pixels, 0, width, 0, 0, width, height);
                    HostCompositor.setWallpaper(pixels, width, height);
                    sent = true;
                    HostLog.record("wallpaper.show " + attrs.getTitle());
                }
            }
        }
        HostCompositor.showWallpaper(layer, wants);
    }

    @Override
    public WallpaperColors getWallpaperColors(int which, int userId, int displayId) {
        synchronized (LOCK) {
            if (colors == null) {
                colors = WallpaperColors.fromBitmap(image());
                HostLog.record("wallpaper.colors " + colors);
            }
            return colors;
        }
    }

    @Override
    public boolean isWallpaperSupported(String callingPackage) {
        return true;
    }

    @Override
    public boolean isSetWallpaperAllowed(String callingPackage) {
        return false;
    }

    @Override
    public boolean lockScreenWallpaperExists() {
        return false;
    }
}
