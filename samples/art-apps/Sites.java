// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.webkit.ValueCallback;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.URL;
import java.util.Arrays;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * An app that turns to sites, some of which the engine was told to block (docs/SITES.md). scripts/sites-windows-tests.py writes
 * files/sites, a line for each question: java, native, http or page, and a name or an address. Each answer is one line.
 */
final class Sites {
    private Sites() {}

    static void start(final Activity activity, final File asked) {
        activity.setContentView(new android.widget.TextView(activity));
        new Thread("sites") {
            @Override
            public void run() {
                try (BufferedReader lines = new BufferedReader(new FileReader(asked))) {
                    for (String line; (line = lines.readLine()) != null; ) {
                        String[] words = line.trim().split(" ", 2);
                        if (words.length == 2) {
                            AppsActivity.record(activity, line.trim().replace('=', '~'), answer(activity, words[0], words[1]));
                        }
                    }
                } catch (Exception e) {
                    AppsActivity.record(activity, "sites_failed", String.valueOf(e));
                }
                AppsActivity.record(activity, "sites_end", "1");
            }
        }.start();
    }

    private static String answer(Activity activity, String how, String what) {
        try {
            switch (how) {
                case "java":
                    InetAddress[] found = InetAddress.getAllByName(what);
                    String[] all = new String[found.length];
                    for (int i = 0; i < all.length; i++) {
                        all[i] = found[i].getHostAddress();
                    }
                    Arrays.sort(all);
                    return "found " + String.join(",", all);
                case "native":
                    System.loadLibrary("ndk");
                    String wrong = Ndk.lookup(what);
                    return wrong == null ? "found" : wrong;
                case "http":
                    HttpURLConnection c = (HttpURLConnection) new URL(what).openConnection();
                    c.setConnectTimeout(30000);
                    c.setReadTimeout(30000);
                    try {
                        return "status " + c.getResponseCode();
                    } finally {
                        c.disconnect();
                    }
                case "page":
                    return page(activity, what, null);
                case "inside":  // a request of a page's own program, of example.com, for something its site lets every page read: a refusal has no such leave
                    return page(activity, "https://example.com/", "window.said='waits';fetch('" + what + "').then(function(r){said=r.ok?'came':'refused'},function(){said='refused'});");
                default:
                    return "no such question";
            }
        } catch (Throwable e) {
            return e.getClass().getSimpleName() + " " + e.getMessage();
        }
    }

    /** The title of what stands there four seconds after the last page finished; or what the page's program says then. */
    private static String page(final Activity activity, final String url, final String program) throws Exception {
        final CountDownLatch done = new CountDownLatch(1);
        final String[] result = new String[1];
        final Handler main = new Handler(Looper.getMainLooper());
        final WebView[] shown = new WebView[1];
        main.post(new Runnable() {
            @Override
            public void run() {
                final WebView view = shown[0] = new WebView(activity);
                view.getSettings().setJavaScriptEnabled(true);
                activity.setContentView(view);
                view.setWebViewClient(new WebViewClient() {
                    private final Runnable settled = new Runnable() {
                        @Override
                        public void run() {
                            if (program == null) {
                                result[0] = "title " + view.getTitle();
                                done.countDown();
                                return;
                            }
                            view.evaluateJavascript("said", new ValueCallback<String>() {
                                @Override
                                public void onReceiveValue(String value) {
                                    result[0] = value;
                                    done.countDown();
                                }
                            });
                        }
                    };

                    @Override
                    public void onPageFinished(WebView v, String finished) {
                        if (program != null) {
                            view.evaluateJavascript(program, null);
                        }
                        main.removeCallbacks(settled);
                        main.postDelayed(settled, 4000);
                    }
                });
                view.loadUrl(url);
            }
        });
        String said = done.await(90, TimeUnit.SECONDS) ? result[0] : "no answer";
        main.post(new Runnable() {
            @Override
            public void run() {
                if (program != null || !said(result[0])) {
                    shown[0].destroy();
                }
            }
        });
        return said;
    }

    /** The page of a refusal stays in the window, for the picture. */
    private static boolean said(String title) {
        return title != null && (title.contains("\u05d7\u05e1\u05d5\u05dd") || title.contains("\u05dc\u05d1\u05d3\u05d5\u05e7"));  // "blocked", "to check"
    }
}
