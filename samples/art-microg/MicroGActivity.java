// SPDX-License-Identifier: Apache-2.0
package com.androdos.microgfixture;

import android.accounts.AccountManager;
import android.accounts.AccountManagerCallback;
import android.accounts.AccountManagerFuture;
import android.accounts.AuthenticatorDescription;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.LinearLayout;
import android.widget.TextView;

import com.google.android.gms.common.GoogleApiAvailabilityLight;
import com.google.android.gms.maps.CameraUpdateFactory;
import com.google.android.gms.maps.GoogleMap;
import com.google.android.gms.maps.MapView;
import com.google.android.gms.maps.MapsInitializer;
import com.google.android.gms.maps.OnMapReadyCallback;
import com.google.android.gms.maps.model.LatLng;
import com.google.android.gms.maps.model.MarkerOptions;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

// The microG fixture (art/framework/MICROG-HOST.md). It writes
// files/microg.txt (ending with end=1):
//   available        Google's client library's answer (0: SUCCESS, 9: SERVICE_INVALID, no Play Store package)
//   gms, vending     each package's version and the certificate apps see (SHA-256)
//   ad_id_bound, ad_id   a real call to a microG service over Binder
//   attest.*         whether an attestation service could be bound: always false
// Installed as com.androdos.microgshared (the same classes), with microG in a
// process of its own, it goes on, one step after the other:
//   account_type     the package that signs in to Google accounts, or none
//   push             the answer to a registration for push, by broadcast (microG's device registration is off: an error)
//   settings         microG's settings screen, opened and closed again from outside
//   add_account      refused, as the user did not agree to Google accounts; they are told so in this window first
//   told_ms          how long that took
//   sign_in          microG's sign-in screen, opened directly, to look at Google's page; closed from outside, nobody signs in
//   map_library, map a map of Google's own client library: its code, with a native library, is microG's and runs in this process
public class MicroGActivity extends Activity {
    private static final String GMS = "com.google.android.gms";
    private static final String VENDING = "com.android.vending";
    private static final String AD_ID = "com.google.android.gms.ads.identifier.internal.IAdvertisingIdService";
    private final StringBuilder report = new StringBuilder();
    private TextView view;
    private boolean finished;

    private final ServiceConnection advertising = new ServiceConnection() {
        @Override
        public void onServiceConnected(ComponentName name, IBinder service) {
            Parcel data = Parcel.obtain();
            Parcel reply = Parcel.obtain();
            try {
                data.writeInterfaceToken(AD_ID);
                service.transact(IBinder.FIRST_CALL_TRANSACTION, data, reply, 0);
                reply.readException();
                line("ad_id_service", name.flattenToShortString());
                line("ad_id", String.valueOf(reply.readString()));
            } catch (Exception e) {
                line("ad_id_error", e.toString());
            } finally {
                data.recycle();
                reply.recycle();
            }
            next();
        }

        @Override
        public void onServiceDisconnected(ComponentName name) {}
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        view = new TextView(this);
        view.setGravity(Gravity.CENTER);
        view.setTextSize(16);
        setContentView(view);
        try {
            line("available", String.valueOf(GoogleApiAvailabilityLight.getInstance().isGooglePlayServicesAvailable(this)));
        } catch (Throwable e) {
            line("available_error", e.toString());
        }
        describe("gms", GMS);
        describe("vending", VENDING);
        attest("safetynet", "com.google.android.gms.safetynet.service.START", GMS);
        attest("droidguard", "com.google.android.gms.droidguard.service.START", GMS);
        attest("integrity", "com.google.android.play.core.integrityservice.BIND_INTEGRITY_SERVICE", VENDING);
        attest("express_integrity", "com.google.android.play.core.expressintegrityservice.BIND_EXPRESS_INTEGRITY_SERVICE", VENDING);
        boolean bound = false;
        try {
            bound = bindService(new Intent("com.google.android.gms.ads.identifier.service.START").setPackage(GMS), advertising, Context.BIND_AUTO_CREATE);
        } catch (Exception e) {
            line("ad_id_error", e.toString());
        }
        line("ad_id_bound", String.valueOf(bound));
        if (!bound) {
            next();
        } else {
            view.postDelayed(new Runnable() {
                @Override
                public void run() {
                    next();
                }
            }, 60000);
        }
    }

    // microG in a process of its own.

    private boolean went;
    private boolean answered;

