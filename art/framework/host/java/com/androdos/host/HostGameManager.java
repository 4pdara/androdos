// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.app.GameManager;
import android.app.GameModeInfo;
import android.app.IGameManagerService;
import android.content.pm.ApplicationInfo;
import android.os.Binder;
import android.os.IBinder;

/**
 * Host side of {@code IGameManagerService} ({@code game}), as
 * GameManagerService answers with no game mode chosen: a game runs in the
 * standard mode, any other app has none, nothing is scaled, and the modes'
 * settings need MANAGE_GAME_MODE.
 */
final class HostGameManager extends IGameManagerService.Default {
    static final String SERVICE = "game";
    private final Binder binder = new Binder(IGameManagerService.DESCRIPTOR);
    private final ApplicationInfo app;

    HostGameManager(ApplicationInfo app) {
        this.app = app;
        binder.attachInterface(this, IGameManagerService.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    private static SecurityException denied() {
        return new SecurityException("Neither user " + Binder.getCallingUid() + " nor current process has android.permission.MANAGE_GAME_MODE.");
    }

    @SuppressWarnings("deprecation")  // FLAG_IS_GAME: what apps older than categories declare
    private boolean game() {
        return app.category == ApplicationInfo.CATEGORY_GAME || (app.flags & ApplicationInfo.FLAG_IS_GAME) != 0;
    }

    @Override
    public int getGameMode(String packageName, int user) {
        return app.packageName.equals(packageName) && game() ? GameManager.GAME_MODE_STANDARD : GameManager.GAME_MODE_UNSUPPORTED;
    }

    @Override
    public void setGameMode(String packageName, int mode, int user) {
        throw denied();
    }

    @Override
    public int[] getAvailableGameModes(String packageName, int user) {
        throw denied();
    }

    @Override
    public GameModeInfo getGameModeInfo(String packageName, int user) {
        throw denied();
    }

    @Override
    public float getResolutionScalingFactor(String packageName, int mode, int user) {
        return -1f;  // GameManagerService.INVALID_SCALING_FACTOR
    }
}
