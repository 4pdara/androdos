// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * A calculator's screen that has buttons and no code for keys, as many made
 * for a phone (art/framework/WINDOW-HOST.md, "Keys on a number pad"), driven
 * from outside by scripts/apps-windows-tests.py. files/apps.txt says what the
 * buttons were pressed for ("pad"), how often the app took the key 9 itself
 * ("own"), and what the text field has, which the key E opens ("text"). At its
 * third character that field passes the typing to the next one ("next"), and
 * puts what came to it afterwards in front, as Telegram's country code does.
 * A star in the next field begins again in a window without an input method.
 * The key D opens a dialog as wide as the screen ("wide", "grown", "touched").
 */
final class Pad {
    private static EditText field;
    private static LinearLayout all;
    private static int own;
    private static boolean passing;

    private Pad() {}

    static void start(final Activity activity) {
        final StringBuilder pressed = new StringBuilder();
        final TextView display = new TextView(activity);
        display.setText("0");
        display.setTextSize(40);
        all = new LinearLayout(activity);
        all.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);
        all.setOrientation(LinearLayout.VERTICAL);
        all.addView(display);
        for (String row : new String[] {"789\u00f7", "456\u00d7", "123\u2212", "0.=+"}) {
            LinearLayout line = new LinearLayout(activity);
            for (final char c : row.toCharArray()) {
                TextView button = new TextView(activity);
                button.setText(String.valueOf(c));
                button.setTextSize(28);
                button.setGravity(Gravity.CENTER);
                button.setOnClickListener(new View.OnClickListener() {
                    @Override public void onClick(View view) {
                        pressed.append(c);
                        // The display shows one digit, as a button does.
                        display.setText(String.valueOf(c));
                        AppsActivity.record(activity, "pad", pressed.toString());
                    }
                });
                line.addView(button, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
            }
            all.addView(line, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        }
        activity.setContentView(all);
        AppsActivity.record(activity, "pad", "");
    }

    /**
     * A dialog as Compose makes them (Metrolist's account window): as wide as
     * its parent, as high as its content, which fades in. It changes its dim
     * and then grows downwards; a click in the part that came last closes it.
     */
    private static void wide(final Activity activity) {
        final android.app.Dialog dialog = new android.app.Dialog(activity);
        dialog.requestWindowFeature(android.view.Window.FEATURE_NO_TITLE);
        final View content = new View(activity);
        content.setBackgroundColor(android.graphics.Color.MAGENTA);
        final android.widget.FrameLayout holder = new android.widget.FrameLayout(activity);
        holder.addView(content, new android.widget.FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 200));
        dialog.setContentView(holder);
        final android.view.Window window = dialog.getWindow();
        window.setBackgroundDrawable(new android.graphics.drawable.ColorDrawable(android.graphics.Color.TRANSPARENT));
        window.setGravity(Gravity.TOP);
        window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        content.setAlpha(0);
        dialog.show();
        content.animate().alpha(1).setDuration(600).setStartDelay(100);
        content.postDelayed(new Runnable() {
            @Override public void run() {
                window.setDimAmount(0.3f);
                content.postDelayed(new Runnable() {
                    @Override public void run() {
                        AppsActivity.record(activity, "wide", content.getWidth() + "x" + content.getHeight() + " of " + all.getWidth());
                        content.getLayoutParams().height = 400;
                        content.requestLayout();
                        content.setOnTouchListener(new View.OnTouchListener() {
                            @Override public boolean onTouch(View view, android.view.MotionEvent event) {
                                if (event.getAction() == android.view.MotionEvent.ACTION_UP) {
                                    AppsActivity.record(activity, "touched", String.valueOf(event.getY() > 200));
                                    dialog.dismiss();
                                }
                                return true;
                            }
                        });
                        content.postDelayed(new Runnable() {
                            @Override public void run() {
                                AppsActivity.record(activity, "grown", content.getWidth() + "x" + content.getHeight() + " of " + all.getWidth());
                            }
                        }, 1000);
                    }
                }, 1000);
            }
        }, 1000);
    }

    /** As a field that shows a number in groups: it sets its own text after each character, which starts its input again. */
    private static void putBack(EditText into, CharSequence text) {
        passing = true;
        into.setText(text.toString());
        into.setSelection(into.length());
        passing = false;
    }

    /**
     * Both fields empty again, in a window that takes no input method, as
     * Telegram makes its own while it shows a number pad ("alone").
     */
    private static void withoutInputMethod(final Activity activity, EditText next) {
        passing = true;
        next.setText("");
        field.setText("");
        passing = false;
        field.requestFocus();
        activity.getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_ALT_FOCUSABLE_IM);
        field.postDelayed(new Runnable() {
            @Override public void run() {
                AppsActivity.record(activity, "alone", String.valueOf(field.isFocused()));
            }
        }, 1000);
    }

    /** The keys this screen knows: 9, which it takes itself, D and E. */
    static boolean takes(final Activity activity, KeyEvent event) {
        int code = event.getKeyCode();
        if (all == null || field != null || code != KeyEvent.KEYCODE_9 && code != KeyEvent.KEYCODE_D && code != KeyEvent.KEYCODE_E) {
            return false;
        }
        if (event.getAction() == KeyEvent.ACTION_DOWN && code == KeyEvent.KEYCODE_9) {
            AppsActivity.record(activity, "own", String.valueOf(++own));
        } else if (event.getAction() == KeyEvent.ACTION_UP && code == KeyEvent.KEYCODE_D) {
            wide(activity);
        } else if (event.getAction() == KeyEvent.ACTION_UP && code == KeyEvent.KEYCODE_E) {
            field = new EditText(activity);
            final EditText next = new EditText(activity);
            next.addTextChangedListener(new TextWatcher() {
                @Override public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
                @Override public void onTextChanged(CharSequence text, int start, int before, int count) {}
                @Override public void afterTextChanged(Editable text) {
                    AppsActivity.record(activity, "next", text.toString());
                    if (text.toString().endsWith("*")) {
                        next.post(new Runnable() {
                            @Override public void run() {
                                withoutInputMethod(activity, next);
                            }
                        });
                    } else if (!passing) {
                        putBack(next, text);
                    }
                }
            });
            field.addTextChangedListener(new TextWatcher() {
                @Override public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
                @Override public void onTextChanged(CharSequence text, int start, int before, int count) {}
                @Override public void afterTextChanged(Editable text) {
                    AppsActivity.record(activity, "text", text.toString());
                    if (text.length() >= 3 && !passing) {
                        passing = true;
                        String rest = text.toString().substring(3);
                        text.delete(3, text.length());
                        next.requestFocus();
                        if (rest.length() > 0) {
                            next.setText(rest + next.getText());
                        }
                        next.setSelection(next.length());
                        android.os.SystemClock.sleep(150);  // the user types on meanwhile
                        passing = false;
                    } else if (!passing) {
                        putBack(field, text);
                    }
                }
            });
            all.addView(next, 0);
            all.addView(field, 0);
            field.requestFocus();
            field.postDelayed(new Runnable() {
                @Override public void run() {
                    AppsActivity.record(activity, "field", String.valueOf(field.isFocused()));
                }
            }, 1000);
        }
        return true;
    }
}