    private void next() {
        if (went) {
            return;
        }
        went = true;
        if (!getPackageName().endsWith("shared")) {
            done();
            return;
        }
        String owner = "none";
        for (AuthenticatorDescription type : AccountManager.get(this).getAuthenticatorTypes()) {
            if ("com.google".equals(type.type)) {
                owner = type.packageName;
            }
        }
        line("account_type", owner);
        // As a push client registers: who it is, by a PendingIntent, and a project's number.
        registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                pushed(intent.getStringExtra("error"), intent.getStringExtra("registration_id"));
            }
        }, new IntentFilter("com.google.android.c2dm.intent.REGISTRATION") {{ addCategory(getPackageName()); }},
                "com.google.android.c2dm.permission.SEND", null, Context.RECEIVER_EXPORTED);
        try {
            Intent register = new Intent("com.google.android.c2dm.intent.REGISTER").setPackage(GMS);
            register.putExtra("app", PendingIntent.getBroadcast(this, 0, new Intent().setPackage(getPackageName()), PendingIntent.FLAG_IMMUTABLE));
            register.putExtra("sender", "0");
            line("push_service", String.valueOf(startService(register)));
        } catch (Exception e) {
            line("push_service", e.toString());
        }
        view.postDelayed(new Runnable() {
            @Override
            public void run() {
                pushed("no answer", null);
            }
        }, 60000);
    }

    private void pushed(String error, String registration) {
        if (answered) {
            return;
        }
        answered = true;
        line("push", registration != null ? "registered" : String.valueOf(error));
        save();
        try {
            startActivityForResult(new Intent().setClassName(GMS, "org.microg.gms.ui.MainSettingsActivity"), 1);
        } catch (Exception e) {
            line("settings", e.toString());
            signIn();
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == 2) {
            line("sign_in", String.valueOf(result));
            map();
            return;
        }
        line("settings", String.valueOf(result));
        signIn();
    }

    private void signIn() {
        line("asked", "1");
        save();
        final long asked = SystemClock.elapsedRealtime();
        AccountManager.get(this).addAccount("com.google", null, null, null, this, new AccountManagerCallback<Bundle>() {
            @Override
            public void run(AccountManagerFuture<Bundle> future) {
                try {
                    line("add_account", future.getResult().containsKey(AccountManager.KEY_ACCOUNT_NAME) ? "added" : "no account");
                } catch (Exception e) {
                    line("add_account", e.getClass().getName());
                }
                line("told_ms", String.valueOf(SystemClock.elapsedRealtime() - asked));
                save();
                try {
                    startActivityForResult(new Intent("com.google.android.gms.auth.login.LOGIN").setPackage(GMS), 2);
                } catch (Exception e) {
                    line("sign_in", e.toString());
                    map();
                }
            }
        }, null);
    }

    private MapView map;

    private void map() {
        save();
        try {
            line("map_library", String.valueOf(MapsInitializer.initialize(this)));
            map = new MapView(this);
            map.onCreate(null);
            LinearLayout both = new LinearLayout(this);
            both.setOrientation(LinearLayout.VERTICAL);
            setContentView(both);
            both.addView(map, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        } catch (Throwable e) {
            StringBuilder text = new StringBuilder();
            for (Throwable t = e; t != null; t = t.getCause()) {
                text.append(t).append(" / ");
            }
            line("map", text.toString());
            done();
            return;
        }
        map.onStart();
        map.onResume();
        final long asked = SystemClock.elapsedRealtime();
        map.getMapAsync(new OnMapReadyCallback() {
            @Override
            public void onMapReady(GoogleMap shown) {
                line("map", "ready");
                line("map_ms", String.valueOf(SystemClock.elapsedRealtime() - asked));
                shown.moveCamera(CameraUpdateFactory.newLatLngZoom(new LatLng(31.7767, 35.2345), 12));
                shown.addMarker(new MarkerOptions().position(new LatLng(31.7767, 35.2345)).title("AndroDos"));
                // Its picture is taken from outside when it has had time to draw.
                map.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        done();
                    }
                }, 20000);
            }
        });
        map.postDelayed(new Runnable() {
            @Override
            public void run() {
                if (report.indexOf("map=") < 0) {
                    line("map", "no answer");
                    done();
                }
            }
        }, 60000);
    }

    private void describe(String key, String name) {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(name, PackageManager.GET_SIGNATURES | PackageManager.GET_SIGNING_CERTIFICATES);
            line(key, String.valueOf(info.versionName));
            line(key + "_signature", hex(MessageDigest.getInstance("SHA-256").digest(info.signatures[0].toByteArray())));
            line(key + "_signing_info", hex(MessageDigest.getInstance("SHA-256").digest(info.signingInfo.getApkContentsSigners()[0].toByteArray())));
        } catch (PackageManager.NameNotFoundException e) {
            line(key, "none");
        } catch (Exception e) {
            line(key + "_error", e.toString());
        }
    }

    private void attest(String key, String action, String name) {
        ServiceConnection refused = new ServiceConnection() {
            @Override public void onServiceConnected(ComponentName component, IBinder service) {}
            @Override public void onServiceDisconnected(ComponentName component) {}
        };
        try {
            line("attest." + key, String.valueOf(bindService(new Intent(action).setPackage(name), refused, Context.BIND_AUTO_CREATE)));
        } catch (Exception e) {
            line("attest." + key, e.getClass().getName());
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder();
        for (byte b : bytes) {
            text.append(String.format("%02x", b & 0xff));
        }
        return text.toString();
    }

    private synchronized void line(String key, String value) {
        report.append(key).append('=').append(value.replace('\n', ' ')).append('\n');
    }

    private synchronized void done() {
        if (finished) {
            return;
        }
        finished = true;
        report.append("end=1\n");
        save();
    }

    private synchronized void save() {
        view.setText(report);
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "microg.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            view.setText(e.toString());
        }
    }
}
