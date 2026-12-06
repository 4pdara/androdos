package com.androdos.resourcefixture;

// Ordinary platform widgets and generated APK resource IDs. No host drawing or
// engine-specific Android API substitutes. UI execution still needs Windows proof.
public final class ResourceActivity extends android.app.Activity {
    private int clicks;
    public static int greetingResourceId() { return R.string.greeting; }
    @Override public void onCreate(android.os.Bundle state) {
        super.onCreate(state);
        // App state that must survive closing and restarting: the click count
        // in SharedPreferences, in a private file and in an SQLite database.
        final android.content.SharedPreferences prefs = getSharedPreferences("state", MODE_PRIVATE);
        clicks = prefs.getInt("clicks", 0);
        android.widget.LinearLayout root = new android.widget.LinearLayout(this);
        root.setOrientation(android.widget.LinearLayout.VERTICAL);
        final android.widget.TextView greeting = new android.widget.TextView(this);
        greeting.setId(R.id.greeting);
        if (clicks > 0) {
            greeting.setText(getString(R.string.counter, clicks));
        } else {
            greeting.setText(R.string.greeting);
        }
        android.widget.Button increment = new android.widget.Button(this);
        increment.setId(R.id.increment);
        increment.setText(R.string.increment);
        increment.setOnClickListener(new android.view.View.OnClickListener() {
            @Override public void onClick(android.view.View view) {
                ++clicks;
                greeting.setText(getString(R.string.counter, clicks));
                prefs.edit().putInt("clicks", clicks).commit();
                try (java.io.FileOutputStream out = openFileOutput("clicks.txt", MODE_PRIVATE)) {
                    out.write(("clicks=" + clicks).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    throw new RuntimeException(e);
                }
                // And a row per click in an SQLite database.
                try (android.database.sqlite.SQLiteDatabase db = openOrCreateDatabase("state.db", MODE_PRIVATE, null)) {
                    db.execSQL("CREATE TABLE IF NOT EXISTS clicks (id INTEGER PRIMARY KEY, clicks INTEGER NOT NULL, label TEXT)");
                    android.content.ContentValues row = new android.content.ContentValues();
                    row.put("clicks", clicks);
                    row.put("label", "\u05dc\u05d7\u05d9\u05e6\u05d4 " + clicks);
                    db.insertOrThrow("clicks", null, row);
                }
            }
        });
        // A text field for typed (Hebrew) text from the input method.
        android.widget.EditText entry = new android.widget.EditText(this);
        entry.setId(R.id.entry);
        entry.setSingleLine(true);
        root.addView(greeting);
        root.addView(increment);
        root.addView(entry);
        // Content taller than the window, so the mouse wheel scrolls it.
        android.view.View spacer = new android.view.View(this);
        root.addView(spacer, new android.widget.LinearLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.MATCH_PARENT, 2400));
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.setId(R.id.scroll);
        scroll.addView(root);
        setContentView(scroll);
        // A7: the network as an app sees it, written to a private file: DNS
        // through InetAddress, an HTTP GET through HttpURLConnection, then
        // HTTPS through HttpsURLConnection (TLS and certificate checks).
        // Without network access the engine grants (the AppContainer's
        // internetClient capability) Windows must refuse it.
        Thread network = new Thread(new Runnable() {
            @Override public void run() {
                StringBuilder result = new StringBuilder();
                try {
                    java.net.InetAddress[] addresses = java.net.InetAddress.getAllByName("example.com");
                    result.append("dns=").append(addresses.length);
                    java.net.HttpURLConnection connection =
                            (java.net.HttpURLConnection) new java.net.URL("http://example.com/").openConnection();
                    connection.setConnectTimeout(20000);
                    connection.setReadTimeout(20000);
                    int code = connection.getResponseCode();
                    java.io.ByteArrayOutputStream body = new java.io.ByteArrayOutputStream();
                    try (java.io.InputStream in = connection.getInputStream()) {
                        byte[] buffer = new byte[4096];
                        for (int n; (n = in.read(buffer)) > 0; ) body.write(buffer, 0, n);
                    }
                    String text = new String(body.toByteArray(), java.nio.charset.StandardCharsets.UTF_8);
                    result.append(" http=").append(code).append(" body=").append(text.contains("Example Domain") ? "example" : "other");
                    // HTTPS: TLS by Conscrypt (BoringSSL), the server checked
                    // against Android's CA certificates.
                    javax.net.ssl.HttpsURLConnection secure =
                            (javax.net.ssl.HttpsURLConnection) new java.net.URL("https://example.com/").openConnection();
                    secure.setConnectTimeout(20000);
                    secure.setReadTimeout(20000);
                    int secureCode = secure.getResponseCode();
                    java.io.ByteArrayOutputStream secureBody = new java.io.ByteArrayOutputStream();
                    try (java.io.InputStream in = secure.getInputStream()) {
                        byte[] buffer = new byte[4096];
                        for (int n; (n = in.read(buffer)) > 0; ) secureBody.write(buffer, 0, n);
                    }
                    String secureText = new String(secureBody.toByteArray(), java.nio.charset.StandardCharsets.UTF_8);
                    result.append(" https=").append(secureCode).append(" body=")
                            .append(secureText.contains("Example Domain") ? "example" : "other")
                            .append(" cipher=").append(secure.getCipherSuite());
                } catch (Throwable t) {
                    result.append(" error=").append(t.getClass().getName()).append(": ").append(t.getMessage());
                }
                try (java.io.FileOutputStream out = openFileOutput("network.txt", MODE_PRIVATE)) {
                    out.write(result.toString().trim().getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // The check is recorded only when the app can write its own files.
                }
            }
        }, "network-check");
        network.setDaemon(true);
        network.start();
    }
}
