// SPDX-License-Identifier: Apache-2.0
package com.androdos.locationfixture;

import android.app.Activity;
import android.content.DialogInterface;
import android.graphics.Color;
import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.BiometricManager.Authenticators;
import android.hardware.biometrics.BiometricPrompt;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.view.Gravity;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The Windows Hello fixture (art/framework/HELLO-HOST.md): what an app with a
 * lock does. The user is the engine's made-up one (ANDRODOS_HELLO_TEST,
 * engine/src/hello.cpp) or none. Writes what it saw to files/location.txt, one
 * "name=value" a line, "end=1" last (scripts/location-windows-tests.py).
 */
public class HelloActivity extends Activity {
    private final StringBuilder report = new StringBuilder();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setBackgroundColor(Color.rgb(0x0d, 0x47, 0xa1));
        view.setTextColor(Color.WHITE);
        view.setTextSize(20);
        view.setGravity(Gravity.CENTER);
        view.setText("Hello");
        setContentView(view);
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    Thread.sleep(1500);
                    ask();
                } catch (Exception e) {
                    say("error", e);
                }
                say("end", 1);
            }
        }, "hello").start();
    }

    private synchronized void say(String key, Object value) {
        report.append(key).append('=').append(value).append('\n');
        try (FileOutputStream out = new FileOutputStream(new File(getFilesDir(), "location.txt"))) {
            out.write(report.toString().getBytes(StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private void ask() throws Exception {
        BiometricManager manager = getSystemService(BiometricManager.class);
        say("weak", manager.canAuthenticate(Authenticators.BIOMETRIC_WEAK));
        say("strong", manager.canAuthenticate(Authenticators.BIOMETRIC_STRONG));
        say("credential", manager.canAuthenticate(Authenticators.DEVICE_CREDENTIAL));
        say("weak_or_credential", manager.canAuthenticate(Authenticators.BIOMETRIC_WEAK | Authenticators.DEVICE_CREDENTIAL));
        say("yes", answer(Authenticators.BIOMETRIC_WEAK, false));
        say("no", answer(Authenticators.BIOMETRIC_WEAK, false));
        say("left", answer(Authenticators.BIOMETRIC_WEAK, true));
        say("locked", answer(Authenticators.BIOMETRIC_WEAK | Authenticators.DEVICE_CREDENTIAL, false));
        say("strong_asked", answer(Authenticators.BIOMETRIC_STRONG, false));
    }

    /** What the app hears of one question; {@code leave}: it takes the question back itself. */
    private String answer(final int authenticators, boolean leave) throws InterruptedException {
        final CountDownLatch told = new CountDownLatch(1);
        final String[] answer = {"nothing"};
        final CancellationSignal cancel = new CancellationSignal();
        runOnUiThread(new Runnable() {
            @Override public void run() {
                BiometricPrompt.Builder prompt = new BiometricPrompt.Builder(HelloActivity.this).setTitle("Unlock \u05e0\u05e2\u05d9\u05dc\u05d4").setAllowedAuthenticators(authenticators);
                if ((authenticators & Authenticators.DEVICE_CREDENTIAL) == 0) {
                    prompt.setNegativeButton("Password", getMainExecutor(), new DialogInterface.OnClickListener() {
                        @Override public void onClick(DialogInterface dialog, int which) {
                            answer[0] = "password";
                            told.countDown();
                        }
                    });
                }
                prompt.build().authenticate(cancel, getMainExecutor(), new BiometricPrompt.AuthenticationCallback() {
                    @Override public void onAuthenticationSucceeded(BiometricPrompt.AuthenticationResult result) {
                        answer[0] = "in " + result.getAuthenticationType();
                        told.countDown();
                    }

                    @Override public void onAuthenticationError(int code, CharSequence text) {
                        answer[0] = "error " + code + (text == null || text.length() == 0 ? " without a text" : "");
                        told.countDown();
                    }
                });
            }
        });
        if (leave) {
            if (told.await(2, TimeUnit.SECONDS)) {
                return "too early: " + answer[0];
            }
            cancel.cancel();
        }
        told.await(60, TimeUnit.SECONDS);
        return answer[0];
    }
}
