// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.net.connectivity.android.net.nsd.INsdManagerCallback;
import android.net.connectivity.android.net.nsd.INsdServiceConnector;
import android.net.connectivity.android.net.nsd.IOffloadEngine;
import android.net.nsd.AdvertisingRequest;
import android.net.nsd.DiscoveryRequest;
import android.net.nsd.INsdManager;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;

/**
 * Host side of {@code INsdManager} ({@code servicediscovery}): with it
 * {@code getSystemService(NSD_SERVICE)} is an NsdManager (Meshtastic builds one
 * at start, once its native library runs). Looking for services on the local
 * network (mDNS) is not provided: it answers as NsdService does on a network
 * where nothing answers. A discovery starts and finds nothing until it is
 * stopped; publishing or resolving a service fails (FAILURE_INTERNAL_ERROR).
 */
final class HostNsdManager extends INsdManager.Default {
    static final String DESCRIPTOR = "android.net.nsd.INsdManager";
    static final String SERVICE = "servicediscovery";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostNsdManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public INsdServiceConnector connect(INsdManagerCallback callback, boolean useJavaBackend) {
        return new Connector(callback);
    }

    /** One NsdManager's connection; its answers go to the manager's own handler. */
    private static final class Connector extends INsdServiceConnector.Stub {
        private final INsdManagerCallback callback;

        Connector(INsdManagerCallback callback) {
            this.callback = callback;
        }

        @Override
        public void startDaemon() {
        }

        @Override
        public void registerService(int key, AdvertisingRequest request) throws RemoteException {
            HostLog.record("nsd.registerService");
            callback.onRegisterServiceFailed(key, NsdManager.FAILURE_INTERNAL_ERROR);
        }

        @Override
        public void unregisterService(int key) throws RemoteException {
            callback.onUnregisterServiceFailed(key, NsdManager.FAILURE_OPERATION_NOT_RUNNING);
        }

        @Override
        public void discoverServices(int key, DiscoveryRequest request) throws RemoteException {
            HostLog.record("nsd.discoverServices");
            callback.onDiscoverServicesStarted(key, request);
        }

        @Override
        public void stopDiscovery(int key) throws RemoteException {
            callback.onStopDiscoverySucceeded(key);
        }

        @Override
        public void resolveService(int key, NsdServiceInfo service) throws RemoteException {
            callback.onResolveServiceFailed(key, NsdManager.FAILURE_INTERNAL_ERROR);
        }

        @Override
        public void stopResolution(int key) throws RemoteException {
            callback.onStopResolutionFailed(key, NsdManager.FAILURE_OPERATION_NOT_RUNNING);
        }

        @Override
        public void registerServiceInfoCallback(int key, NsdServiceInfo service) throws RemoteException {
            callback.onServiceInfoCallbackRegistrationFailed(key, NsdManager.FAILURE_INTERNAL_ERROR);
        }

        @Override
        public void unregisterServiceInfoCallback(int key) throws RemoteException {
            callback.onServiceInfoCallbackUnregistered(key);
        }

        @Override
        public void registerOffloadEngine(String interfaceName, IOffloadEngine engine, long capabilities, long types) {
        }

        @Override
        public void unregisterOffloadEngine(IOffloadEngine engine) {
        }
    }
}
