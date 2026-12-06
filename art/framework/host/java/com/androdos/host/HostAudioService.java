// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.media.IAudioService;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IAudioService} ({@code audio}). AndroDos has no audio
 * output yet: UI sound effects are off (the Settings default the original
 * AudioManager checks before playing one), navigation-repeat and home sound
 * effects are disabled, and a sound effect that is requested anyway is
 * recorded and not played. Other calls keep the AIDL default results.
 */
final class HostAudioService extends IAudioService.Default {
    static final String DESCRIPTOR = "android.media.IAudioService";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostAudioService() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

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
