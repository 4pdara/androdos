// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;
import android.view.inputmethod.EditorInfo;
import android.window.ImeOnBackInvokedDispatcher;

import com.android.internal.inputmethod.IInputMethodClient;
import com.android.internal.inputmethod.IRemoteAccessibilityInputConnection;
import com.android.internal.inputmethod.IRemoteInputConnection;
import com.android.internal.inputmethod.InputBindResult;
import com.android.internal.inputmethod.InputConnectionCommandHeader;
import com.android.internal.view.IInputMethodManager;

/**
 * Host side of {@code IInputMethodManager} ({@code input_method}) and the
 * AndroDos input method (A2; art/framework/WINDOW-HOST.md).
 *
 * <p>The app's original InputMethodManager starts input for its focused
 * editor and passes that editor's {@code IRemoteInputConnection}; the host
 * binds it (no separate IME process or session: the input method is the
 * Windows keyboard). Text the user types in the Win32 window arrives as
 * Unicode from the Windows keyboard layout (Hebrew included) and is committed
 * through that connection with {@code commitText}, backspace as
 * {@code deleteSurroundingText}, exactly as an IME sends them. Other calls keep
 * the AIDL default results.
 */
final class HostInputMethodManager extends IInputMethodManager.Default {
    static final String DESCRIPTOR = "com.android.internal.view.IInputMethodManager";
    static final String IME_ID = "com.androdos.host/.WindowsKeyboard";
    private static final Object LOCK = new Object();
    private static IRemoteInputConnection connection;
    private static EditorInfo editor;
    private static int sequence;
    /** Typed and not delivered yet; the first character stays until its field took it. */
    private static final StringBuilder waiting = new StringBuilder();
    private final Binder binder = new Binder(DESCRIPTOR);

    HostInputMethodManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void addClient(IInputMethodClient client, IRemoteInputConnection inputConnection, int displayId) {
        HostLog.record("input_method.addClient " + displayId);
    }

    /** Binds the focused editor's connection (or clears it for a non-editor). */
    private static InputBindResult start(int reason, EditorInfo info, IRemoteInputConnection inputConnection) {
        int seq;
        synchronized (LOCK) {
            connection = inputConnection;
            editor = inputConnection != null ? info : null;
            seq = ++sequence;
        }
        HostLog.record("input_method.startInput reason=" + reason + " editor="
                + (inputConnection != null && info != null ? info.packageName + " type=" + info.inputType : "none"));
        return new InputBindResult(InputBindResult.ResultCode.SUCCESS_WAITING_IME_BINDING, null, null, null,
                IME_ID, seq, false);
    }

    @Override
    public InputBindResult startInputOrWindowGainedFocus(int startInputReason, IInputMethodClient client,
            IBinder windowToken, int startInputFlags, int softInputMode, int windowFlags, EditorInfo editorInfo,
            IRemoteInputConnection inputConnection, IRemoteAccessibilityInputConnection remoteAccessibilityInputConnection,
            int unverifiedTargetSdkVersion, int userId, ImeOnBackInvokedDispatcher imeDispatcher,
            boolean imeRequestedVisible) {
        return start(startInputReason, editorInfo, inputConnection);
    }

    @Override
    public void startInputOrWindowGainedFocusAsync(int startInputReason, IInputMethodClient client,
            IBinder windowToken, int startInputFlags, int softInputMode, int windowFlags, EditorInfo editorInfo,
            IRemoteInputConnection inputConnection, IRemoteAccessibilityInputConnection remoteAccessibilityInputConnection,
            int unverifiedTargetSdkVersion, int userId, ImeOnBackInvokedDispatcher imeDispatcher,
            boolean imeRequestedVisible, int startInputSeq, boolean useAsyncShowHideMethod) {
        InputBindResult result = start(startInputReason, editorInfo, inputConnection);
        try {
            client.onStartInputResult(result, startInputSeq);
        } catch (RemoteException e) {
            HostLog.record("input_method.onStartInputResult failed " + e);
        }
    }

