// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.media.AudioAttributes;
import android.media.AudioManager;
import android.media.AudioRecordingConfiguration;
import android.media.AudioSystem;
import android.media.IAudioFocusDispatcher;
import android.media.IAudioService;
import android.media.IRecordingConfigDispatcher;
import android.media.PlayerBase;
import android.media.audiopolicy.IAudioPolicyCallback;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;
import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IAudioService} ({@code audio}), the part of the
 * platform's AudioService that one app's process reaches through the
 * original {@code AudioManager} and {@code PlayerBase}
 * (art/framework/MEDIA-HOST.md):
 * <ul>
 * <li>players: {@code trackPlayer} gives each AudioTrack its player id
 * (piid); start/pause/stop events and releases are recorded;</li>
 * <li>stream volumes: Android's ranges and default indexes per stream
 * (AudioService's MAX/MIN_STREAM_VOLUME, AudioSystem.DEFAULT_STREAM_VOLUME),
 * set, adjusted, muted. Windows' own volume governs what is heard; the host
 * mixer does not scale tracks by the stream index yet;</li>
 * <li>audio focus: a focus stack of this app's own requests, with loss and
 * gain dispatched to the original AudioManager focus dispatcher as
 * MediaFocusControl does; there is no other Android app to share it with;</li>
 * <li>ringer mode normal, audio mode normal, music activity from the host
 * audio server (AudioSystem.isStreamActive);</li>
 * <li>the microphone's mute, and the app's own recordings with their
 * callbacks ({@link HostMicrophone}).</li>
 * </ul>
 * UI sound effects stay off (the Settings default the original AudioManager
 * checks before playing one); a sound effect requested anyway is recorded and
 * not played. Other calls keep the AIDL default results.
 */
final class HostAudioService extends IAudioService.Default {
    static final String DESCRIPTOR = "android.media.IAudioService";
    // AudioService.MAX_STREAM_VOLUME / MIN_STREAM_VOLUME (Android 16).
    private static final int[] MAX_STREAM_VOLUME = {5, 7, 7, 15, 7, 7, 15, 7, 15, 15, 15, 15};
    private static final int[] MIN_STREAM_VOLUME = {1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0};
    private final Binder binder = new Binder(DESCRIPTOR);
    private final Object lock = new Object();
    private final int[] volume = new int[MAX_STREAM_VOLUME.length];
    private final boolean[] muted = new boolean[MAX_STREAM_VOLUME.length];
    private int nextPlayerId = 1;
    private int ringerMode = AudioManager.RINGER_MODE_NORMAL;

    /** One audio focus request (MediaFocusControl's FocusRequester). */
    private static final class Focus {
        final String clientId;
        final IAudioFocusDispatcher dispatcher;
        final int gain;
        int lossReceived;
        Focus(String clientId, IAudioFocusDispatcher dispatcher, int gain) {
            this.clientId = clientId;
            this.dispatcher = dispatcher;
            this.gain = gain;
        }
    }
    private final List<Focus> focusStack = new ArrayList<>();

    /** Removes a client's requests (under lock). No lambdas: host classes are checked one to one. */
    private void removeFocus(String clientId) {
        for (int i = focusStack.size() - 1; i >= 0; i--) {
            if (focusStack.get(i).clientId.equals(clientId)) {
                focusStack.remove(i);
            }
        }
    }

    HostAudioService() {
        binder.attachInterface(this, DESCRIPTOR);
        for (int stream = 0; stream < volume.length; stream++) {
            volume[stream] = Math.min(AudioSystem.DEFAULT_STREAM_VOLUME[stream], MAX_STREAM_VOLUME[stream]);
        }
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static boolean validStream(int stream) {
        return stream >= 0 && stream < MAX_STREAM_VOLUME.length;
    }

    private static void checkStream(int stream) {
        if (!validStream(stream)) {
            throw new IllegalArgumentException("Bad stream type " + stream);
        }
    }

    // ------------------------------------------------------------- players

    @Override
    public int trackPlayer(PlayerBase.PlayerIdCard pic) {
        synchronized (lock) {
            int piid = nextPlayerId++;
            HostLog.record("audio.trackPlayer piid=" + piid);
            return piid;
        }
    }

    @Override
    public void playerEvent(int piid, int event, int[] deviceIds) {
        HostLog.record("audio.playerEvent piid=" + piid + " event=" + event);
    }

    @Override
    public void releasePlayer(int piid) {
        HostLog.record("audio.releasePlayer piid=" + piid);
    }

    @Override
    public void playerAttributes(int piid, AudioAttributes attributes) {
        HostLog.record("audio.playerAttributes piid=" + piid);
    }

    @Override
    public void playerSessionId(int piid, int sessionId) {
        HostLog.record("audio.playerSessionId piid=" + piid);
    }

    @Override
    public boolean isMusicActive(boolean remotely) {
        return !remotely && AudioSystem.isStreamActive(AudioSystem.STREAM_MUSIC, 0);
    }

    @Override
    public boolean isAudioServerRunning() {
        return true;
    }

    // ------------------------------------------------------------- volume

    @Override
    public int getStreamVolume(int stream) {
        checkStream(stream);
        synchronized (lock) {
            return muted[stream] ? 0 : volume[stream];
        }
    }

    @Override
    public int getStreamMaxVolume(int stream) {
        checkStream(stream);
        return MAX_STREAM_VOLUME[stream];
    }

    @Override
    public int getStreamMinVolume(int stream) {
        checkStream(stream);
        return MIN_STREAM_VOLUME[stream];
    }

    @Override
    public int getLastAudibleStreamVolume(int stream) {
        checkStream(stream);
        synchronized (lock) {
            return volume[stream];
        }
    }

    @Override
    public void setStreamVolume(int stream, int index, int flags, String callingPackage) {
        setStreamVolumeWithAttribution(stream, index, flags, callingPackage, null);
    }

    @Override
    public void setStreamVolumeWithAttribution(int stream, int index, int flags, String callingPackage,
            String attributionTag) {
        checkStream(stream);
        synchronized (lock) {
            volume[stream] = Math.max(MIN_STREAM_VOLUME[stream], Math.min(MAX_STREAM_VOLUME[stream], index));
            muted[stream] = false;
        }
        HostLog.record("audio.setStreamVolume " + stream + "=" + index);
    }

    @Override
    public void adjustStreamVolume(int stream, int direction, int flags, String callingPackage) {
        adjustStreamVolumeWithAttribution(stream, direction, flags, callingPackage, null);
    }

    @Override
    public void adjustStreamVolumeWithAttribution(int stream, int direction, int flags, String callingPackage,
            String attributionTag) {
        checkStream(stream);
        synchronized (lock) {
            switch (direction) {
                case AudioManager.ADJUST_RAISE:
                    volume[stream] = Math.min(MAX_STREAM_VOLUME[stream], volume[stream] + 1);
                    muted[stream] = false;
                    break;
                case AudioManager.ADJUST_LOWER:
                    volume[stream] = Math.max(MIN_STREAM_VOLUME[stream], volume[stream] - 1);
                    break;
                case AudioManager.ADJUST_MUTE:
                    muted[stream] = true;
                    break;
                case AudioManager.ADJUST_UNMUTE:
                    muted[stream] = false;
                    break;
                case AudioManager.ADJUST_TOGGLE_MUTE:
                    muted[stream] = !muted[stream];
                    break;
                case AudioManager.ADJUST_SAME:
                    break;
                default:
                    throw new IllegalArgumentException("Bad direction " + direction);
            }
        }
        HostLog.record("audio.adjustStreamVolume " + stream + " " + direction);
    }

    @Override
    public boolean isStreamMute(int stream) {
        checkStream(stream);
        synchronized (lock) {
            return muted[stream];
        }
    }

    @Override
    public boolean isStreamAffectedByMute(int stream) {
        return validStream(stream);
    }

    @Override
    public boolean isMasterMute() {
        return false;
    }

    @Override
    public boolean isVolumeFixed() {
        return false;
    }

    @Override
    public int getUiSoundsStreamType() {
        return AudioSystem.STREAM_SYSTEM;
    }

    @Override
    public int getRingerModeExternal() {
        synchronized (lock) {
            return ringerMode;
        }
    }

    @Override
    public int getRingerModeInternal() {
        return getRingerModeExternal();
    }

    @Override
    public boolean isValidRingerMode(int mode) {
        return mode >= AudioManager.RINGER_MODE_SILENT && mode <= AudioManager.RINGER_MODE_NORMAL;
    }

    @Override
    public int getMode() {
        return AudioSystem.MODE_NORMAL;
    }

    // ------------------------------------------------------------- recording

    /** The app's callbacks (AudioManager registers one for all of its own). */
    private static final List<IRecordingConfigDispatcher> recordingCallbacks = new ArrayList<>();

    @Override
    public void setMicrophoneMute(boolean on, String callingPackage, int userId, String attributionTag) {
        AudioSystem.muteMicrophone(on);
        HostLog.record("audio.setMicrophoneMute " + on);
    }

    @Override
    public boolean isMicrophoneMuted() {
        return AudioSystem.isMicrophoneMuted();
    }

    @Override
    public List<AudioRecordingConfiguration> getActiveRecordingConfigurations() {
        return HostMicrophone.recordings();
    }

    @Override
    public void registerRecordingCallback(IRecordingConfigDispatcher callback) {
        synchronized (recordingCallbacks) {
            unregisterRecordingCallback(callback);
            if (callback != null) {
                recordingCallbacks.add(callback);
            }
        }
    }

    @Override
    public void unregisterRecordingCallback(IRecordingConfigDispatcher callback) {
        synchronized (recordingCallbacks) {
            for (int i = recordingCallbacks.size() - 1; i >= 0; i--) {
                if (callback != null && recordingCallbacks.get(i).asBinder() == callback.asBinder()) {
                    recordingCallbacks.remove(i);
                }
            }
        }
    }

    /** A recording of the app started or stopped. */
    static void recordingChanged(List<AudioRecordingConfiguration> now) {
        List<IRecordingConfigDispatcher> callbacks;
        synchronized (recordingCallbacks) {
            callbacks = new ArrayList<>(recordingCallbacks);
        }
        for (IRecordingConfigDispatcher callback : callbacks) {
            try {
                callback.dispatchRecordingConfigChange(now);
            } catch (RemoteException e) {
                // In process: not reached.
            }
        }
    }

    // ------------------------------------------------------------- focus

    private static int lossFor(int gain) {
        switch (gain) {
            case AudioManager.AUDIOFOCUS_GAIN:
                return AudioManager.AUDIOFOCUS_LOSS;
            case AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK:
                return AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK;
            default:
                return AudioManager.AUDIOFOCUS_LOSS_TRANSIENT;
        }
    }

    private static void dispatch(Focus focus, int change) {
        if (focus.dispatcher == null) {
            return;
        }
        try {
            focus.dispatcher.dispatchAudioFocusChange(change, focus.clientId);
        } catch (RemoteException e) {
            // In process: not reached.
        }
    }

    @Override
    public int requestAudioFocus(AudioAttributes attributes, int durationHint, IBinder callback,
            IAudioFocusDispatcher dispatcher, String clientId, String callingPackage, String attributionTag,
            int flags, IAudioPolicyCallback policyCallback, int sdk) {
        if (durationHint < AudioManager.AUDIOFOCUS_GAIN
                || durationHint > AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_EXCLUSIVE) {
            return AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        }
        Focus lost = null;
        synchronized (lock) {
            Focus top = focusStack.isEmpty() ? null : focusStack.get(focusStack.size() - 1);
            removeFocus(clientId);
            if (top != null && !top.clientId.equals(clientId)) {
                top.lossReceived = lossFor(durationHint);
                lost = top;
            }
            focusStack.add(new Focus(clientId, dispatcher, durationHint));
            // A permanent loss removes the loser from the stack, as MediaFocusControl does.
            if (lost != null && lost.lossReceived == AudioManager.AUDIOFOCUS_LOSS) {
                focusStack.remove(lost);
            }
        }
        HostLog.record("audio.requestAudioFocus gain=" + durationHint);
        if (lost != null) {
            dispatch(lost, lost.lossReceived);
        }
        return AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
    }

    @Override
    public int abandonAudioFocus(IAudioFocusDispatcher dispatcher, String clientId, AudioAttributes attributes,
            String callingPackage) {
        Focus regained = null;
        synchronized (lock) {
            boolean wasTop = !focusStack.isEmpty()
                    && focusStack.get(focusStack.size() - 1).clientId.equals(clientId);
            removeFocus(clientId);
            if (wasTop && !focusStack.isEmpty()) {
                regained = focusStack.get(focusStack.size() - 1);
                regained.lossReceived = 0;
            }
        }
        HostLog.record("audio.abandonAudioFocus");
        if (regained != null) {
            dispatch(regained, AudioManager.AUDIOFOCUS_GAIN);
        }
        return AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
    }

    @Override
    public void unregisterAudioFocusClient(String clientId) {
        synchronized (lock) {
            removeFocus(clientId);
        }
    }

    @Override
    public int getCurrentAudioFocus() {
        synchronized (lock) {
            return focusStack.isEmpty() ? AudioManager.AUDIOFOCUS_NONE
                    : focusStack.get(focusStack.size() - 1).gain;
        }
    }

    // ------------------------------------------------------------- sound effects

    @Override
    public boolean areNavigationRepeatSoundEffectsEnabled() {
        HostLog.record("audio.areNavigationRepeatSoundEffectsEnabled");
        return false;
    }

    @Override
    public boolean isHomeSoundEffectEnabled() {
        HostLog.record("audio.isHomeSoundEffectEnabled");
        return false;
    }

    @Override
    public void playSoundEffect(int effectType, int userId) {
        HostLog.record("audio.playSoundEffect " + effectType + " user=" + userId);
    }
}
