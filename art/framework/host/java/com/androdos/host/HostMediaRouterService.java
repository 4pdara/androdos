// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.ActivityThread;
import android.content.Context;
import android.content.res.Resources;
import android.media.AudioManager;
import android.media.IMediaRouter2;
import android.media.IMediaRouter2Manager;
import android.media.IMediaRouterClient;
import android.media.IMediaRouterService;
import android.media.MediaRoute2Info;
import android.media.MediaRouterClientState;
import android.media.RoutingSessionInfo;
import android.media.SuggestedDeviceInfo;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IMediaRouterService} ({@code media_router}), which
 * MediaRouter and MediaRouter2 need: an app that can play on a TV or a speaker
 * opens with them. There is one route, the PC's own sound, always selected;
 * no other device is ever found, so a request to play on one fails.
 */
final class HostMediaRouterService extends IMediaRouterService.Default {
    static final String DESCRIPTOR = "android.media.IMediaRouterService";
    static final String SERVICE = Context.MEDIA_ROUTER_SERVICE;
    /** SystemMediaRoute2Provider's names. */
    private static final String PROVIDER = "com.android.server.media/.SystemMediaRoute2Provider";
    private static final String SESSION = "SYSTEM_SESSION";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostMediaRouterService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static MediaRoute2Info speaker() {
        int volume = 0;
        int most = 0;
        Context context = ActivityThread.currentApplication();
        AudioManager audio = context == null ? null : (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
        if (audio != null) {
            volume = audio.getStreamVolume(AudioManager.STREAM_MUSIC);
            most = audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
        }
        return new MediaRoute2Info.Builder(MediaRoute2Info.ROUTE_ID_DEVICE,
                Resources.getSystem().getText(com.android.internal.R.string.default_audio_route_name))
                .setProviderId(PROVIDER)
                .setSystemRoute(true)
                .setType(MediaRoute2Info.TYPE_BUILTIN_SPEAKER)
                .addFeature(MediaRoute2Info.FEATURE_LIVE_AUDIO)
                .addFeature(MediaRoute2Info.FEATURE_LIVE_VIDEO)
                .addFeature(MediaRoute2Info.FEATURE_LOCAL_PLAYBACK)
                .setConnectionState(MediaRoute2Info.CONNECTION_STATE_CONNECTED)
                .setVolumeHandling(MediaRoute2Info.PLAYBACK_VOLUME_VARIABLE)
                .setVolumeMax(most)
                .setVolume(volume)
                .build();
    }

    private static List<MediaRoute2Info> routes() {
        List<MediaRoute2Info> routes = new ArrayList<>();
        routes.add(speaker());
        return routes;
    }

    private static RoutingSessionInfo session(String client) {
        MediaRoute2Info speaker = speaker();
        return new RoutingSessionInfo.Builder(SESSION, client)
                .setProviderId(PROVIDER)
                .setSystemSession(true)
                .addSelectedRoute(MediaRoute2Info.ROUTE_ID_DEVICE)  // the builder adds the provider's name
                .setVolumeHandling(speaker.getVolumeHandling())
                .setVolumeMax(speaker.getVolumeMax())
                .setVolume(speaker.getVolume())
                .build();
    }

    /** MediaRouter's other routes: none (its own default route is the PC's sound). */
    @Override
    public MediaRouterClientState getState(IMediaRouterClient client) {
        return new MediaRouterClientState();
    }

    @Override
    public List<MediaRoute2Info> getSystemRoutes(String callerPackageName, boolean isProxyRouter) {
        return routes();
    }

    @Override
    public RoutingSessionInfo getSystemSessionInfo() {
        return session("");
    }

    @Override
    public RoutingSessionInfo getSystemSessionInfoForPackage(String callerPackageName, String targetPackageName) {
        return session(targetPackageName == null ? "" : targetPackageName);
    }

    @Override
    public List<RoutingSessionInfo> getRemoteSessions(IMediaRouter2Manager manager) {
        return new ArrayList<>();
    }

    @Override
    public void registerRouter2(IMediaRouter2 router, String packageName) throws RemoteException {
        router.notifyRouterRegistered(routes(), session(""));
    }

    @Override
    public void requestCreateSessionWithRouter2(IMediaRouter2 router, int requestId, long managerRequestId,
            RoutingSessionInfo oldSession, MediaRoute2Info route, Bundle sessionHints) throws RemoteException {
        router.notifySessionCreated(requestId, null);  // no such device
    }

    @Override
    public Map<String, List<SuggestedDeviceInfo>> getDeviceSuggestionsWithRouter2(IMediaRouter2 router) {
        return new HashMap<>();
    }

    @Override
    public Map<String, List<SuggestedDeviceInfo>> getDeviceSuggestionsWithManager(IMediaRouter2Manager manager) {
        return new HashMap<>();
    }
}
