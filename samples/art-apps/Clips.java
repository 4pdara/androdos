// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.PersistableBundle;
import android.widget.TextView;

import java.io.File;

/**
 * Copy and paste with Windows (art/framework/ACTIVITY-HOST.md, "The
 * clipboard"). scripts/apps-windows-tests.py is the other program: it copies,
 * chooses which window is in front, makes the file "clip-<step>" and looks at
 * Windows' clipboard after the step. Each step writes "clip_<step>=ok" (or what
 * went wrong) to files/apps.txt.
 */
final class Clips {
    private static final Handler main = new Handler(Looper.getMainLooper());
    private static final String[] STEPS = {"read", "own", "sensitive", "other", "background", "large"};

    private Clips() {}

    static void start(Activity activity) {
        TextView view = new TextView(activity);
        view.setText("Clips");
        activity.setContentView(view);
        await(activity, 0);
    }

    private static void await(final Activity activity, final int step) {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                if (!new File(activity.getFilesDir(), "clip-" + STEPS[step]).exists()) {
                    await(activity, step);
                    return;
                }
                String wrong;
                try {
                    wrong = step(activity.getSystemService(ClipboardManager.class), STEPS[step]);
                } catch (Throwable e) {
                    wrong = String.valueOf(e);
                }
                AppsActivity.record(activity, "clip_" + STEPS[step], wrong.isEmpty() ? "ok" : wrong);
                if (step + 1 < STEPS.length) {
                    await(activity, step + 1);
                }
            }
        }, 200);
    }

    private static String step(ClipboardManager clipboard, String step) {
        switch (step) {
            case "read": {  // copied in Windows before the app started
                String wrong = text(clipboard, "windows ראשון\nשורה שנייה", false);
                clipboard.setPrimaryClip(ClipData.newPlainText("own", "app שלום\nline two"));
                return wrong;
            }
            case "own": {
                String wrong = text(clipboard, "app שלום\nline two", false)
                        + ("own".contentEquals(String.valueOf(clipboard.getPrimaryClipDescription().getLabel())) ? "" : "another label; ");
                ClipData secret = ClipData.newPlainText("", "app secret סוד");
                PersistableBundle extras = new PersistableBundle();
                extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
                secret.getDescription().setExtras(extras);
                clipboard.setPrimaryClip(secret);
                return wrong;
            }
            case "sensitive":
                return text(clipboard, "windows password", true);
            case "other": {  // something without text was copied in Windows
                String wrong = clipboard.hasPrimaryClip() || clipboard.getPrimaryClip() != null || clipboard.getPrimaryClipDescription() != null ? "an old clip; " : "";
                clipboard.setPrimaryClip(ClipData.newRawUri("uri", Uri.parse("content://com.androdos.appsfixture/1")));
                return wrong + (clipboard.getPrimaryClip().getItemAt(0).getUri() == null || clipboard.hasText() ? "not its own clip" : "");
            }
            case "background": {  // another program's window is in front
                String wrong = clipboard.hasText() || clipboard.getPrimaryClip().getItemAt(0).getUri() == null ? "read in the background; " : "";
                clipboard.setPrimaryClip(ClipData.newPlainText("", "app from the background"));
                return wrong + text(clipboard, "app from the background", false);
            }
            default: {
                String wrong = clipboard.getPrimaryClip() == null ? "" : "a text without limit; ";
                clipboard.setPrimaryClip(ClipData.newPlainText("", "app to be cleared"));
                clipboard.clearPrimaryClip();
                return wrong + (clipboard.hasPrimaryClip() ? "not cleared" : "");
            }
        }
    }

    /** Empty when every way to ask about the clip answers with this text. */
    private static String text(ClipboardManager clipboard, String want, boolean sensitive) {
        ClipDescription description = clipboard.getPrimaryClipDescription();
        ClipData clip = clipboard.getPrimaryClip();
        if (!clipboard.hasPrimaryClip() || !clipboard.hasText() || description == null || clip == null) {
            return "no text; ";
        }
        String wrong = want.contentEquals(clip.getItemAt(0).getText()) ? "" : "another text, " + clip.getItemAt(0).getText().length() + " long; ";
        for (ClipDescription each : new ClipDescription[] {description, clip.getDescription()}) {
            PersistableBundle extras = each.getExtras();
            if (!each.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN) || (extras != null && extras.getBoolean(ClipDescription.EXTRA_IS_SENSITIVE)) != sensitive) {
                wrong += "described as " + each.getMimeType(0) + " " + (extras == null ? "without extras; " : "with extras; ");
            }
        }
        return wrong;
    }
}
