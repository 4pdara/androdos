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
        // Guest paths stay guest paths: java.io.File canonical names under
        // the /system mount, for an existing file and for a missing one,
        // whatever spelling (8.3 alias or long name) the runtime directory has.
        String canonical;
        try {
            canonical = "existing=" + new java.io.File("/system/etc/fonts.xml").getCanonicalPath()
                    + " missing=" + new java.io.File("/system/etc/androdos-missing/none.txt").getCanonicalPath();
        } catch (Throwable t) {
            canonical = "error=" + t.getClass().getName() + ": " + t.getMessage();
        }
        try (java.io.FileOutputStream out = openFileOutput("paths.txt", MODE_PRIVATE)) {
            out.write(canonical.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            // Recorded only when the app can write its own files.
        }
        // RenderNode recording (RecordingCanvas JNI) in a software window: rendernode.txt.
        String renderNode;
        try {
            renderNode = RenderNodeProbe.run();
        } catch (Throwable t) {
            renderNode = "error=" + t.getClass().getName() + ": " + t.getMessage();
        }
        try (java.io.FileOutputStream out = openFileOutput("rendernode.txt", MODE_PRIVATE)) {
            out.write(renderNode.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            // Recorded only when the app can write its own files.
        }
        // A4: an NDK library through System.loadLibrary (pthreads, mmap,
        // files in the app's files directory); its result in native.txt.
        Thread nativeCheck = new Thread(new Runnable() {
            @Override public void run() {
                String result;
                try {
                    System.loadLibrary("fixturenative");
                    result = nativeCheck(getFilesDir().getPath());
                } catch (Throwable t) {
                    result = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(result).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // The C math library (libm.so): exact result bits.
                String math;
                try {
                    System.loadLibrary("fixturemath");
                    math = nativeMath();
                } catch (Throwable t) {
                    math = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-math.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(math).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // zlib (libz.so): compression results, exact.
                String zlib;
                try {
                    System.loadLibrary("fixturezlib");
                    zlib = nativeZlib();
                } catch (Throwable t) {
                    zlib = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-zlib.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(zlib).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // C++ through libc++_shared.so (threads, exceptions, streams).
                String cpp;
                try {
                    System.loadLibrary("fixturecpp");
                    cpp = nativeCpp();
                } catch (Throwable t) {
                    cpp = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-cpp.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(cpp).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // A broad slice of the C library (stdio, strings, C.UTF-8,
                // malloc, pthreads, time, files, sorting, number parsing,
                // getrandom): each section's hash, which must equal Google's
                // libc.so's (with the original libc.so on Windows).
                String libc;
                try {
                    System.loadLibrary("fixturelibc");
                    libc = nativeLibc(getFilesDir().getPath());
                } catch (Throwable t) {
                    libc = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-libc.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(libc).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
            }
        }, "native-check");
        start(nativeCheck);
        // The native gaps (sockets, readiness, locks with SQLite, signals; native DNS and TCP;
        // ELF TLS) on a thread of their own, alongside the other native checks.
        Thread nativeGaps = new Thread(new Runnable() {
            @Override public void run() {
                // What real apps' native code needs from the kernel (NDK-HOST.md, "Native
                // gaps"): sockets, poll/epoll/eventfd, record locks with SQLite in WAL mode,
                // signal handlers; each section's hash must equal Google's libc.so's.
                String sys;
                try {
                    System.loadLibrary("fixturesys");
                    sys = nativeSys(getFilesDir().getPath());
                } catch (Throwable t) {
                    sys = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-sys.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(sys).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // The network from native code: getaddrinfo (netd's DNS proxy) and TCP to the
                // connectivity check host; without network access it must fail as Java's does.
                String net;
                try {
                    net = nativeNet();
                } catch (Throwable t) {
                    net = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-net.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(net).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                // ELF TLS (thread-local variables) in an app library, from four threads.
                String tls;
                try {
                    System.loadLibrary("fixturetls");
                    tls = nativeTls();
                } catch (Throwable t) {
                    tls = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                try (java.io.FileOutputStream out = openFileOutput("native-tls.txt", MODE_PRIVATE)) {
                    out.write(String.valueOf(tls).getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
            }
        }, "native-gaps");
        start(nativeGaps);
        // What the app can learn about the host (hostenv.txt): its Java and native
        // environment, system properties, working directory, uname, canonical
        // paths and names that would leave the guest file system (8.3 short names).
        Thread hostEnvironment = new Thread(new Runnable() {
            @Override public void run() {
                String result;
                try {
                    result = HostEnvProbe.run(ResourceActivity.this);
                } catch (Throwable t) {
                    result = "probe\t" + HostEnvProbe.value(HostEnvProbe.error(t)) + "\n";
                }
                HostEnvProbe.write(getFilesDir(), result);
            }
        }, "hostenv-check");
        start(hostEnvironment);
        // A6 M-c: app code hot enough for ART's JIT; its exact result (jit.txt).
        Thread jitProbe = new Thread(new Runnable() {
            @Override public void run() {
                JitProbe.write(getFilesDir(), JitProbe.run());
            }
        }, "jit-probe");
        start(jitProbe);
        // AndroidKeyStore through the original provider: keys made in the
        // first run must still work in the later ones (keystore.txt).
        Thread keystoreCheck = new Thread(new Runnable() {
            @Override public void run() {
                String result;
                try {
                    result = KeystoreProbe.run(getFilesDir());
                } catch (Throwable t) {
                    result = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                KeystoreProbe.write(getFilesDir(), result);
            }
        }, "keystore-check");
        start(keystoreCheck);
        // Audio through android.media.AudioTrack and AudioManager: a known
        // tone the host audio server must receive unchanged (audio.txt).
        final android.content.Context appContext = this;
        MediaProbe.ending = false;
        Thread audioCheck = new Thread(new Runnable() {
            @Override public void run() {
                String result;
                try {
                    result = AudioProbe.run(appContext);
                } catch (Throwable t) {
                    result = "error=" + t.getClass().getName() + ": " + t.getMessage();
                }
                if (MediaProbe.ending) return;
                AudioProbe.write(getFilesDir(), result);
                // Then compressed audio (media.txt): MediaExtractor and MediaCodec
                // over the original Codec2 decoders, and one decoded stream played
                // through AudioTrack after the tone and the clip (MEDIA-HOST.md).
                String media;
                try {
                    media = MediaProbe.run(appContext);
                } catch (Throwable t) {
                    media = "error=" + t.getClass().getName() + ": " + t.getMessage() + "\n";
                }
                if (MediaProbe.ending) return;
                MediaProbe.write(getFilesDir(), media);
                // Then video (video.txt, MEDIA-HOST.md milestone 3): the video
                // decoders, every clip decoded to byte buffers, MediaMuxer.
                String video;
                try {
                    video = VideoProbe.run(appContext);
                } catch (Throwable t) {
                    video = "error=" + t.getClass().getName() + ": " + t.getMessage() + "\n";
                }
                if (MediaProbe.ending) return;
                VideoProbe.write(getFilesDir(), video);
            }
        }, "audio-check");
        start(audioCheck);
        // A7: the network as an app sees it, written to a private file: DNS
        // through InetAddress, a TCP connection through java.net.Socket, then
        // HTTPS through HttpsURLConnection (TLS and certificate checks).
        // Without network access the engine grants (the AppContainer's
        // internetClient capability) Windows must refuse it.
        // Android's own connectivity check (what the platform's network
        // validation requests): HTTP and HTTPS answer 204 with no body.
        final String CHECK_HOST = "connectivitycheck.gstatic.com";
        Thread network = new Thread(new Runnable() {
            @Override public void run() {
                // What the system says of the network (connectivity.txt), before using it.
                String state = ConnectivityProbe.run(ResourceActivity.this, CHECK_HOST);
                try (java.io.FileOutputStream out = openFileOutput("connectivity.txt", MODE_PRIVATE)) {
                    out.write(state.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
                StringBuilder result = new StringBuilder();
                try {
                    java.net.InetAddress[] addresses = java.net.InetAddress.getAllByName(CHECK_HOST);
                    result.append("dns=").append(addresses.length);
                    progress(result.toString());
                    // A TCP connection through java.net.Socket (HTTP/1.1 by
                    // hand: cleartext HttpURLConnection is refused by the
                    // app's network security policy, as on Android 9+).
                    try (java.net.Socket socket = new java.net.Socket()) {
                        socket.connect(new java.net.InetSocketAddress(addresses[0], 80), 20000);
                        socket.setSoTimeout(20000);
                        socket.getOutputStream().write(("GET /generate_204 HTTP/1.1\r\nHost: " + CHECK_HOST + "\r\nConnection: close\r\n\r\n")
                                .getBytes(java.nio.charset.StandardCharsets.US_ASCII));
                        java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.InputStreamReader(
                                socket.getInputStream(), java.nio.charset.StandardCharsets.US_ASCII));
                        result.append(" tcp=").append(reader.readLine());
                    }
                    progress(result + " closed");
                    // HTTPS: TLS by Conscrypt (BoringSSL), the server checked
                    // against Android's CA certificates.
                    javax.net.ssl.HttpsURLConnection secure =
                            (javax.net.ssl.HttpsURLConnection) new java.net.URL("https://" + CHECK_HOST + "/generate_204").openConnection();
                    secure.setConnectTimeout(20000);
                    secure.setReadTimeout(20000);
                    progress(result + " https-connecting");
                    int secureCode = secure.getResponseCode();
                    progress(result + " https-response=" + secureCode);
                    java.io.ByteArrayOutputStream secureBody = new java.io.ByteArrayOutputStream();
                    try (java.io.InputStream in = secureCode < 400 ? secure.getInputStream() : secure.getErrorStream()) {
                        byte[] buffer = new byte[4096];
                        for (int n; (n = in.read(buffer)) > 0; ) secureBody.write(buffer, 0, n);
                    }
                    result.append(" https=").append(secureCode).append(" body=")
                            .append(secureBody.size() == 0 ? "empty" : "bytes" + secureBody.size())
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
            // Each step as it is reached (network-progress.txt), so a failure
            // that ends the process still shows how far the check got.
            private void progress(String step) {
                try (java.io.FileOutputStream out = openFileOutput("network-progress.txt", MODE_PRIVATE)) {
                    out.write(step.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
            }
        }, "network-check");
        start(network);
        // Services: bind (auto-create), get the value from the service's own
        // binder, start it, which calls stopSelf while still bound, then unbind:
        // the service must be destroyed and record the sequence (service.txt).
        final android.content.Intent serviceIntent = new android.content.Intent(this, FixtureService.class);
        bindService(serviceIntent, new android.content.ServiceConnection() {
            @Override public void onServiceConnected(android.content.ComponentName name, android.os.IBinder binder) {
                final android.content.ServiceConnection connection = this;
                if (((FixtureService.LocalBinder) binder).value() == 42) {
                    startService(serviceIntent);
                    new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(new Runnable() {
                        @Override public void run() {
                            unbindService(connection);
                        }
                    }, 500);
                }
            }
            @Override public void onServiceDisconnected(android.content.ComponentName name) {}
        }, android.content.Context.BIND_AUTO_CREATE);
        // Alarms, pending intents and broadcasts: an exact alarm in 1.5 s sends
        // a broadcast pending intent to a receiver registered at run time,
        // which records what it got in alarm.txt. The same pending intent
        // must be found again (FLAG_NO_CREATE) while it exists.
        final String action = getPackageName() + ".ALARM";
        final android.content.Intent alarmIntent = new android.content.Intent(action).setPackage(getPackageName());
        final android.app.PendingIntent pending = android.app.PendingIntent.getBroadcast(this, 7, alarmIntent,
                android.app.PendingIntent.FLAG_IMMUTABLE);
        alarmReceiver = new android.content.BroadcastReceiver() {
            @Override public void onReceive(android.content.Context context, android.content.Intent intent) {
                android.app.PendingIntent again = android.app.PendingIntent.getBroadcast(context, 7, alarmIntent,
                        android.app.PendingIntent.FLAG_IMMUTABLE | android.app.PendingIntent.FLAG_NO_CREATE);
                String text = "alarm=" + intent.getAction().endsWith(".ALARM")
                        + " main=" + (android.os.Looper.myLooper() == android.os.Looper.getMainLooper())
                        + " same=" + pending.equals(again)
                        + " creator=" + pending.getCreatorPackage().equals(getPackageName());
                try (java.io.FileOutputStream out = openFileOutput("alarm.txt", MODE_PRIVATE)) {
                    out.write(text.getBytes(java.nio.charset.StandardCharsets.UTF_8));
                } catch (java.io.IOException e) {
                    // Recorded only when the app can write its own files.
                }
            }
        };
        registerReceiver(alarmReceiver, new android.content.IntentFilter(action), android.content.Context.RECEIVER_NOT_EXPORTED);
        android.app.AlarmManager alarms = getSystemService(android.app.AlarmManager.class);
        alarms.setExact(android.app.AlarmManager.ELAPSED_REALTIME, android.os.SystemClock.elapsedRealtime() + 1500, pending);
    }

    private static native String nativeCheck(String directory);
    private android.content.BroadcastReceiver alarmReceiver;

    // The checks that run beside the activity.
    private final java.util.List<Thread> checks = new java.util.ArrayList<>();

    private void start(Thread check) {
        check.setDaemon(true);
        checks.add(check);
        check.start();
    }

    @Override protected void onDestroy() {
        // Runs that destroy the runtime after the activity: a daemon thread that
        // is in native code then, or wakes later, would use memory that is gone
        // (an app's own process ends without destroying it). The audio
        // and network checks are told to end; the others end soon by themselves.
        if (!isChangingConfigurations()) {
            MediaProbe.ending = true;
            for (Thread check : checks) {
                if (check.getName().equals("audio-check") || check.getName().equals("network-check")) {
                    check.interrupt();  // these two wait for seconds
                }
            }
            long end = android.os.SystemClock.uptimeMillis() + 8000;
            try {
                for (Thread check : checks) {
                    check.join(Math.max(1, end - android.os.SystemClock.uptimeMillis()));
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
        // The run-time receiver ends with the activity (no leaked receiver).
        if (alarmReceiver != null) {
            unregisterReceiver(alarmReceiver);
            alarmReceiver = null;
        }
        super.onDestroy();
    }

    private static native String nativeCpp();
    private static native String nativeMath();
    private static native String nativeZlib();
    private static native String nativeLibc(String directory);
    private static native String nativeSys(String directory);
    private static native String nativeNet();
    private static native String nativeTls();
}
