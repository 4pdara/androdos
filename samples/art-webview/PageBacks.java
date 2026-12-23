// SPDX-License-Identifier: Apache-2.0
package com.androdos.webviewfixture;

import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.ViewTreeObserver;
import android.webkit.JavascriptInterface;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.File;

/**
 * Back and Forward over a page (art/framework/WEBVIEW-HOST.md, "Back and
 * Forward"): a small browser with three pages behind each other. Back goes a
 * page back, as browsers do at the key; Forward is not known to it.
 * scripts/webview-windows-tests.py makes the swipes, clicks and keys. A last
 * page is loaded with JavaScript off when the file "scripts-off" appears.
 */
final class PageBacks {
    private static final String PAGE = "file:///android_asset/backs.html";

    private final WebViewActivity activity;
    private final WebView web;
    private final Handler main = new Handler(Looper.getMainLooper());
    private int backs, forwards, loads;

    PageBacks(final WebViewActivity activity) {
        this.activity = activity;
        web = new WebView(activity);
        web.getSettings().setJavaScriptEnabled(true);
        web.addJavascriptInterface(this, "PageBacks");
        web.setWebViewClient(new WebViewClient() {
            @Override public void onPageFinished(WebView view, String url) {
                activity.record("page", String.valueOf(url).replace(PAGE + "?", ""));
                if (++loads < 3) {
                    view.loadUrl(PAGE + "?" + (loads + 1));
                } else if (loads == 3) {
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            activity.record("ready", backs + " " + forwards);
                        }
                    }, 1500);
                }
            }
        });
        web.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            @Override public void onGlobalLayout() {
                int[] at = new int[2];
                web.getLocationInWindow(at);
                activity.record("web", at[0] + " " + at[1]);
            }
        });
        activity.setContentView(web);
        web.loadUrl(PAGE + "?1");
        awaitScriptsOff();
    }

    private void awaitScriptsOff() {
        main.postDelayed(new Runnable() {
            @Override public void run() {
                if (new File(activity.getFilesDir(), "scripts-off").exists()) {
                    web.getSettings().setJavaScriptEnabled(false);
                    web.loadUrl(PAGE + "?off");
                } else {
                    awaitScriptsOff();
                }
            }
        }, 300);
    }

    @JavascriptInterface
    public void log(String key, String value) {
        activity.record(key, value);
    }

    /** The activity's keys: whether this one was taken. */
    boolean key(KeyEvent event) {
        boolean up = event.getAction() == KeyEvent.ACTION_UP;
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (up) {
                activity.record("backs", String.valueOf(++backs));
                if (web.canGoBack()) {
                    web.goBack();
                }
            }
            return true;
        }
        if (event.getKeyCode() == KeyEvent.KEYCODE_FORWARD && up) {
            activity.record("forwards", String.valueOf(++forwards));
        }
        return false;
    }
}
