package com.androdos.webviewfixture;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewTreeObserver;
import android.webkit.ConsoleMessage;
import android.webkit.CookieManager;
import android.webkit.JavascriptInterface;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Map;

/**
 * The WebView fixture of the Windows gate (art/framework/WEBVIEW-HOST.md):
 * an ordinary app's use of android.webkit.WebView through public APIs only.
 * Everything it observes is appended to files/webview.txt (key=value lines)
 * and read back from outside the engine by scripts/webview-windows-tests.py,
 * which clicks and types into the window as a user does.
 */
public final class WebViewActivity extends Activity {
    private static final String PAGE = "file:///android_asset/index.html";
    private final Handler main = new Handler(Looper.getMainLooper());
    private WebView web;
    private int run;
    private boolean phase2, finished, detachedDone, finishWaiting, dialogsDone;
    private WebView decoder;
    private final java.util.List<String> overridden = new java.util.ArrayList<>();
    private LinearLayout root;
    private PageBacks backs;

    synchronized void record(String key, String value) {
        try (FileOutputStream out = openFileOutput("webview.txt", MODE_APPEND)) {
            out.write((key + "=" + (value == null ? "null" : value.replace('\n', ' ')) + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private void writeFile(String name, String text) {
        try (FileOutputStream out = openFileOutput(name, MODE_PRIVATE)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        deleteFile("webview.txt");
        deleteFile("done.txt");
        deleteFile("geometry.txt");
        if (new java.io.File(getFilesDir(), "backs").exists()) {  // the runs for Back and Forward
            backs = new PageBacks(this);
            return;
        }
        run = getSharedPreferences("fixture", MODE_PRIVATE).getInt("runs", 0) + 1;
        getSharedPreferences("fixture", MODE_PRIVATE).edit().putInt("runs", run).commit();
        record("run", String.valueOf(run));
        LinearLayout layout = new LinearLayout(this);
        root = layout;
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setBackgroundColor(Color.WHITE);
        TextView header = new TextView(this);
        header.setText(R.string.header);
        header.setTextSize(20);
        header.setTextColor(Color.BLACK);
        header.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        header.setPadding(16, 0, 16, 0);
        layout.addView(header, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 60));
        web = new WebView(this);
        record("webview_created", web.getClass().getName());
        layout.addView(web, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(layout);
        web.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            @Override public void onGlobalLayout() {
                int[] at = new int[2];
                web.getLocationInWindow(at);
                writeFile("geometry.txt", at[0] + " " + at[1] + " " + web.getWidth() + " " + web.getHeight());
            }
        });
        // It slides in while the browser still starts: the page is where the view ends, not where it was (AntennaPod).
        web.setTranslationY(90);
        for (int step = 1; step <= 2; step++) {
            final int left = step == 1 ? 45 : 0;
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    web.setTranslationY(left);
                    if (left == 0) {
                        web.requestLayout();  // geometry.txt
                    }
                }
            }, 80 * step);
        }
        WebSettings settings = web.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        record("user_agent", settings.getUserAgentString());
        record("default_user_agent", WebSettings.getDefaultUserAgent(this));
        web.addJavascriptInterface(new Bridge(), "AndroDos");
        documentStartScripts();
        web.setWebViewClient(new Client());
        web.setWebChromeClient(new Chrome());
        CookieManager cookies = CookieManager.getInstance();
        if (run == 1) {
            cookies.setCookie("https://example.com/", "androdos_cm=persist-1; Max-Age=86400; Path=/; Secure", new ValueCallback<Boolean>() {
                @Override public void onReceiveValue(Boolean ok) {
                    record("cookie_set", String.valueOf(ok));
                }
            });
        } else {
            record("cookie_read", cookies.getCookie("https://example.com/"));
        }
        web.loadUrl(PAGE);
        // Phase 2 also starts if no text arrives (the gate then reports it).
        main.postDelayed(new Runnable() {
            @Override public void run() {
                startPhase2("timeout");
            }
        }, 120000);
    }

