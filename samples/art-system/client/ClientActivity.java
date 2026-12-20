// SPDX-License-Identifier: Apache-2.0
package com.androdos.systemclient;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.os.PowerManager;
import android.os.Process;
import android.util.StringBuilderPrinter;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

// The client of the system apps fixture (art/framework/SYSTEM-APPS.md): an
// ordinary app that
// - binds to the system fixture's exported service and makes one Binder call
//   (blue row: the service's answer),
// - queries the system fixture's content provider (green row: its answer),
// - asks PackageManager what the system fixture is and holds (red row: its
//   privileged permissions, one granted by the allowlist, one refused),
// - tries to bind to the system fixture's service that is not exported.
// After the first frame with both answers it writes system.txt (each answer,
// where each row is in the window, what PackageManager said) and done.txt.
public class ClientActivity extends Activity {
    static final String SYSTEM = "com.androdos.systemfixture";
    static final String DESCRIPTOR = "com.androdos.systemfixture.IEcho";
    static final int SERVICE_COLOR = 0xFF0000FF, PROVIDER_COLOR = 0xFF00A000, PERMISSION_COLOR = 0xFFFF0000;
    static final String[] PERMISSIONS = {
        "android.permission.READ_PRIVILEGED_PHONE_STATE", "android.permission.INSTALL_PACKAGES",
        "android.permission.READ_CONTACTS", "android.permission.CAMERA", "android.permission.ACCESS_NETWORK_STATE"};

