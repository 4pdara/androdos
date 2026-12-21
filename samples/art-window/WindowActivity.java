// SPDX-License-Identifier: Apache-2.0
package com.androdos.windowfixture;

import android.app.Activity;
import android.content.pm.ActivityInfo;
import android.content.res.Configuration;
import android.graphics.Color;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

// The window fixture (art/framework/WINDOW-HOST.md "Window modes"): after
// every layout whose result differs from the last one, it writes what the app
// sees of its window to files/window.txt (ending with end=1): the
// Configuration of its Resources as Android gives it (orientation,
// screenWidthDp, screenHeightDp, smallestScreenWidthDp, screenLayout,
// densityDpi), its content view's size in pixels, the display metrics and the
// activity's requested orientation, with a count of the reports. It draws a
// coloured background and its configuration as text.
public class WindowActivity extends Activity {
    private TextView view;
    private String last = "";
    private int reports;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x1e, 0x6f, 0x5c));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        setContentView(view);
        view.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            @Override
            public void onGlobalLayout() {
                report();
            }
        });
    }

    private void report() {
        Configuration c = getResources().getConfiguration();
        DisplayMetrics metrics = getResources().getDisplayMetrics();
        String text = "orientation=" + c.orientation + "\n"
                + "screen_width_dp=" + c.screenWidthDp + "\n"
                + "screen_height_dp=" + c.screenHeightDp + "\n"
                + "smallest_screen_width_dp=" + c.smallestScreenWidthDp + "\n"
                + "screen_layout_size=" + (c.screenLayout & Configuration.SCREENLAYOUT_SIZE_MASK) + "\n"
                + "screen_layout_long=" + (c.screenLayout & Configuration.SCREENLAYOUT_LONG_MASK) + "\n"
                + "density_dpi=" + c.densityDpi + "\n"
                + "view=" + view.getWidth() + "x" + view.getHeight() + "\n"
                + "metrics=" + metrics.widthPixels + "x" + metrics.heightPixels + "\n"
                + "requested_orientation=" + getRequestedOrientation() + "\n"
                + "portrait_constant=" + ActivityInfo.SCREEN_ORIENTATION_PORTRAIT + "\n";
        if (text.equals(last) || view.getWidth() <= 0) {
            return;
        }
        last = text;
        reports++;
        view.setText((c.orientation == Configuration.ORIENTATION_PORTRAIT ? "portrait" : "landscape") + "\n"
                + c.screenWidthDp + " x " + c.screenHeightDp + " dp");
        // The last line ends a whole report (a reader may see one being written).
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "window.txt"))) {
            out.write((text + "reports=" + reports + "\nend=1\n").getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            // A report that cannot be written is missing; the check then fails.
        }
    }
}
