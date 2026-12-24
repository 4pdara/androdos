// SPDX-License-Identifier: Apache-2.0
package com.androdos.locationfixture;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Color;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.wifi.ScanResult;
import android.net.wifi.WifiManager;
import android.net.wifi.WifiNetworkSpecifier;
import android.os.Bundle;
import android.os.PatternMatcher;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Set;
import java.util.TreeSet;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The Wi-Fi fixture (art/framework/WIFI-HOST.md): what an app that sets up a
 * smart device does. The networks are the engine's made-up ones
 * (ANDRODOS_WIFI_TEST=1, engine/src/wifi_text.cpp). Writes what it saw to
 * files/location.txt, one "name=value" a line, "end=1" last; before each
 * question to the user "asking=n", which scripts/location-windows-tests.py answers.
 */
public class WifiActivity extends Activity {
    private final StringBuilder report = new StringBuilder();
    private ConnectivityManager networks;
    private WifiManager wifi;
    private int questions;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x0d, 0x47, 0xa1));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Wi-Fi");
        setContentView(view);
        networks = getSystemService(ConnectivityManager.class);
        wifi = getApplicationContext().getSystemService(WifiManager.class);
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    Thread.sleep(1500);
                    look();
                    if (checkSelfPermission(android.Manifest.permission.ACCESS_FINE_LOCATION) == android.content.pm.PackageManager.PERMISSION_GRANTED) {
                        join();
                    }
                } catch (Exception e) {
                    say("error", e);
                }
                say("end", 1);
            }
        }, "wifi").start();
    }

    private synchronized void say(String key, Object value) {
        report.append(key).append('=').append(value).append('\n');
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "location.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private String name() throws InterruptedException {
        Thread.sleep(2500);  // the host asks Windows at most every two seconds
        return wifi.getConnectionInfo().getSSID();
    }

    private void look() throws InterruptedException {
        say("name", name());
        final CountDownLatch done = new CountDownLatch(1);
        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (intent.getBooleanExtra(WifiManager.EXTRA_RESULTS_UPDATED, false)) {
                    done.countDown();
                }
            }
        };
        registerReceiver(receiver, new IntentFilter(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION));
        boolean started = wifi.startScan();
        say("scan", started + " " + done.await(started ? 60 : 1, TimeUnit.SECONDS));
        unregisterReceiver(receiver);
        Set<String> found = new TreeSet<>();
        for (ScanResult one : wifi.getScanResults()) {
            found.add(one.SSID + "/" + one.frequency + "/" + one.level + "/" + (one.capabilities.contains("SAE") ? "wpa3" : one.capabilities.contains("PSK") ? "wpa2" : "open"));
        }
        say("results", found);
        say("settings", getPackageManager().resolveActivity(new Intent(Settings.ACTION_WIFI_SETTINGS), 0) != null);
    }

    /** One request for a network, until the system says something of it. */
    private final class Asked extends ConnectivityManager.NetworkCallback {
        final CountDownLatch told = new CountDownLatch(1);
        volatile String answer = "nothing";
        volatile Network network;

        Asked(WifiNetworkSpecifier wanted) {
            networks.requestNetwork(new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_WIFI)
                    .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET).setNetworkSpecifier(wanted).build(), this);
            say("asking", ++questions);
        }

        @Override public void onAvailable(Network now) {
            network = now;
            answer = "available";
            told.countDown();
        }

        @Override public void onUnavailable() {
            answer = "unavailable";
            told.countDown();
        }

        String answer() throws InterruptedException {
            told.await(120, TimeUnit.SECONDS);
            return answer;
        }
    }

    private void join() throws InterruptedException {
        WifiNetworkSpecifier lamp = new WifiNetworkSpecifier.Builder().setSsidPattern(new PatternMatcher("Lamp-", PatternMatcher.PATTERN_PREFIX)).build();
        say("no", new Asked(lamp).answer());
        Asked yes = new Asked(lamp);
        say("yes", yes.answer());
        say("bound", yes.network != null && networks.bindProcessToNetwork(yes.network) && networks.bindProcessToNetwork(null));
        say("on", name());
        networks.unregisterNetworkCallback(yes);
        say("back", name());
        Asked wrong = new Asked(new WifiNetworkSpecifier.Builder().setSsid("Plug \u05e9\u05e7\u05e2").setWpa2Passphrase("not the one").build());
        say("wrong", wrong.answer());
        say("after", name());
        Asked secret = new Asked(new WifiNetworkSpecifier.Builder().setSsid("Plug \u05e9\u05e7\u05e2").setWpa2Passphrase("androdos-test").build());
        say("secret", secret.answer() + " " + name());
        // Left on: the engine takes the PC back when the app ends.
    }
}
