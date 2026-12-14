// SPDX-License-Identifier: Apache-2.0
package com.androdos.splitfixture;

import android.app.Activity;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

// The split APK fixture (art/framework/SPLIT-APK.md): an app installed as
// base.apk with a density split (config.mdpi), a language split (config.iw),
// an x86_64 ABI split and a feature split with code, as Google Play installs
// an app bundle on a phone. Its window shows one row from each split:
// - the Hebrew string of the language split (blue text),
// - the drawable of the density split (a solid PNG, nowhere else),
// - a value from libsplitnative.so of the ABI split (green text),
// - a class of the feature split (red text).
// After the first frame it writes split.txt (what each row shows, where it
// is in the window, and what ApplicationInfo and PackageManager say about
// the splits) and done.txt. A failure is written as error=... and shown.
public class SplitActivity extends Activity {
    static final int GREETING_COLOR = 0xFF0000FF, NATIVE_COLOR = 0xFF00A000, FEATURE_COLOR = 0xFFFF0000;
    static final int SWATCH_SIZE = 120;

    private final StringBuilder report = new StringBuilder();
    private boolean written;

    private void record(String key, Object value) {
        report.append(key).append('=').append(String.valueOf(value).replace('\n', ' ')).append('\n');
    }

    private TextView row(LinearLayout root, String text, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextColor(color);
        view.setTextSize(30);
        view.setTypeface(Typeface.DEFAULT_BOLD);
        view.setPadding(0, 8, 0, 8);
        root.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return view;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        final LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.WHITE);
        root.setPadding(24, 24, 24, 24);
        // The language split: the device's locale is he-IL.
        String greeting;
        try {
            greeting = getString(R.string.split_greeting);
        } catch (RuntimeException e) {
            greeting = "error " + e;
            record("error", "greeting " + e);
        }
        record("greeting", greeting);
        final TextView greetingView = row(root, greeting, GREETING_COLOR);
        // The density split: the drawable has an mdpi value only, in split_config.mdpi.apk.
        final ImageView swatch = new ImageView(this);
        try {
            Drawable drawable = getDrawable(R.drawable.split_swatch);
            swatch.setImageDrawable(drawable);
            record("drawable_class", drawable.getClass().getName());
            record("drawable_size", drawable.getIntrinsicWidth() + "x" + drawable.getIntrinsicHeight());
            if (drawable instanceof BitmapDrawable) {
                Bitmap bitmap = ((BitmapDrawable) drawable).getBitmap();
                record("drawable_pixel", String.format("%08x", bitmap.getPixel(bitmap.getWidth() / 2, bitmap.getHeight() / 2)));
            }
        } catch (RuntimeException e) {
            record("error", "drawable " + e);
        }
        swatch.setScaleType(ImageView.ScaleType.FIT_XY);
        root.addView(swatch, new LinearLayout.LayoutParams(SWATCH_SIZE, SWATCH_SIZE));
        // The ABI split: libsplitnative.so, extracted from split_config.x86_64.apk.
        String nativeText;
        try {
            System.loadLibrary("splitnative");
            nativeText = NativeBridge.nativeName() + " sum=" + NativeBridge.nativeSum(100);
        } catch (Throwable e) {
            nativeText = "error " + e;
            record("error", "native " + e);
        }
        record("native", nativeText);
        final TextView nativeView = row(root, nativeText, NATIVE_COLOR);
        // The feature split: a class only split_feature.apk holds, from the app's class loader.
        String featureText;
        try {
            Class<?> greeter = getClassLoader().loadClass("com.androdos.splitfixture.feature.FeatureGreeter");
            featureText = (String) greeter.getMethod("greet").invoke(null);
        } catch (Throwable e) {
            featureText = "error " + e;
            record("error", "feature " + e);
        }
        record("feature", featureText);
        final TextView featureView = row(root, featureText, FEATURE_COLOR);
        setContentView(root);
        root.getViewTreeObserver().addOnDrawListener(new ViewTreeObserver.OnDrawListener() {
            @Override
            public void onDraw() {
                root.post(new Runnable() {
                    @Override
                    public void run() {
                        finishReport(greetingView, swatch, nativeView, featureView);
                    }
                });
            }
        });
    }

    private static String where(View view) {
        int[] at = new int[2];
        view.getLocationInWindow(at);
        return at[0] + "," + at[1] + "," + view.getWidth() + "," + view.getHeight();
    }

    private void finishReport(TextView greeting, ImageView swatch, TextView nativeView, TextView feature) {
        if (written || greeting.getWidth() == 0) {
            return;
        }
        written = true;
        record("greeting_rect", where(greeting));
        record("swatch_rect", where(swatch));
        record("native_rect", where(nativeView));
        record("feature_rect", where(feature));
        record("greeting_shown", greeting.isShown() + " " + greeting.getText());
        record("native_shown", nativeView.isShown() + " " + nativeView.getText());
        record("feature_shown", feature.isShown() + " " + feature.getText());
        // What the app sees about its own installation.
        ApplicationInfo own = getApplicationInfo();
        record("source_dir", own.sourceDir);
        record("split_names", Arrays.toString(own.splitNames));
        record("split_source_dirs", Arrays.toString(own.splitSourceDirs));
        record("split_public_source_dirs", Arrays.toString(own.splitPublicSourceDirs));
        String[] libraries = new File(own.nativeLibraryDir).list();
        if (libraries != null) {
            Arrays.sort(libraries);
        }
        record("native_library_dir", own.nativeLibraryDir + " " + Arrays.toString(libraries));
        try {
            ApplicationInfo pm = getPackageManager().getApplicationInfo(getPackageName(), 0);
            record("pm_split_source_dirs", Arrays.toString(pm.splitSourceDirs));
            record("pm_split_names", Arrays.toString(pm.splitNames));
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            record("pm_package_split_names", Arrays.toString(info.splitNames));
            record("pm_version_code", info.getLongVersionCode());
        } catch (Exception e) {
            record("error", "package manager " + e);
        }
        // The original LoadedApk's class loader: its path names every APK with code.
        record("class_loader", getClassLoader());
        write("split.txt", report.toString());
        write("done.txt", "done");
    }

    private void write(String name, String text) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
    }
}
