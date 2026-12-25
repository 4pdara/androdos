// SPDX-License-Identifier: Apache-2.0
package com.androdos.processclient;

import android.accounts.Account;
import android.accounts.AccountManager;
import android.accounts.AccountManagerCallback;
import android.accounts.AccountManagerFuture;
import android.accounts.AuthenticatorDescription;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Message;
import android.os.Messenger;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.RemoteException;
import android.os.SharedMemory;
import android.system.OsConstants;
import android.view.ViewTreeObserver;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;

/**
 * Each step writes what came back to system.txt; the driver
 * (scripts/system-app-processes-windows-tests.py) reads it and clicks the sign-in button.
 */
public class ClientActivity extends Activity {
    static final String PUSH = "com.androdos.pushfixture", ACCOUNTS = "com.androdos.accountfixture", TYPE = "com.androdos.fixture";
    static final int WHO = 1, END = 2, INSTALL = 4;
    private static final StringBuilder report = new StringBuilder();
    private static ClientActivity current;
    private final Handler handler = new Handler(Looper.getMainLooper()) {
        @Override
        public void handleMessage(Message message) {
            Bundle data = message.getData();
            if (message.what == INSTALL) {
                record("store_install", data.getString("install"));
                register();
                return;
            }
            String prefix = ends == 0 ? "service_" : "service_again_";
            record(prefix + "who", data.getString("who"));
            record(prefix + "settings", data.getString("settings"));
            record(prefix + "pid", data.getInt("pid"));
            record(prefix + "uid", data.getInt("uid"));
            record(prefix + "hidden", data.getInt("hidden"));
            if (ends == 0) {
                send(INSTALL);  // the system's store installs an app, then the rest goes on
            } else {
                failingScreen();
            }
        }
    };
    private int ends;
    private TextView view;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            record(ends == 0 ? "service_connected" : "service_connected_again", name.flattenToShortString());
            service = new Messenger(binder);
            send(WHO);
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            ends++;
            record("service_disconnected", name.flattenToShortString());
        }
    };
    private Messenger service;

    static void record(String key, Object value) {
        synchronized (report) {
            report.append(key).append('=').append(String.valueOf(value).replace('\n', ' ')).append('\n');
            if (current != null) {
                current.write("system.txt", report.toString());
            }
        }
    }

    private interface Attempt {
        Object run() throws Exception;
    }

    private void attempt(String key, Attempt attempt) {
        Object result;
        try {
            result = attempt.run();
        } catch (Exception e) {
            result = e.getClass().getSimpleName() + " " + e.getMessage();
        }
        record(key, result);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        current = this;
        view = new TextView(this);
        view.setText("starting");
        setContentView(view);
        record("client", Process.myUid() + " " + Process.myPid());
        view.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            private boolean started;

            @Override
            public void onGlobalLayout() {
                if (!started) {
                    started = true;
                    handler.post(new Runnable() {
                        @Override
                        public void run() {
                            begin();
                        }
                    });
                }
            }
        });
    }

    private void begin() {
        settings();
        files();
        addresses();
        otherCode();
        modules();
        hostile();
        attempt("bind", new Attempt() {
            @Override
            public Object run() {
                return bindService(new Intent().setClassName(PUSH, PUSH + ".PushService"), connection, Context.BIND_AUTO_CREATE);
            }
        });
    }

    private void settings() {
        final Uri uri = Uri.parse("content://com.androdos.settingsfixture/all");
        attempt("settings", new Attempt() {
            @Override
            public Object run() {
                StringBuilder text = new StringBuilder();
                try (Cursor rows = getContentResolver().query(uri, null, null, null, null)) {
                    while (rows.moveToNext()) {
                        text.append(rows.getString(0)).append(':').append(rows.getString(1)).append(';');
                    }
                }
                return text;
            }
        });
        attempt("settings_call", new Attempt() {
            @Override
            public Object run() {
                return getContentResolver().call(uri, "read", "one", null).getString("value");
            }
        });
        attempt("settings_write", new Attempt() {
            @Override
            public Object run() {
                return getContentResolver().insert(uri, new ContentValues());
            }
        });
        attempt("settings_secret", new Attempt() {
            @Override
            public Object run() {
                return getContentResolver().query(Uri.parse("content://com.androdos.settingsfixture.secret/all"), null, null, null, null);
            }
        });
    }

    private static byte[] all(InputStream in) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] part = new byte[8192];
        for (int n; (n = in.read(part)) > 0; ) {
            out.write(part, 0, n);
        }
        return out.toByteArray();
    }

    /** Addresses of this app's provider for the other package: given, for reading only, and taken back. */
    private void addresses() {
        final Uri theirs = Uri.parse("content://com.androdos.settingsfixture"), mine = Uri.parse("content://" + getPackageName() + ".given/two");
        attempt("address", new Attempt() {
            private String ask(String method, Uri uri) {
                return getContentResolver().call(theirs, method, uri.toString(), null).getString("value");
            }

            @Override
            public Object run() {
                String text = ask("open", mine);
                grantUriPermission("com.androdos.settingsfixture", mine, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                text += "|" + ask("open", mine) + "|" + ask("change", mine) + "|" + ask("open", Uri.parse(mine.toString() + "/other"));
                revokeUriPermission(mine, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                return text + "|" + ask("open", mine);
            }
        });
        attempt("address_theirs", new Attempt() {
            @Override
            public Object run() throws Exception {
                try (InputStream in = getContentResolver().openInputStream(Uri.parse("content://com.androdos.settingsfixture.given/one"))) {
                    return new String(all(in), StandardCharsets.UTF_8);
                }
            }
        });
    }

    /** Code of the accounts' package, with its native library, in this process: how apps run Google's modules (maps). */
    private void otherCode() {
        attempt("package_code", new Attempt() {
            @Override
            public Object run() throws Exception {
                Context theirs = createPackageContext("com.androdos.accountfixture", CONTEXT_INCLUDE_CODE | CONTEXT_IGNORE_SECURITY);
                java.lang.reflect.Method make = theirs.getClassLoader().loadClass("com.androdos.accountfixture.Tokens").getDeclaredMethod("make", String.class, int.class);
                make.setAccessible(true);
                return make.invoke(null, "here", 7);
            }
        });
    }

    /** Code another package unpacked into its own data for every app: read and run here, not changed; and nothing else of that data. */
    private void modules() {
        final Uri uri = Uri.parse("content://com.androdos.settingsfixture/all");
        attempt("module", new Attempt() {
            @Override
            public Object run() throws Exception {
                String path = getContentResolver().call(uri, "module", null, null).getString("value");
                File file = new File(path);
                ClassLoader code = new dalvik.system.DexClassLoader(path, null, null, getClassLoader());
                Object name = code.loadClass("com.androdos.settingsfixture.Module").getMethod("name", int.class).invoke(null, 7);
                return path + "|" + file.getCanonicalPath() + "|" + file.canRead() + "|" + name;
            }
        });
        final String data = "/data/user/0/com.androdos.settingsfixture/";
        attempt("module_write", new Attempt() {
            @Override
            public Object run() throws Exception {
                new FileOutputStream(data + "app_chimera/m/other").close();
                return "written";
            }
        });
        attempt("module_replace", new Attempt() {
            @Override
            public Object run() {
                File file = new File(data + "app_chimera/m/00000001/module.apk");
                return file.delete() + " " + file.renameTo(new File(getFilesDir(), "taken.apk")) + " " + file.exists();
            }
        });
        attempt("module_beside", new Attempt() {
            @Override
            public Object run() throws Exception {
                return new FileInputStream(data + "files/own.txt").read();
            }
        });
    }

    /** File descriptors between this process and the provider's. */
    private void files() {
        final Uri uri = Uri.parse("content://com.androdos.settingsfixture/all");
        attempt("fd_read", new Attempt() {
            @Override
            public Object run() throws Exception {
                try (InputStream in = getContentResolver().openInputStream(Uri.withAppendedPath(uri, "file"))) {
                    return new String(all(in), StandardCharsets.UTF_8);
                }
            }
        });
        attempt("fd_write", new Attempt() {
            @Override
            public Object run() throws Exception {
                try (java.io.OutputStream out = getContentResolver().openOutputStream(Uri.withAppendedPath(uri, "file"), "rwt")) {
                    out.write("by the app".getBytes(StandardCharsets.UTF_8));
                }
                return "written";
            }
        });
        attempt("fd_pipe", new Attempt() {
            @Override
            public Object run() throws Exception {
                byte[] got;
                try (InputStream in = getContentResolver().openInputStream(Uri.withAppendedPath(uri, "pipe"))) {
                    got = all(in);
                }
                for (int i = 0; i < got.length; i++) {
                    if (got[i] != 'a' + i / 100000) {
                        return "another byte at " + i;
                    }
                }
                return got.length;
            }
        });
        attempt("fd_pipe_closed", new Attempt() {
            @Override
            public Object run() throws Exception {
                try (InputStream in = getContentResolver().openInputStream(Uri.withAppendedPath(uri, "pipe"))) {
                    in.read();
                }
                String said = "";
                for (int i = 0; i < 50 && said.isEmpty(); i++) {
                    Thread.sleep(100);
                    said = getContentResolver().call(uri, "pipe_end", null, null).getString("value");
                }
                return said;
            }
        });
        attempt("fd_given", new Attempt() {
            @Override
            public Object run() throws Exception {
                File file = new File(getFilesDir(), "mine.txt");
                write("mine.txt", "0123456789");
                Bundle given = new Bundle();
                ParcelFileDescriptor read = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
                new FileInputStream(read.getFileDescriptor()).read(new byte[4]);  // the position goes along
                given.putParcelable("file", read);
                ParcelFileDescriptor[] pair = ParcelFileDescriptor.createSocketPair();
                new FileOutputStream(pair[0].getFileDescriptor()).write("hello".getBytes(StandardCharsets.UTF_8));
                given.putParcelable("socket", pair[1]);
                SharedMemory memory = SharedMemory.create("fixture", 100000);
                ByteBuffer map = memory.mapReadWrite();
                map.put(0, (byte) 5).put(99999, (byte) 6);
                given.putParcelable("memory", memory);
                write("theirs.txt", "");
                File theirs = new File(getFilesDir(), "theirs.txt");
                ParcelFileDescriptor write = ParcelFileDescriptor.open(theirs, ParcelFileDescriptor.MODE_READ_WRITE);
                given.putParcelable("write", write);
                SharedMemory readOnly = SharedMemory.create("fixture", 4096);
                ByteBuffer first = readOnly.mapReadWrite();
                first.put(0, (byte) 9);
                SharedMemory.unmap(first);
                readOnly.setProtect(OsConstants.PROT_READ);
                given.putParcelable("memory_read", readOnly);
                Bundle result = getContentResolver().call(uri, "take", null, given);
                pair[1].close();
                String answer = new String(all(new FileInputStream(pair[0].getFileDescriptor())), StandardCharsets.UTF_8);
                String text = result.getString("file") + "|" + result.getString("read_only") + "|" + answer + "|" + result.getString("memory") + "|" + map.get(1)
                        + "|" + result.getString("memory_read") + "|" + given.hasFileDescriptors();
                try (InputStream in = new FileInputStream(theirs)) {
                    text += "|" + new String(all(in), StandardCharsets.UTF_8);
                }
                write.close();
                SharedMemory.unmap(map);
                pair[0].close();
                memory.close();
                readOnly.close();
                read.close();
                return text;
            }
        });
        attempt("fd_network", new Attempt() {
            @Override
            public Object run() throws Exception {
                // A socket of the network does not go to another process here: the app is told, and nothing hangs.
                java.net.Socket socket = new java.net.Socket();
                socket.bind(null);
                Bundle given = new Bundle();
                given.putParcelable("file", ParcelFileDescriptor.fromSocket(socket));
                try {
                    return getContentResolver().call(uri, "take", null, given);
                } finally {
                    socket.close();
                }
            }
        });
    }

    /** What an app must not reach. */
    private void hostile() {
        attempt("hidden_bind", new Attempt() {
            @Override
            public Object run() {
                return bindService(new Intent().setClassName(PUSH, PUSH + ".HiddenService"), connection, Context.BIND_AUTO_CREATE);
            }
        });
        attempt("hidden_activity", new Attempt() {
            @Override
            public Object run() {
                startActivity(new Intent().setClassName(ACCOUNTS, ACCOUNTS + ".ConsentActivity"));
                return "started";
            }
        });
        attempt("hidden_broadcast", new Attempt() {
            @Override
            public Object run() {
                sendBroadcast(new Intent("hidden").setClassName(PUSH, PUSH + ".HiddenReceiver"));
                return "sent";
            }
        });
        attempt("boot_broadcast", new Attempt() {
            @Override
            public Object run() {
                sendBroadcast(new Intent(Intent.ACTION_BOOT_COMPLETED).setPackage(ACCOUNTS));
                return "sent";
            }
        });
        attempt("send_permission", new Attempt() {
            @Override
            public Object run() {
                return checkSelfPermission(PUSH + ".permission.SEND") == PackageManager.PERMISSION_GRANTED;
            }
        });
        final Account account = new Account("forged@example.invalid", TYPE);
        attempt("account_forged", new Attempt() {
            @Override
            public Object run() {
                return AccountManager.get(ClientActivity.this).addAccountExplicitly(account, "x", null);
            }
        });
    }

    private void send(int what) {
        Message message = Message.obtain(null, what);
        message.replyTo = new Messenger(handler);
        try {
            service.send(message);
        } catch (RemoteException e) {
            record("error", "send " + e);
        }
    }

    /** Whether the app has had an activity in this process. */
    static boolean opened() {
        return current != null;
    }

    /** What the driver asks to be sent later, "MESSAGE:SECONDS ...", when the app no longer runs; once. */
    private String later() {
        File file = new File(getFilesDir(), "later.txt");
        try {
            return file.exists() ? new String(java.nio.file.Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8) : null;
        } catch (java.io.IOException e) {
            throw new RuntimeException(e);
        } finally {
            file.delete();
        }
    }

    private void register() {
        Intent mine = new Intent(this, PlainReceiver.class);
        String later = later();
        attempt("register", new Attempt() {
            @Override
            public Object run() {
                return startService(new Intent("com.androdos.pushfixture.REGISTER").setPackage(PUSH).putExtra("later", later)
                        .putExtra("app", PendingIntent.getBroadcast(ClientActivity.this, 0, mine, PendingIntent.FLAG_IMMUTABLE)));
            }
        });
    }

    static void pushed() {
        current.accounts();
    }

    private void accounts() {
        final AccountManager manager = AccountManager.get(this);
        StringBuilder types = new StringBuilder();
        for (AuthenticatorDescription d : manager.getAuthenticatorTypes()) {
            types.append(d.type).append(' ').append(d.packageName).append(' ').append(d.customTokens).append(';');
        }
        record("account_types", types);
        record("accounts_before", manager.getAccountsByType(TYPE).length);
        Bundle foreign = new Bundle();
        foreign.putBoolean("foreign", true);
        manager.addAccount(TYPE, null, null, foreign, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                result("account_foreign_screen", future);
                steps(manager);
            }
        }, handler);
    }

    /** A sign-in in two steps: what the app holds between them says nothing of the first, and one it made up is refused. */
    private void steps(final AccountManager manager) {
        Bundle options = new Bundle();
        options.putBoolean("steps", true);
        options.putString("first", "one");
        manager.startAddAccountSession(TYPE, null, null, options, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                Bundle first = result("account_first_step", future);
                Bundle step = first == null ? null : first.getBundle(AccountManager.KEY_ACCOUNT_SESSION_BUNDLE);
                if (step == null) {
                    add(manager);
                    return;
                }
                boolean says = false;
                for (String key : step.keySet()) {
                    says |= key.equals("steps") || String.valueOf(step.get(key)).contains("one}") || step.get(key) instanceof Bundle;
                }
                record("account_first_step_says", says);
                Bundle forged = new Bundle(step);
                for (String key : step.keySet()) {
                    if (!key.equals(AccountManager.KEY_ACCOUNT_TYPE)) {
                        forged.putString(key, "forged");
                    }
                }
                final Bundle own = step;
                manager.finishSession(forged, ClientActivity.this, new AccountManagerCallback<Bundle>() {
                    @Override
                    public void run(AccountManagerFuture<Bundle> refused) {
                        result("account_forged_step", refused);
                        Bundle more = new Bundle(own);
                        manager.finishSession(more, ClientActivity.this, new AccountManagerCallback<Bundle>() {
                            @Override
                            public void run(AccountManagerFuture<Bundle> finished) {
                                Bundle result = result("account_second_step", finished);
                                record("account_second_step_token", result == null ? null : result.getString(AccountManager.KEY_AUTHTOKEN));
                                add(manager);
                            }
                        }, handler);
                    }
                }, handler);
            }
        }, handler);
    }

    private void add(final AccountManager manager) {
        manager.addAccount(TYPE, null, null, null, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> added) {
                Bundle result = result("account_added", added);
                record("account_detail", result == null ? null : result.getString("detail"));
                signedIn(manager);
            }
        }, handler);
        view.setText("signing in");
    }

    private static Bundle result(String key, AccountManagerFuture<Bundle> future) {
        try {
            Bundle result = future.getResult();
            record(key, result.getString(AccountManager.KEY_ACCOUNT_NAME) + " " + result.getString(AccountManager.KEY_ACCOUNT_TYPE));
            return result;
        } catch (Exception e) {
            record(key, e.getClass().getSimpleName() + " " + e.getMessage());
            return null;
        }
    }

    private void signedIn(final AccountManager manager) {
        final Account[] all = manager.getAccountsByType(TYPE);
        record("accounts_after", all.length == 0 ? "none" : all.length + " " + all[0].name);
        if (all.length == 0) {
            finishReport();
            return;
        }
        attempt("account_password", new Attempt() {
            @Override
            public Object run() {
                return manager.getPassword(all[0]);
            }
        });
        attempt("account_data", new Attempt() {
            @Override
            public Object run() {
                return manager.getUserData(all[0], "secret");
            }
        });
        attempt("account_remove", new Attempt() {
            @Override
            public Object run() {
                return manager.removeAccountExplicitly(all[0]);
            }
        });
        manager.getAuthToken(all[0], "any", null, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                Bundle result = result("token_for", future);
                record("token", result == null ? null : result.getString(AccountManager.KEY_AUTHTOKEN));
                final PendingIntent screen = result == null ? null : (PendingIntent) result.getParcelable("resolution");
                record("resolution_creator", screen == null ? null : screen.getCreatorPackage() + " " + screen.isActivity() + " " + screen.isImmutable());
                attempt("resolution", new Attempt() {
                    @Override
                    public Object run() throws Exception {
                        startIntentSenderForResult(screen.getIntentSender(), 77, null, 0, 0, 0);
                        return "started";
                    }
                });
            }
        }, handler);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == 78) {
            record("account_chosen", result + " " + (data == null ? null : data.getStringExtra(AccountManager.KEY_ACCOUNT_NAME) + " "
                    + data.getStringExtra(AccountManager.KEY_ACCOUNT_TYPE)));
            hiddenAccount();
            return;
        }
        record("resolution_result", request + " " + result + " " + (data == null ? null : data.getStringExtra("consent")));
        final Uri address = data == null ? null : data.getData();
        attempt("address_result", new Attempt() {
            @Override
            public Object run() throws Exception {
                try (InputStream in = getContentResolver().openInputStream(address)) {
                    return new String(all(in), StandardCharsets.UTF_8);
                }
            }
        });
        // Android's account chooser, with the account marked; the driver confirms it.
        attempt("choose_account", new Attempt() {
            @Override
            public Object run() {
                Account[] all = AccountManager.get(ClientActivity.this).getAccountsByType(TYPE);
                startActivityForResult(AccountManager.newChooseAccountIntent(all[0], null, new String[] {TYPE}, null, null, null, null), 78);
                return "started";
            }
        });
    }

    /** "The account" with a feature: the only one that has it is not the app's to see until the user chooses it. */
    private void hiddenAccount() {
        final AccountManager manager = AccountManager.get(this);
        Bundle hidden = new Bundle();
        hidden.putBoolean("hidden", true);
        manager.addAccount(TYPE, null, null, hidden, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                result("account_hidden", future);
                record("accounts_hidden", manager.getAccountsByType(TYPE).length);
                byFeature("hidden", new Runnable() {
                    @Override
                    public void run() {
                        // Two accounts have this one: the user says which.
                        byFeature("fixture", new Runnable() {
                            @Override
                            public void run() {
                                // The service's process ends; the platform tells the app, and starts the service again.
                                send(END);
                            }
                        });
                    }
                });
            }
        }, handler);
    }

    private void byFeature(final String feature, final Runnable next) {
        final AccountManager manager = AccountManager.get(this);
        record("choose_" + feature, "asked");
        manager.getAuthTokenByFeatures(TYPE, "any", new String[] {feature}, this, null, null, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                Bundle result = result("chosen_" + feature, future);
                String token = result == null ? null : result.getString(AccountManager.KEY_AUTHTOKEN);
                record("chosen_" + feature + "_token", token != null && token.startsWith("native-token:" + result.getString(AccountManager.KEY_ACCOUNT_NAME) + ":"));
                record("chosen_" + feature + "_visible", manager.getAccountsByType(TYPE).length);
                next.run();
            }
        }, handler);
    }

    /** The sign-in screen fails, and the accounts' process with it: the app is told, and finds its account in the next one. */
    private void failingScreen() {
        final AccountManager manager = AccountManager.get(this);
        Bundle fails = new Bundle();
        fails.putBoolean("fails", true);
        manager.addAccount(TYPE, null, null, fails, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                result("account_screen_failed", future);
                record("accounts_after_failure", manager.getAccountsByType(TYPE).length);
                finishReport();
            }
        }, handler);
    }

    private void finishReport() {
        view.setText("done");
        write("done.txt", "done");
    }

    private void write(String name, String text) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
    }

    @Override
    protected void onDestroy() {
        try {
            unbindService(connection);
        } catch (RuntimeException e) {
            record("error", "unbind " + e);
        }
        super.onDestroy();
    }
}
