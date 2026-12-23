// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.graphics.Rect;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManagerGlobal;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

/**
 * The PC's keyboard on a number pad that the app draws itself
 * (art/framework/WINDOW-HOST.md, "Keys on a number pad").
 *
 * <p>A calculator or a PIN screen made for a phone has buttons and often no
 * code for keys, so a key does nothing there, on a device with a keyboard as
 * well. When the app left a typed key unhandled and the focused window shows a
 * whole number pad (each of the digits 0 to 9 on a button of its own), the
 * button with the typed character is touched, as the user would with the
 * mouse. The engine sends the touch (framework_input.cpp); this class only
 * finds the place. Runs on the thread of the window's views.
 *
 * <p>What is typed can be a PIN: it is never written to a log.
 */
final class HostKeypad {
    private static final long NONE = -1;
    private static final int MAX_NODES = 3000;
    private static final int MAX_DEPTH = 100;

    /** A button: what takes the touch, its label, and where it is in the window. */
    static final class Button {
        final Object owner;
        final Rect bounds;
        String label;
        boolean ambiguous;

        Button(Object owner, Rect bounds) {
            this.owner = owner;
            this.bounds = bounds;
        }
    }

    private final View root;
    private final int[] origin = new int[2];
    private final List<Button> buttons = new ArrayList<>();
    private int nodes;

    private HostKeypad(View root) {
        this.root = root;
        root.getLocationOnScreen(origin);
    }

    /**
     * A key that types a character and that the app did not handle: the point
     * of the window to touch (x in the upper half, y in the lower), or -1.
     * '\b' is Backspace; keyCode is Android's.
     */
    static long press(int typed, int keyCode) {
        View root = focusedRoot();
        return root == null || HostInputMethodManager.hasEditor() ? NONE : find(root, labels((char) typed, keyCode));
    }

    /**
     * Enter, before the app gets it: the "=" of a number pad, or -1. Only while
     * the window is in touch mode, where no app sees this press for what it is:
     * the framework takes the first Enter to leave touch mode, or gives it to
     * the view that gets the focus then, the first button of the screen. With
     * the focus moved by Tab or the arrows, Enter presses the focused view.
     */
    static long enter() {
        View root = focusedRoot();
        return root == null || !root.isInTouchMode() || HostInputMethodManager.hasEditor() ? NONE
                : find(root, new String[] {"=", "\uff1d"});
    }

    private static View focusedRoot() {
        for (View root : WindowManagerGlobal.getInstance().getWindowViews()) {
            if (root.hasWindowFocus()) {
                return root;
            }
        }
        return null;
    }

    static long find(View root, String[] labels) {
        try {
            HostKeypad pad = new HostKeypad(root);
            pad.collect(root, null, 0);
            Button button = pick(pad.buttons, labels);
            if (button == null) {
                return NONE;
            }
            int x = button.bounds.centerX();
            int y = button.bounds.centerY();
            return pad.reaches(button, x, y) ? (long) x << 32 | y : NONE;
        } catch (RuntimeException e) {
            // The app's own views and nodes are asked; what they throw is not the key's fault.
            HostLog.record("keypad " + e.getClass().getName());
            return NONE;
        }
    }

    /** The labels a button for the typed character can have, the likeliest first. */
    static String[] labels(char typed, int keyCode) {
        switch (typed) {
            case '\b': return new String[] {"\u232b", "\u2190", "DEL"};
            case '*': return new String[] {"*", "\u00d7", "\u2715", "\u2217", "x"};
            case '/': return new String[] {"/", "\u00f7", "\u2215"};
            case '-': return new String[] {"-", "\u2212", "\u2013"};
            case '+': return new String[] {"+", "\uff0b"};
            case '=': return new String[] {"=", "\uff1d"};
            // The numeric keypad's decimal key types the one of Windows' language, the app shows its own.
            case '.': return new String[] {".", ",", "\u066b"};
            case ',': return new String[] {",", ".", "\u066b"};
            default: break;
        }
        String own = String.valueOf(typed);
        // The key of a Latin letter types another one in Hebrew: the button "C" is still that key.
        return keyCode >= 29 && keyCode <= 54 ? new String[] {own, String.valueOf((char) ('A' + keyCode - 29))}
                : new String[] {own};
    }

    /** The button to press, or null: no whole number pad, no such button, or more than one. */
    static Button pick(List<Button> buttons, String[] labels) {
        Button[] digits = new Button[10];
        Button size = null;
        for (int pass = 0; pass < 2; pass++) {
            for (int digit = 0; digit < 10; digit++) {
                List<Button> found = labelled(buttons, String.valueOf(digit));
                if (found.isEmpty()) {
                    return null;
                }
                if (found.size() == 1) {
                    digits[digit] = found.get(0);
                    size = size == null || digit == 1 ? found.get(0) : size;
                } else if (pass == 1) {
                    // A display that can be pressed and shows one digit: the pad's
                    // button is the one as large as the pad's others.
                    digits[digit] = alike(found, size);
                    if (digits[digit] == null) {
                        return null;
                    }
                }
            }
            if (size == null) {
                return null;
            }
        }
        for (String label : labels) {
            if (label.length() == 1 && label.charAt(0) >= '0' && label.charAt(0) <= '9') {
                return digits[label.charAt(0) - '0'];
            }
            List<Button> found = labelled(buttons, label);
            if (!found.isEmpty()) {
                return found.size() == 1 ? found.get(0) : null;
            }
        }
        return null;
    }