    /**
     * The app's InputMethodManager state (current root view, served and next
     * served views) and each root's window focus and focused view. Read
     * without the manager's lock: for the record only.
     */
    private static String clientState() {
        StringBuilder out = new StringBuilder();
        try {
            android.app.Application app = android.app.ActivityThread.currentApplication();
            Object imm = app != null ? app.getSystemService(android.view.inputmethod.InputMethodManager.class) : null;
            if (imm == null) {
                return "no-manager";
            }
            for (String name : new String[] {"mCurRootView", "mCurRootViewWindowFocused", "mServedView", "mNextServedView"}) {
                java.lang.reflect.Field field = android.view.inputmethod.InputMethodManager.class.getDeclaredField(name);
                field.setAccessible(true);
                out.append(name).append('=').append(describe(field.get(imm))).append(' ');
            }
            for (android.view.View root : android.view.WindowManagerGlobal.getInstance().getWindowViews()) {
                android.view.View focus = root.findFocus();
                out.append("[root ").append(describe(root.getViewRootImpl())).append(" windowFocus=")
                        .append(root.hasWindowFocus()).append(" focus=").append(describe(focus))
                        .append(focus != null ? " editor=" + focus.onCheckIsTextEditor() : "").append("] ");
            }
        } catch (Throwable t) {
            out.append("error=").append(t);
        }
        return out.toString().trim();
    }

    private static String describe(Object value) {
        if (value instanceof android.view.ViewRootImpl) {
            return "ViewRootImpl(" + ((android.view.ViewRootImpl) value).getTitle() + ")";
        }
        if (value instanceof android.view.View) {
            android.view.View view = (android.view.View) value;
            return view.getClass().getSimpleName() + "#" + Integer.toHexString(view.getId());
        }
        return String.valueOf(value);
    }

    /**
     * The focused window when it takes no input method
     * ({@code FLAG_ALT_FOCUSABLE_IM}), or null: Telegram's phone number screen,
     * which shows a number pad of its own. The app's InputMethodManager does not
     * follow the focus there, so the connection from before still belongs to the
     * field that had it then. A keyboard connected to a device types into the
     * focused field all the same: its keys never pass the input method.
     */
    private static android.view.View windowWithoutInputMethod() {
        for (android.view.View root : android.view.WindowManagerGlobal.getInstance().getWindowViews()) {
            if (root.hasWindowFocus()) {
                return root.hasImeFocus() ? null : root;
            }
        }
        return null;
    }

    /** Whether typed text has a field to go to: a bound editor, or the focused one of a window without an input method. */
    static boolean hasEditor() {
        try {
            android.view.View root = windowWithoutInputMethod();
            if (root != null) {
                android.view.View focus = root.findFocus();
                return focus != null && focus.onCheckIsTextEditor();
            }
        } catch (RuntimeException e) {
            // Asked on the engine's window thread while the app changes its views: the bound editor says it.
            HostLog.record("input_method.focus " + e.getClass().getName());
        }
        synchronized (LOCK) {
            return connection != null;
        }
    }

    /**
     * Text typed in a Win32 window (called by the engine's window thread):
     * committed to the bound editor; U+0008 deletes the character before the
     * cursor. Returns false when no editor is bound.
     *
     * <p>A field can pass the typing on while it takes a character (Telegram's
     * country code to the phone number, one box of a code to the next), or put
     * its text back in another form. So each character goes, on the thread of
     * the views, to the field that has the focus after the one before it, and
     * in a message of its own: a field that sets its text starts its input
     * again in a message after that, and the connection from before takes
     * nothing any more ("Session id mismatch"). In one message all that was
     * typed after the first digit was lost.
     */
    static boolean typed(final String text) {
        boolean editor = hasEditor();
        if (!editor && text != null && !text.isEmpty()) {
            // Typed with no editor bound: record what the app's
            // InputMethodManager tracks, to see why nothing is served.
            HostLog.record("input_method.typed unbound " + clientState());
        }
        if (!editor || text == null || text.isEmpty()) {
            return false;
        }
        boolean idle;
        synchronized (LOCK) {
            idle = waiting.length() == 0;
            waiting.append(text);
        }
        if (idle) {
            next();
        }
        HostLog.record("input_method.typed " + text.length());
        return true;
    }

