// SPDX-License-Identifier: Apache-2.0
package com.androdos.microgfixture;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.view.Gravity;
import android.widget.TextView;

import com.google.android.gms.common.GoogleApiAvailabilityLight;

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
            done();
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
            done();
        } else {
            view.postDelayed(new Runnable() {
                @Override
                public void run() {
                    done();
                }
            }, 60000);
        }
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
        view.setText(report);
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "microg.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (Exception e) {
            view.setText(e.toString());
        }
    }
}