    private final StringBuilder report = new StringBuilder();
    private boolean written, answered;
    private LinearLayout root;
    private TextView serviceView, providerView, permissionView;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            record("service_connected", name.flattenToShortString());
            String answer;
            Parcel data = Parcel.obtain(), reply = Parcel.obtain();
            try {
                record("service_descriptor", binder.getInterfaceDescriptor());
                record("service_alive", binder.pingBinder() + " " + binder.isBinderAlive());
                data.writeInterfaceToken(DESCRIPTOR);
                data.writeString("hello");
                boolean handled = binder.transact(IBinder.FIRST_CALL_TRANSACTION, data, reply, 0);
                reply.readException();
                answer = reply.readString();
                record("service_handled", handled);
                record("service_reply", answer);
                record("service_detail", reply.readString());
            } catch (Exception e) {
                answer = "error " + e;
                record("error", "service " + e);
            } finally {
                data.recycle();
                reply.recycle();
            }
            serviceView.setText(answer);
            answered = true;
            root.invalidate();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
            record("service_disconnected", name.flattenToShortString());
        }
    };

    private final ServiceConnection unused = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder binder) {
            record("error", "bound to the service that is not exported");
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {
        }
    };

    private void record(String key, Object value) {
        report.append(key).append('=').append(String.valueOf(value).replace('\n', ' ')).append('\n');
    }

    private TextView row(String text, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextColor(color);
        view.setTextSize(26);
        view.setTypeface(Typeface.DEFAULT_BOLD);
        view.setPadding(0, 8, 0, 8);
        root.addView(view, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        return view;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.WHITE);
        root.setPadding(24, 24, 24, 24);
        serviceView = row("service: waiting", SERVICE_COLOR);
        providerView = row(queryProvider(), PROVIDER_COLOR);
        permissionView = row(askPackageManager(), PERMISSION_COLOR);
        setContentView(root);
        record("client_uid", Process.myUid());
        // The exported service, by explicit component (another package's service).
        boolean bound = bindService(new Intent("com.androdos.systemfixture.action.ECHO").setComponent(
                new ComponentName(SYSTEM, SYSTEM + ".EchoService")), connection, Context.BIND_AUTO_CREATE);
        record("bind", bound);
        // The service that is not exported: ActiveServices refuses another package.
        try {
            record("private_bind", bindService(new Intent().setComponent(new ComponentName(SYSTEM, SYSTEM + ".PrivateService")),
                    unused, Context.BIND_AUTO_CREATE));
        } catch (SecurityException e) {
            record("private_bind", "SecurityException " + e.getMessage());
        }
        root.getViewTreeObserver().addOnDrawListener(new ViewTreeObserver.OnDrawListener() {
            @Override
            public void onDraw() {
                root.post(new Runnable() {
                    @Override
                    public void run() {
                        finishReport();
                    }
                });
            }
        });
    }

    private String queryProvider() {
        String answer = "provider: no answer";
        try (Cursor cursor = getContentResolver().query(Uri.parse("content://com.androdos.systemfixture.config/settings"),
                null, null, null, null)) {
            StringBuilder rows = new StringBuilder();
            while (cursor != null && cursor.moveToNext()) {
                String key = cursor.getString(0), value = cursor.getString(1);
                rows.append(key).append(':').append(value).append(';');
                if ("answer".equals(key)) {
                    answer = "provider: answer=" + value;
                }
            }
            record("provider_rows", rows);
        } catch (Exception e) {
            answer = "error " + e;
            record("error", "provider " + e);
        }
        try (Cursor cursor = getContentResolver().query(Uri.parse("content://com.androdos.systemfixture.config/settings"),
                null, null, new String[] {"answer"}, null)) {
            record("provider_selected", cursor == null ? -1 : cursor.getCount());
        } catch (Exception e) {
            record("error", "provider selection " + e);
        }
        record("provider_answer", answer);
        return answer;
    }

    private String askPackageManager() {
        PackageManager pm = getPackageManager();
        String granted = "?", refused = "?";
        try {
            ApplicationInfo system = pm.getApplicationInfo(SYSTEM, 0);
            StringBuilder dump = new StringBuilder();
            system.dump(new StringBuilderPrinter(dump), "");
            record("system_dump", dump);
            record("system_flag", (system.flags & ApplicationInfo.FLAG_SYSTEM) != 0);
            record("system_uid", system.uid);
            record("system_source_dir", system.sourceDir);
            record("system_data_dir", system.dataDir);
            record("system_version", pm.getPackageInfo(SYSTEM, 0).getLongVersionCode());
        } catch (Exception e) {
            record("error", "package manager " + e);
        }
        for (String permission : PERMISSIONS) {
            boolean held = pm.checkPermission(permission, SYSTEM) == PackageManager.PERMISSION_GRANTED;
            record("pm_" + permission.substring(permission.lastIndexOf('.') + 1), held ? "granted" : "denied");
            if (permission.endsWith("READ_PRIVILEGED_PHONE_STATE")) {
                granted = held ? "granted" : "denied";
            } else if (permission.endsWith("INSTALL_PACKAGES")) {
                refused = held ? "granted" : "refused";
            }
        }
        record("client_echo_permission", checkSelfPermission("com.androdos.systemfixture.permission.ECHO") == PackageManager.PERMISSION_GRANTED);
        record("client_read_contacts", checkSelfPermission("android.permission.READ_CONTACTS") == PackageManager.PERMISSION_GRANTED);
        record("feature", pm.hasSystemFeature("com.androdos.systemfixture.feature.SYSTEM_APPS"));
        record("feature_absent", pm.hasSystemFeature("com.androdos.systemfixture.feature.ABSENT"));
        PowerManager power = getSystemService(PowerManager.class);
        try {
            record("power_save_allowlisted", power != null && power.isIgnoringBatteryOptimizations(SYSTEM));
        } catch (Exception e) {
            record("error", "power " + e);
        }
        String text = "privileged: " + granted + " " + refused;
        record("permission_row", text);
        return text;
    }

    private static String where(View view) {
        int[] at = new int[2];
        view.getLocationInWindow(at);
        return at[0] + "," + at[1] + "," + view.getWidth() + "," + view.getHeight();
    }

    private void finishReport() {
        if (written || !answered || serviceView.getWidth() == 0) {
            return;
        }
        written = true;
        record("service_rect", where(serviceView));
        record("provider_rect", where(providerView));
        record("permission_rect", where(permissionView));
        record("service_shown", serviceView.isShown() + " " + serviceView.getText());
        record("provider_shown", providerView.isShown() + " " + providerView.getText());
        record("permission_shown", permissionView.isShown() + " " + permissionView.getText());
        write("system.txt", report.toString());
        write("done.txt", "done");
    }

    @Override
    protected void onDestroy() {
        unbindService(connection);
        super.onDestroy();
    }

    private void write(String name, String text) {
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
    }
}