    /** The boundary androidx.webkit reaches a WebView through (WebViewCompat.addDocumentStartJavaScript). */
    interface Boundary {
        String[] getSupportedFeatures();
        java.lang.reflect.InvocationHandler createWebView(WebView view);
        java.lang.reflect.InvocationHandler addDocumentStartJavaScript(String script, String[] rules);
        void remove();
    }

    private static Boundary boundary(Object handler) {
        return (Boundary) java.lang.reflect.Proxy.newProxyInstance(Boundary.class.getClassLoader(),
                new Class<?>[] {Boundary.class}, (java.lang.reflect.InvocationHandler) handler);
    }

    /** Scripts before the page's own: allowed everywhere, for another origin only, and taken away again. */
    private void documentStartScripts() {
        try {
            Object factory = Class.forName("org.chromium.support_lib_glue.SupportLibReflectionUtil", true, WebView.getWebViewClassLoader())
                    .getMethod("createWebViewProviderFactory").invoke(null);
            // The names androidx.webkit 1.x looks for (WebViewFeatureInternal), the ":1" included.
            record("support_features", java.util.Arrays.toString(boundary(factory).getSupportedFeatures()));
            Boundary provider = boundary(boundary(factory).createWebView(web));
            provider.addDocumentStartJavaScript("window.startAll='ran-'+(document.getElementById('h')===null);", new String[] {"*"});
            provider.addDocumentStartJavaScript("window.startOther='ran';", new String[] {"https://example.com", "https://*.example.org:8443"});
            provider.addDocumentStartJavaScript("window.startOwn='ran';", new String[] {"file://"});
            boundary(provider.addDocumentStartJavaScript("window.startGone='ran';", new String[] {"*"})).remove();
        } catch (ReflectiveOperationException | RuntimeException e) {
            record("document_start_error", String.valueOf(e));
        }
    }

    /** Java -> JavaScript, then a navigation the page starts, then back. */
    void startPhase2(String trigger) {
        if (phase2 || web == null) {
            return;
        }
        phase2 = true;
        record("phase2", trigger);
        startDetached();
        web.evaluateJavascript("[window.startAll,window.startOther,window.startOwn,window.startGone].join('|')", new ValueCallback<String>() {
            @Override public void onReceiveValue(String value) {
                record("document_start", value);
            }
        });
        web.evaluateJavascript("(function(){return document.title+'|'+(6*7)+'|'+document.getElementById('h').textContent+'|'"
                + "+document.getElementById('t').value;})()", new ValueCallback<String>() {
            @Override public void onReceiveValue(String value) {
                record("evaluate", value);
                record("evaluate_main_thread", String.valueOf(Looper.myLooper() == Looper.getMainLooper()));
                // A navigation the page itself starts: shouldOverrideUrlLoading decides.
                web.evaluateJavascript("location.href='https://example.com/';'navigating'", null);
            }
        });
    }

    /** A WebView without a place on screen, as a decoder uses one; then it gets a place after all. */
    private void startDetached() {
        decoder = new WebView(this);
        decoder.getSettings().setJavaScriptEnabled(true);
        decoder.addJavascriptInterface(new Decoder(), "Decoder");
        decoder.loadUrl("file:///android_asset/decoder.html");
        main.postDelayed(new Runnable() {
            @Override public void run() {
                detachedDone = true;
                if (finishWaiting) {
                    finishRun();
                }
            }
        }, 60000);
    }

    final class Decoder {
        @JavascriptInterface public void ready(final int steps) {
            record("detached_ready", steps + " attached=" + decoder.isAttachedToWindow());
            main.post(new Runnable() {
                @Override public void run() {
                    decoder.evaluateJavascript("decode(6,7)", null);
                }
            });
        }

