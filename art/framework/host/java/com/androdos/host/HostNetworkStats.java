// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.DataUsageRequest;
import android.net.INetworkStatsService;
import android.net.INetworkStatsSession;
import android.net.NetworkStats;
import android.net.NetworkStatsHistory;
import android.net.NetworkTemplate;
import android.net.connectivity.android.net.netstats.IUsageCallback;
import android.net.connectivity.android.net.netstats.StatsResult;
import android.net.connectivity.android.net.netstats.TrafficStatsRateLimitCacheConfig;
import android.net.netstats.provider.INetworkStatsProvider;
import android.net.netstats.provider.INetworkStatsProviderCallback;
import android.os.Binder;
import android.os.IBinder;

import java.util.concurrent.atomic.AtomicInteger;

/**
 * Host side of {@code INetworkStatsService} ({@code netstats}), which
 * {@link android.net.TrafficStats} and NetworkStatsManager need: without it
 * TrafficStats.getUidTxBytes throws IllegalStateException "TrafficStats not
 * initialized" (Gmail, 23 December 2026). Windows does not count one
 * process's network bytes for it, so the counters answer
 * {@link android.net.TrafficStats#UNSUPPORTED}, the documented value of a
 * device that does not keep them. The history an app may read (its own) is
 * empty; the device's needs PACKAGE_USAGE_STATS, as NetworkStatsService says.
 */
final class HostNetworkStats extends INetworkStatsService.Default {
    static final String DESCRIPTOR = "android.net.INetworkStatsService";
    static final String SERVICE = "netstats";
    private static final long BUCKET_MS = 2 * 60 * 60 * 1000L;  // NetworkStatsService's uid bucket
    private final Binder binder = new Binder(DESCRIPTOR);
    private final AtomicInteger requests = new AtomicInteger();
    private final int uid;

    HostNetworkStats(int uid) {
        this.uid = uid;
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static SecurityException denied(String permission) {
        return new SecurityException("NetworkStats: Neither user " + Binder.getCallingUid() + " nor current process has " + permission + ".");
    }

    private static StatsResult unsupported() {
        final long none = android.net.TrafficStats.UNSUPPORTED;
        return new StatsResult(none, none, none, none);
    }

    private static NetworkStats empty() {
        return new NetworkStats(android.os.SystemClock.elapsedRealtime(), 0);
    }

    @Override
    public StatsResult getUidStats(int uid) {
        return unsupported();
    }

    @Override
    public StatsResult getIfaceStats(String iface) {
        java.util.Objects.requireNonNull(iface);
        return unsupported();
    }

    @Override
    public StatsResult getTotalStats() {
        return unsupported();
    }

    @Override
    public TrafficStatsRateLimitCacheConfig getRateLimitCacheConfig() {
        return new TrafficStatsRateLimitCacheConfig.Builder().setIsCacheEnabled(false).setExpiryDurationMs(1000).setMaxEntries(400).build();
    }

    @Override
    public NetworkStats getDataLayerSnapshotForUid(int uid) {
        return empty();
    }

    @Override
    public NetworkStats getUidStatsForTransport(int transport) {
        return empty();
    }

    @Override
    public String[] getMobileIfaces() {
        return new String[0];
    }

    @Override
    public DataUsageRequest registerUsageCallback(String callingPackage, DataUsageRequest request, IUsageCallback callback) {
        java.util.Objects.requireNonNull(callingPackage);
        java.util.Objects.requireNonNull(request);
        java.util.Objects.requireNonNull(request.template);
        java.util.Objects.requireNonNull(callback);
        return new DataUsageRequest(requests.incrementAndGet(), request.template, request.thresholdInBytes);
    }

    @Override
    public INetworkStatsProviderCallback registerNetworkStatsProvider(String tag, INetworkStatsProvider provider) {
        throw denied("android.permission.NETWORK_STATS_PROVIDER");
    }

    @Override
    public void forceUpdate() {
        throw denied("android.permission.READ_NETWORK_USAGE_HISTORY");
    }

    @Override
    public INetworkStatsSession openSession() {
        return new Session();
    }

    @Override
    public INetworkStatsSession openSessionForUsageStats(int flags, String callingPackage) {
        java.util.Objects.requireNonNull(callingPackage);
        return new Session();
    }

    private final class Session extends INetworkStatsSession.Default {
        private final Binder token = new Binder("android.net.INetworkStatsSession");

        Session() {
            token.attachInterface(this, "android.net.INetworkStatsSession");
        }

        @Override
        public IBinder asBinder() {
            return token;
        }

        private NetworkStatsHistory history(int of) {
            if (of != uid) {
                throw denied("android.permission.PACKAGE_USAGE_STATS");
            }
            return new NetworkStatsHistory(BUCKET_MS);
        }

        @Override
        public NetworkStats getDeviceSummaryForNetwork(NetworkTemplate template, long start, long end) {
            throw denied("android.permission.PACKAGE_USAGE_STATS");
        }

        @Override
        public NetworkStats getSummaryForNetwork(NetworkTemplate template, long start, long end) {
            throw denied("android.permission.PACKAGE_USAGE_STATS");
        }

        @Override
        public NetworkStatsHistory getHistoryForNetwork(NetworkTemplate template, int fields) {
            throw denied("android.permission.PACKAGE_USAGE_STATS");
        }

        @Override
        public NetworkStatsHistory getHistoryIntervalForNetwork(NetworkTemplate template, int fields, long start, long end) {
            throw denied("android.permission.PACKAGE_USAGE_STATS");
        }

        @Override
        public NetworkStats getSummaryForAllUid(NetworkTemplate template, long start, long end, boolean includeTags) {
            return empty();
        }

        @Override
        public NetworkStats getTaggedSummaryForAllUid(NetworkTemplate template, long start, long end) {
            return empty();
        }

        @Override
        public NetworkStatsHistory getHistoryForUid(NetworkTemplate template, int of, int set, int tag, int fields) {
            return history(of);
        }

        @Override
        public NetworkStatsHistory getHistoryIntervalForUid(NetworkTemplate template, int of, int set, int tag, int fields, long start, long end) {
            return history(of);
        }

        @Override
        public int[] getRelevantUids() {
            return new int[] {uid};
        }
    }
}