    private static void next() {
        // (Not a constant: this class is there before the main looper.)
        new android.os.Handler(android.os.Looper.getMainLooper()).post(new Runnable() {
            @Override
            public void run() {
                int point;
                synchronized (LOCK) {
                    point = waiting.codePointAt(0);
                }
                boolean taken = false;
                try {
                    taken = deliver(point);
                } finally {
                    boolean more;
                    synchronized (LOCK) {
                        // Without a field the rest of what was typed for it goes nowhere.
                        waiting.delete(0, taken ? Character.charCount(point) : waiting.length());
                        more = waiting.length() > 0;
                    }
                    if (more) {
                        next();
                    }
                }
            }
        });
    }

    /**
     * A character for the focused field of a window without an input method, as
     * from a connected keyboard: the keys that type it, or, for one that the
     * virtual keyboard has no key for (Hebrew), an event with the character
     * itself, as Instrumentation.sendStringSync sends it. A TextView gets all
     * but digits so: of the keys of letters it would make capitals of its own.
     */
    private static boolean press(android.view.View root, int point) {
        android.view.KeyEvent[] events = null;
        if (point == '\b' || point == '\r') {
            int code = point == '\b' ? android.view.KeyEvent.KEYCODE_DEL : android.view.KeyEvent.KEYCODE_ENTER;
            events = new android.view.KeyEvent[] {
                    new android.view.KeyEvent(android.view.KeyEvent.ACTION_DOWN, code),
                    new android.view.KeyEvent(android.view.KeyEvent.ACTION_UP, code)};
        } else if (point >= '0' && point <= '9' || point < 0x80 && !(root.findFocus() instanceof android.widget.TextView)) {
            events = HostKeyboard.virtualKeyboard().getEvents(new char[] {(char) point});
        }
        if (events == null) {
            root.dispatchKeyEvent(new android.view.KeyEvent(android.os.SystemClock.uptimeMillis(),
                    new String(Character.toChars(point)), android.view.KeyCharacterMap.VIRTUAL_KEYBOARD, 0));
            return true;
        }
        for (android.view.KeyEvent event : events) {
            // (The map gives the events an old time; a field takes what is pressed now.)
            root.dispatchKeyEvent(android.view.KeyEvent.changeTimeRepeat(event, android.os.SystemClock.uptimeMillis(), 0));
        }
        return true;
    }

    /** On the thread of the views: a connection of this thread takes the character before commitText returns. */
    private static boolean deliver(int point) {
        android.view.View root = windowWithoutInputMethod();
        if (root != null) {
            return press(root, point);
        }
        android.app.Application app = android.app.ActivityThread.currentApplication();
        android.view.inputmethod.InputMethodManager manager = app != null
                ? app.getSystemService(android.view.inputmethod.InputMethodManager.class) : null;
        if (manager != null) {
            manager.checkFocus();  // binds the field that has the focus now, if it is another one
        }
        IRemoteInputConnection target;
        synchronized (LOCK) {
            target = connection;
        }
        if (target == null) {
            return false;  // the field went away meanwhile
        }
        InputConnectionCommandHeader header = new InputConnectionCommandHeader(0);
        try {
            if (point == '\b') {
                target.deleteSurroundingText(header, 1, 0);
            } else if (point == '\r') {
                target.commitText(header, "\n", 1);
            } else if (point >= ' ' || point == '\t') {
                target.commitText(header, new String(Character.toChars(point)), 1);
            }
        } catch (RemoteException e) {
            HostLog.record("input_method.typed failed " + e);
            return false;
        }
        return true;
    }

    // No Android input method is installed: text input comes from the Windows
    // keyboard through the host (HostKeyboard). The lists are empty, as
    // InputMethodManagerService gives them with no IME (HeliBoard read a null
    // list, matrix run 49236705704).
    @Override
    public com.android.internal.inputmethod.InputMethodInfoSafeList getInputMethodList(int userId, int directBootAwareness) {
        return com.android.internal.inputmethod.InputMethodInfoSafeList.empty();
    }

    @Override
    public com.android.internal.inputmethod.InputMethodInfoSafeList getEnabledInputMethodList(int userId) {
        return com.android.internal.inputmethod.InputMethodInfoSafeList.empty();
    }

    @Override
    public java.util.List<android.view.inputmethod.InputMethodSubtype> getEnabledInputMethodSubtypeList(String imiId,
            boolean allowsImplicitlyEnabledSubtypes, int userId) {
        return new java.util.ArrayList<>();
    }
}
