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
import android.view.ContextMenu;
import android.view.MenuItem;
import android.view.View;
import android.widget.EditText;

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
    private static final String[] STEPS = {"read", "own", "sensitive", "other", "background", "large", "menu"};

    private static ContextMenu menu;

    private Clips() {}

    static void start(Activity activity) {
        final EditText view = new EditText(activity);
        view.setText("Clips העתקה");
        view.setSelectAllOnFocus(true);
        view.setOnCreateContextMenuListener(new View.OnCreateContextMenuListener() {
            @Override public void onCreateContextMenu(ContextMenu made, View on, ContextMenu.ContextMenuInfo info) {
                menu = made;  // the text's own items are in it already
            }
        });
        activity.setContentView(view);
        view.requestFocus();
        main.postDelayed(new Runnable() {
            @Override public void run() {  // where the text is, for the script's right click
                int[] at = new int[2];
                view.getLocationInWindow(at);
                int x = at[0] + view.getTotalPaddingLeft() + (int) view.getLayout().getPrimaryHorizontal(2);
                int y = at[1] + view.getTotalPaddingTop() + view.getLayout().getHeight() / 2;
                AppsActivity.record(activity, "clip_point", x + " " + y);
            }
        }, 1500);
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
            case "menu": {  // the script pressed the right mouse button on the text
                if (menu == null || menu.findItem(android.R.id.paste) == null && menu.findItem(android.R.id.copy) == null) {
                    return "no context menu" + (menu == null ? "" : " with copy or paste, " + menu.size());
                }
                MenuItem copy = menu.findItem(android.R.id.copy);
                if (copy == null || !copy.isEnabled() || !menu.performIdentifierAction(android.R.id.copy, 0)) {
                    return "copy " + copy;
                }
                return text(clipboard, "Clips העתקה", false);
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
