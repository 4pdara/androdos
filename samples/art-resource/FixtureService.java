package com.androdos.resourcefixture;

// A started and bound service of the fixture: each lifecycle call is counted,
// and onDestroy records the whole sequence in service.txt.
public final class FixtureService extends android.app.Service {
    static int created, started, bound, unbound;
    static int lastStartId;
    static boolean stopSelfAccepted;

    public static final class LocalBinder extends android.os.Binder {
        public int value() {
            return 42;
        }
    }

    @Override public void onCreate() {
        super.onCreate();
        created++;
    }

    @Override public int onStartCommand(android.content.Intent intent, int flags, int startId) {
        started++;
        lastStartId = startId;
        // Still bound: the service stays until the last client unbinds.
        stopSelfAccepted = stopSelfResult(startId);
        return START_NOT_STICKY;
    }

    @Override public android.os.IBinder onBind(android.content.Intent intent) {
        bound++;
        return new LocalBinder();
    }

    @Override public boolean onUnbind(android.content.Intent intent) {
        unbound++;
        return false;
    }

    @Override public void onDestroy() {
        String text = "create=" + created + " start=" + started + " startId=" + lastStartId + " stopSelf=" + stopSelfAccepted
                + " bind=" + bound + " unbind=" + unbound + " destroy=1 main="
                + (android.os.Looper.myLooper() == android.os.Looper.getMainLooper());
        try (java.io.FileOutputStream out = openFileOutput("service.txt", MODE_PRIVATE)) {
            out.write(text.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        } catch (java.io.IOException e) {
            // Recorded only when the app can write its own files.
        }
        super.onDestroy();
    }
}
