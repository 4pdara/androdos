// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.content.Context;
import android.net.IVpnManager;
import android.os.Binder;
import android.os.IBinder;

import java.util.ArrayList;
import java.util.List;

/**
 * Host side of {@code IVpnManager} ({@code vpn_management}). Without it
 * {@code getSystemService(VPN_MANAGEMENT_SERVICE)} throws. An app cannot carry
 * the PC's traffic: no app is ever prepared, {@code VpnService.prepare}
 * gives the system's question, which {@link HostPermissionRequest} answers as
 * a user who refused, and {@code establish} gives null, as for an app that is
 * not prepared.
 */
final class HostVpnManager extends IVpnManager.Default {
    static final String DESCRIPTOR = "android.net.IVpnManager";
    static final String SERVICE = Context.VPN_MANAGEMENT_SERVICE;
    private final Binder binder = new Binder(DESCRIPTOR);

    HostVpnManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public List<String> getAppExclusionList(int userId, String vpnPackage) {
        return new ArrayList<>();
    }

    @Override
    public List<String> getVpnLockdownAllowlist(int userId) {
        return new ArrayList<>();
    }

    @Override
    public String[] listFromVpnProfileStore(String prefix) {
        return new String[0];
    }
}