    private static List<Button> labelled(List<Button> buttons, String label) {
        List<Button> found = new ArrayList<>();
        for (Button button : buttons) {
            if (!button.ambiguous && label.equalsIgnoreCase(button.label)) {
                found.add(button);
            }
        }
        return found;
    }

    private static Button alike(List<Button> found, Button size) {
        Button one = null;
        for (Button button : found) {
            if (Math.abs(button.bounds.width() - size.bounds.width()) <= 4
                    && Math.abs(button.bounds.height() - size.bounds.height()) <= 4) {
                if (one != null) {
                    return null;
                }
                one = button;
            }
        }
        return one;
    }

    /** A label a button can be found by, or null. Digits of every script are 0 to 9. */
    private static String label(CharSequence text) {
        String label = text == null ? "" : text.toString().trim();
        if (label.isEmpty() || label.length() > 3) {
            return null;
        }
        int digit = label.length() == 1 ? Character.digit(label.charAt(0), 10) : -1;
        return digit >= 0 ? String.valueOf(digit) : label;
    }

    /** A label found in a button: its digit is what it is called ("2" over "ABC", "0" beside "+"). */
    private static void name(Button button, String label) {
        if (button == null || label == null) {
            return;
        }
        boolean digit = Character.isDigit(label.charAt(0)) && label.length() == 1;
        boolean had = button.label != null && button.label.length() == 1 && Character.isDigit(button.label.charAt(0));
        if (digit && had) {
            button.ambiguous |= !label.equals(button.label);  // a row that holds the digits, not a button
        } else if (button.label == null || digit) {
            button.label = label;
        }
    }

    private void collect(View view, Button around, int depth) {
        if (view.getVisibility() != View.VISIBLE || view.getAlpha() == 0 || depth > MAX_DEPTH || ++nodes > MAX_NODES
                || view instanceof android.webkit.WebView) {  // a page gets its keys itself
            return;
        }
        Button button = around;
        if (view.isClickable()) {
            Rect seen = new Rect();
            button = view.isEnabled() && view.getGlobalVisibleRect(seen) ? new Button(view, seen) : null;
            if (button != null) {
                buttons.add(button);
            }
        }
        String label = view instanceof TextView ? label(((TextView) view).getText()) : null;
        name(button, label != null ? label : label(view.getContentDescription()));
        AccessibilityNodeProvider provider = view.getAccessibilityNodeProvider();
        if (provider != null) {
            // Jetpack Compose draws a whole screen in one view; its nodes are the buttons.
            collect(provider, AccessibilityNodeProvider.HOST_VIEW_ID, view, null, 0);
        }
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++) {
                collect(group.getChildAt(i), button, depth + 1);
            }
        }
    }

    private void collect(AccessibilityNodeProvider provider, int id, View host, Button around, int depth) {
        AccessibilityNodeInfo node = depth > MAX_DEPTH || ++nodes > MAX_NODES ? null : provider.createAccessibilityNodeInfo(id);
        if (node == null) {
            return;
        }
        Button button = around;
        if (depth > 0) {
            if (node.isClickable()) {
                Rect bounds = new Rect();
                node.getBoundsInScreen(bounds);
                bounds.offset(-origin[0], -origin[1]);
                button = node.isEnabled() && node.isVisibleToUser() && !bounds.isEmpty() ? new Button(host, bounds) : null;
                if (button != null) {
                    buttons.add(button);
                }
            }
            String label = label(node.getText());
            name(button, label != null ? label : label(node.getContentDescription()));
        }
        for (int i = 0; i < node.getChildCount(); i++) {
            int child = AccessibilityNodeInfo.getVirtualDescendantId(node.getChildId(i));
            // A real child view of the view (none of its own nodes) is asked with the views.
            if (child != AccessibilityNodeProvider.HOST_VIEW_ID && child != id) {
                collect(provider, child, host, button, depth + 1);
            }
        }
    }

    /** Whether a touch at the point goes to the button, and not to something over it. */
    private boolean reaches(Button button, int x, int y) {
        View hit = hit(root, x, y);
        if (hit == button.owner) {
            return true;
        }
        // Nodes: the view that draws them takes the touch without being clickable itself.
        View owner = (View) button.owner;
        if (owner.isClickable()) {
            return false;
        }
        for (View view = owner; hit != null && view != null; ) {
            if (view == hit) {
                return true;
            }
            view = view.getParent() instanceof View ? (View) view.getParent() : null;
        }
        return hit == null;
    }

    /** The topmost clickable view at the point of the window, or null. */
    private static View hit(View view, float x, float y) {
        if (view.getVisibility() != View.VISIBLE || x < 0 || y < 0 || x >= view.getWidth() || y >= view.getHeight()) {
            return null;
        }
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            // The group's own list when it draws in another order: a copy, and
            // cleared, as dispatchTouchEvent leaves it.
            List<View> sorted = group.buildTouchDispatchChildList();
            List<View> order = sorted == null ? null : new ArrayList<>(sorted);
            if (sorted != null) {
                sorted.clear();
            }
            for (int i = group.getChildCount() - 1; i >= 0; i--) {
                View child = order != null ? order.get(i) : group.getChildAt(i);
                View hit = hit(child, x + group.getScrollX() - child.getX(), y + group.getScrollY() - child.getY());
                if (hit != null) {
                    return hit;
                }
            }
        }
        return view.isClickable() || view.isLongClickable() ? view : null;
    }
}