        @JavascriptInterface public void result(int value) {
            record("detached_result", String.valueOf(value));
            main.post(new Runnable() {
                @Override public void run() {
                    root.addView(decoder, new LinearLayout.LayoutParams(200, 100));
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            decoder.evaluateJavascript("(innerWidth>0)+' '+steps", new ValueCallback<String>() {
                                @Override public void onReceiveValue(String value) {
                                    record("detached_attached", value + " attached=" + decoder.isAttachedToWindow());
                                    // A page whose policy allows requests to its own address only.
                                    decoder.loadDataWithBaseURL("http://policy.localhost/", "<!doctype html><meta charset=utf-8>"
                                            + "<meta http-equiv=\"Content-Security-Policy\" content=\"connect-src 'self'\"><script>"
                                            + "var a=[];addEventListener('securitypolicyviolation',function(e){a.push(e.effectiveDirective)});"
                                            + "var t;try{t=Decoder.echo('\u05e9\u05dc\u05d5\u05dd')+Decoder.echo(' 2')}catch(e){t=e.name}"
                                            + "setTimeout(function(){Decoder.policy(t+' '+a.join())},500)</script>", "text/html", "utf-8", null);
                                }
                            });
                        }
                    }, 1000);
                }
            });
        }

        @JavascriptInterface public String echo(String value) {
            return value;
        }

        @JavascriptInterface public void policy(String value) {
            record("policy_page", value);
            main.post(new Runnable() {
                @Override public void run() {
                    // Two of the app's own loads at once, as a podcast's notes are shown: neither is a link the user followed.
                    decoder.setWebViewClient(new WebViewClient() {
                        @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                            overridden.add(String.valueOf(request.getUrl()));
                            return true;
                        }
                    });
                    for (String text : new String[] {"one", "two"}) {
                        decoder.loadDataWithBaseURL("https://127.0.0.1", "<!doctype html><title>" + text + "</title><script>"
                                + "setTimeout(function(){Decoder.notes(document.title)},1500)</script>", "text/html", "utf-8", "about:blank");
                    }
                }
            });
        }

        /** The second load's page is there; now it follows a link of its own. */
        @JavascriptInterface public void notes(final String title) {
            main.post(new Runnable() {
                @Override public void run() {
                    record("own_loads", title + " overridden=" + overridden);
                    overridden.clear();
                    decoder.evaluateJavascript("location.href='https://127.0.0.1/link'", null);
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            record("own_link", "overridden=" + overridden);
                            redirected();
                        }
                    }, 1500);
                }
            });
        }

        /** An address that sends the browser on to another one: the app is asked about that one only, and lets it go on. */
        private void redirected() {
            overridden.clear();
            final Runnable end = new Runnable() {
                private boolean done;

                @Override public void run() {
                    if (done) {
                        return;
                    }
                    done = true;
                    record("redirect", "url=" + decoder.getUrl() + " asked=" + overridden);
                    decoder.setWebViewClient(new WebViewClient());
                    detachedDone = true;
                    if (finishWaiting) {
                        finishRun();
                    }
                }
            };
            decoder.setWebViewClient(new WebViewClient() {
                @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                    overridden.add(request.getUrl() + " redirect=" + request.isRedirect());
                    return false;
                }

                @Override public void onPageFinished(WebView view, String url) {
                    main.post(end);
                }
            });
            decoder.loadUrl("https://www.iana.org/domains/example");
            main.postDelayed(end, 25000);
        }

        @JavascriptInterface public void closedPage(String value) {
            record("closed_page", value);
        }

        /** The answers the page got; then it is left, after a touch, as a page may ask then only. */
        @JavascriptInterface public void dialogs(String value) {
            record("js_answers", value);
            main.post(new Runnable() {
                @Override public void run() {
                    long now = SystemClock.uptimeMillis();
                    for (int action : new int[] {MotionEvent.ACTION_DOWN, MotionEvent.ACTION_UP}) {
                        MotionEvent event = MotionEvent.obtain(now, now, action, 50, 50, 0);
                        decoder.dispatchTouchEvent(event);
                        event.recycle();
                    }
                    main.postDelayed(new Runnable() {
                        @Override public void run() {
                            decoder.evaluateJavascript("location.href='about:blank'", null);
                        }
                    }, 1000);
                }
            });
        }
    }

    /** The page's alert, confirm and prompt, answered by the app; one is left to Android's own dialog. */
    final class Dialogs extends WebChromeClient {
        private void note(String key, String url, String message) {
            record(key, message + " url=" + url + " main=" + (Looper.myLooper() == Looper.getMainLooper()));
        }

        @Override public boolean onJsAlert(WebView view, String url, String message, JsResult result) {
            note("js_alert", url, message);
            result.confirm();
            return true;
        }

        @Override public boolean onJsConfirm(WebView view, String url, String message, final JsResult result) {
            if ("sure?".equals(message)) {
                main.postDelayed(new Runnable() {  // the page waits meanwhile
                    @Override public void run() {
                        result.confirm();
                    }
                }, 500);
                return true;
            }
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    record("js_default", "focus=" + web.hasWindowFocus());
                }
            }, 2000);
            return false;
        }

        @Override public boolean onJsPrompt(WebView view, String url, String message, String text, JsPromptResult result) {
            if ("name?".equals(message)) {
                result.confirm(text + "!");
            } else {
                result.cancel();
            }
            return true;
        }

        @Override public boolean onJsBeforeUnload(WebView view, String url, String message, JsResult result) {
            note("js_before_unload", url, "asked");
            result.confirm();
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    end("left=" + decoder.getUrl());
                }
            }, 2000);
            return true;
        }
    }

    /** The end of the dialogs' page, or of the wait for it. */
    private void end(String how) {
        if (!dialogsDone) {
            dialogsDone = true;
            record("js_end", how);
            root.removeView(decoder);
            decoder.destroy();
            // Another activity over the page, then back: the page is the same one, and still runs.
            web.evaluateJavascript("window.kept='kept';window.ticks=0;setInterval(function(){ticks++},100);kept", new ValueCallback<String>() {
                @Override public void onReceiveValue(String value) {
                    covering = true;
                    startActivity(new android.content.Intent(WebViewActivity.this, CoverActivity.class));
                }
            });
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    writeFile("done.txt", "done");
                }
            }, 20000);
        }
    }

    private boolean covering, stopped;

    @Override
    public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        return backs != null && backs.key(event) || super.dispatchKeyEvent(event);
    }

    @Override
    protected void onStop() {
        super.onStop();
        stopped = true;
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!covering || !stopped) {
            return;
        }
        covering = false;
        main.postDelayed(new Runnable() {
            @Override public void run() {
                web.evaluateJavascript("window.kept+' '+(ticks>20)+' '+document.visibilityState", new ValueCallback<String>() {
                    @Override public void onReceiveValue(String value) {
                        record("covered_page", value + " shown=" + web.isShown());
                        transparentPage();
                    }
                });
            }
        }, 2000);
    }

    /**
     * Another screen in the same window, with a page that has no background: what is seen behind it
     * is this screen's colour, not the screen before (AntennaPod's show notes).
     */
    private void transparentPage() {
        android.widget.FrameLayout screen = new android.widget.FrameLayout(this);
        screen.setBackgroundColor(Color.rgb(96, 64, 160));
        android.widget.FrameLayout half = new android.widget.FrameLayout(this);
        half.setBackgroundColor(Color.argb(0x80, 0, 255, 0));
        final View red = new View(this);
        red.setBackgroundColor(Color.rgb(200, 30, 30));
        final WebView page = new WebView(this);
        page.setBackgroundColor(Color.TRANSPARENT);
        page.setWebViewClient(new WebViewClient() {
            private boolean seen;

            @Override public void onPageFinished(WebView view, String url) {
                if (seen) {
                    return;
                }
                seen = true;
                page.scrollTo(0, 500);
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        page.evaluateJavascript("(function(){var y=Math.round(scrollY*devicePixelRatio);scrollTo(0,200/devicePixelRatio);return y})()", new ValueCallback<String>() {
                            @Override public void onReceiveValue(String value) {
                                record("app_scroll", value + " view=" + page.getScrollY() + " up=" + page.canScrollVertically(-1) + " down=" + page.canScrollVertically(1));
                            }
                        });
                    }
                }, 700);
                main.postDelayed(new Runnable() {
                    private int waited;

                    @Override public void run() {
                        if (waited == 0) {
                            int[] at = new int[2];
                            page.getLocationInWindow(at);
                            record("transparent", (at[0] + page.getWidth() / 2) + " " + (at[1] + page.getHeight() / 2));
                            record("page_scroll", page.getScrollY() + " red=" + red.getTranslationY());
                        }
                        if (++waited < 60 && !new java.io.File(getFilesDir(), "transparent-seen").exists()) {
                            main.postDelayed(this, 500);
                        } else {
                            writeFile("done.txt", "done");
                        }
                    }
                }, 2000);
            }
        });
        half.addView(page);
        page.getSettings().setJavaScriptEnabled(true);
        // Over the page: a dark layer that is no hole, a view of the app's, and one that draws by itself.
        View dark = new View(this);
        dark.setBackgroundColor(0x40000000);
        half.addView(dark);
        android.widget.FrameLayout.LayoutParams place = new android.widget.FrameLayout.LayoutParams(120, 60, Gravity.TOP | Gravity.LEFT);
        place.setMargins(20, 20, 0, 0);
        half.addView(red, place);
        half.addView(new OwnDrawing(this));
        page.setOnScrollChangeListener(new View.OnScrollChangeListener() {
            @Override public void onScrollChange(View view, int x, int y, int oldX, int oldY) {
                record("scrolled", String.valueOf(y));
                red.setTranslationY(y / 5);
            }
        });
        screen.addView(half);
        setContentView(screen);
        page.loadDataWithBaseURL("https://127.0.0.1", "<body><p>Show notes</p><div style='height:3000px'></div></body>", "text/html", "utf-8", "about:blank");
    }

    /** As Jetpack Compose's root view: as large as the page, see-through, and what it shows it draws by its own code. */
    private static final class OwnDrawing extends android.widget.FrameLayout {
        OwnDrawing(android.content.Context context) {
            super(context);
        }

        @Override protected void dispatchDraw(android.graphics.Canvas canvas) {
            super.dispatchDraw(canvas);
            android.graphics.Paint paint = new android.graphics.Paint();
            paint.setColor(Color.rgb(30, 60, 220));
            canvas.drawRect(20, 160, 140, 220, paint);
        }
    }

    private void finishRun() {
        if (finished) {
            return;
        }
        if (decoder != null && !detachedDone) {
            finishWaiting = true;
            return;
        }
        finished = true;
        if (decoder == null) {
            writeFile("done.txt", "done");
            return;
        }
        decoder.setWebChromeClient(new Dialogs());
        decoder.loadUrl("file:///android_asset/dialogs.html");
        main.postDelayed(new Runnable() {
            @Override public void run() {
                end("timeout");
            }
        }, 60000);
    }

    final class Bridge {
        private void note(String key, String value) {
            record(key, value);
            record(key + "_thread", Thread.currentThread().getName() + (Looper.myLooper() == Looper.getMainLooper() ? " main" : " background"));
        }

        @JavascriptInterface public int run() { return run; }
        @JavascriptInterface public void storage(String value) { note("storage", value); }
        @JavascriptInterface public void data(String value) { note("data", value); }
        @JavascriptInterface public void content(String value) { note("content", value); }
        @JavascriptInterface public void ads(String value) { note("ads", value); }
        @JavascriptInterface public void adsFrame(String value) { note("ads_frame", value); }
        @JavascriptInterface public void adsWorker(String value) { note("ads_worker", value); }
        @JavascriptInterface public void loaded(String userAgent, String href, String title) {
            note("loaded", href);
            record("page_user_agent", userAgent);
            record("page_title", title);
        }
        @JavascriptInterface public void clicked(String detail) { note("clicked", detail); }
        @JavascriptInterface public void typed(final String value) {
            note("typed", value);
            if ("שלום".equals(value)) {
                main.post(new Runnable() {
                    @Override public void run() {
                        startPhase2("typed");
                    }
                });
            }
        }
        // Not annotated: must not be callable from the page.
        public void hidden() { record("hidden_called", "true"); }
    }

    final class Client extends WebViewClient {
        @Override public void onPageStarted(WebView view, String url, Bitmap favicon) {
            record("page_started", url);
        }

        @Override public void onPageFinished(WebView view, String url) {
            record("page_finished", url);
            if (url != null && url.startsWith("https://example.com")) {
                record("network_finished", "title=" + view.getTitle() + " can_back=" + view.canGoBack());
                view.goBack();
                // If there is no entry to go back to, the run still ends.
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        if (!finished) {
                            record("back", "none");
                            finishRun();
                        }
                    }
                }, 30000);
            } else if (phase2 && PAGE.equals(url) && !finished) {
                final WebView page = view;
                final String at = url;
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        if (!finished) {
                            record("back", at + " can_forward=" + page.canGoForward() + " can_back=" + page.canGoBack());
                            finishRun();
                        }
                    }
                }, 1500);
            }
        }

        @Override public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
            String url = String.valueOf(request.getUrl());
            record("error", url + " main=" + request.isForMainFrame() + " code=" + error.getErrorCode() + " description=" + error.getDescription());
            if (url.startsWith("https://example.com")) {
                record("network", "error code=" + error.getErrorCode() + " description=" + error.getDescription());
            } else if (PAGE.equals(url) && !phase2) {
                // No WebView runtime: the app goes on and ends normally.
                record("unavailable", String.valueOf(error.getDescription()));
                main.postDelayed(new Runnable() {
                    @Override public void run() {
                        finishRun();
                    }
                }, 2000);
            }
        }

        @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            record("override", request.getUrl() + " main=" + request.isForMainFrame() + " main_thread="
                    + (Looper.myLooper() == Looper.getMainLooper()));
            return false;
        }

        @Override public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            String url = String.valueOf(request.getUrl());
            if ("file:///android_asset/data.json".equals(url)) {
                record("intercept_asset_thread", Thread.currentThread().getName());
                String json = "{\"from\":\"shouldInterceptRequest\",\"run\":" + run + ",\"text\":\"שלום\"}";
                return new WebResourceResponse("application/json", "utf-8", new ByteArrayInputStream(json.getBytes(StandardCharsets.UTF_8)));
            }
            if (url.startsWith("content://com.androdos.webviewfixture.data/")) {
                record("intercept_content", url);
                Bitmap pixel = Bitmap.createBitmap(3, 2, Bitmap.Config.ARGB_8888);
                pixel.eraseColor(Color.MAGENTA);
                ByteArrayOutputStream png = new ByteArrayOutputStream();
                pixel.compress(Bitmap.CompressFormat.PNG, 100, png);
                return new WebResourceResponse("image/png", null, new ByteArrayInputStream(png.toByteArray()));
            }
            if (url.startsWith("https://example.com") && request.isForMainFrame()) {
                Map<String, String> headers = request.getRequestHeaders();
                String requestedWith = null;
                for (Map.Entry<String, String> e : headers.entrySet()) {
                    if ("X-Requested-With".equalsIgnoreCase(e.getKey())) {
                        requestedWith = e.getValue();
                    }
                }
                record("x_requested_with", requestedWith);
            }
            return null;
        }
    }

    final class Chrome extends WebChromeClient {
        private boolean full;

        @Override public void onReceivedTitle(WebView view, String title) {
            record("title", title);
        }

        @Override public void onProgressChanged(WebView view, int progress) {
            if (progress == 100 && !full) {
                full = true;
                record("progress", "100");
            }
        }

        @Override public boolean onConsoleMessage(ConsoleMessage message) {
            record("console", message.message() + " level=" + message.messageLevel() + " line=" + message.lineNumber()
                    + " source=" + message.sourceId());
            return true;
        }
    }

    @Override
    protected void onDestroy() {
        if (web != null) {
            web.destroy();
            record("destroyed", "true");
            web = null;
        }
        super.onDestroy();
    }
}
