// SPDX-License-Identifier: Apache-2.0
package com.androdos.appsfixture;

import android.app.GameManager;
import android.app.StatusBarManager;
import android.app.slice.SliceManager;
import android.app.usage.StorageStats;
import android.app.usage.StorageStatsManager;
import android.app.usage.UsageStatsManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.CrossProfileApps;
import android.graphics.drawable.Icon;
import android.hardware.ConsumerIrManager;
import android.hardware.usb.UsbManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.TrafficStats;
import android.os.storage.StorageManager;
import android.service.quicksettings.TileService;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Small system services that big apps ask at their start (Gmail, YouTube): each answers, none throws. */
final class Services {
    private Services() {}

    static String run(Context context) throws Exception {
        StringBuilder wrong = new StringBuilder();
        // Counters of traffic: a device without them says UNSUPPORTED; an app adds its own tags either way.
        TrafficStats.setThreadStatsTag(0xF00D);
        try {
            long total = TrafficStats.getTotalRxBytes(), own = TrafficStats.getUidTxBytes(android.os.Process.myUid());
            if (total < TrafficStats.UNSUPPORTED || own < TrafficStats.UNSUPPORTED) {
                wrong.append("traffic ").append(total).append(' ').append(own).append("; ");
            }
        } finally {
            TrafficStats.clearThreadStatsTag();
        }
        UsageStatsManager usage = context.getSystemService(UsageStatsManager.class);
        if (usage.getAppStandbyBucket() != UsageStatsManager.STANDBY_BUCKET_ACTIVE || usage.isAppInactive(context.getPackageName())) {
            wrong.append("bucket ").append(usage.getAppStandbyBucket()).append("; ");
        }
        StorageStatsManager storage = context.getSystemService(StorageStatsManager.class);
        StorageStats used = storage.queryStatsForPackage(StorageManager.UUID_DEFAULT, context.getPackageName(), android.os.Process.myUserHandle());
        long all = storage.getTotalBytes(StorageManager.UUID_DEFAULT), free = storage.getFreeBytes(StorageManager.UUID_DEFAULT);
        if (used.getAppBytes() <= 0 || used.getDataBytes() <= 0 || free <= 0 || all < free) {
            wrong.append("storage ").append(used.getAppBytes()).append(' ').append(used.getDataBytes()).append(' ').append(free)
                    .append(" of ").append(all).append("; ");
        }
        int mode = context.getSystemService(GameManager.class).getGameMode();
        if (mode != GameManager.GAME_MODE_UNSUPPORTED) {
            wrong.append("game ").append(mode).append("; ");
        }
        if (!context.getSystemService(CrossProfileApps.class).getTargetUserProfiles().isEmpty()) {
            wrong.append("profiles; ");
        }
        if (!((UsbManager) context.getSystemService(Context.USB_SERVICE)).getDeviceList().isEmpty()) {
            wrong.append("usb; ");
        }
        if (context.getSystemService(android.hardware.SensorPrivacyManager.class) == null
                || context.getSystemService(android.os.DropBoxManager.class) == null
                || context.getSystemService(android.media.metrics.MediaMetricsManager.class).createPlaybackSession() == null
                || context.getSystemService(android.app.GrammaticalInflectionManager.class) == null) {
            wrong.append("missing; ");
        }
        wrong.append(withoutPanel(context));
        // The answers about the network agree with each other, connected or not.
        ConnectivityManager network = context.getSystemService(ConnectivityManager.class);
        Network active = network.getActiveNetwork();
        boolean on = active != null;
        if ((network.getNetworkCapabilities(active) != null) != on || (network.getLinkProperties(active) != null) != on
                || (network.getActiveNetworkInfo() != null) != on || network.getAllNetworks().length != (on ? 1 : 0)) {
            wrong.append("network; ");
        }
        // How apps count the processor's cores (Gmail's and Chromium's code).
        String cores = AppsActivity.read("/sys/devices/system/cpu/present").trim();
        int count = Runtime.getRuntime().availableProcessors();
        if (!cores.equals(count == 1 ? "0" : "0-" + (count - 1))) {
            wrong.append("cores ").append(cores).append(" of ").append(count).append("; ");
        }
        return wrong.length() == 0 ? null : wrong.toString();
    }

    /** A tile of the quick settings, as a player keeps one up to date (Metrolist); an infrared remote; slices. */
    private static String withoutPanel(Context context) throws Exception {
        StringBuilder wrong = new StringBuilder();
        ComponentName tile = new ComponentName(context, "com.androdos.appsfixture.NoTile");
        TileService.requestListeningState(context, tile);
        final int[] answer = {-1};
        final CountDownLatch told = new CountDownLatch(1);
        context.getSystemService(StatusBarManager.class).requestAddTileService(tile, "tile",
                Icon.createWithResource(context, android.R.drawable.ic_media_play), Runnable::run, result -> {
                    answer[0] = result;
                    told.countDown();
                });
        if (!told.await(5, TimeUnit.SECONDS) || answer[0] != StatusBarManager.TILE_ADD_REQUEST_ERROR_NO_STATUS_BAR_SERVICE) {
            wrong.append("tile ").append(answer[0]).append("; ");
        }
        try {
            TileService.requestListeningState(context, new ComponentName("com.example.other", "Tile"));
            wrong.append("another app's tile; ");
        } catch (SecurityException expected) {
            // as Android answers
        }
        if (context.getSystemService(ConsumerIrManager.class).hasIrEmitter()) {
            wrong.append("infrared; ");
        }
        if (!context.getSystemService(SliceManager.class).getPinnedSlices().isEmpty()) {
            wrong.append("slices; ");
        }
        return wrong.toString();
    }
}
