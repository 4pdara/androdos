// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.ConnectionInfo;
import android.os.IBinder;
import android.os.IClientCallback;
import android.os.IServiceCallback;
import android.os.IServiceManager;
import android.os.Service;
import android.os.ServiceDebugInfo;
import android.os.ServiceWithMetadata;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.TreeMap;

/**
 * In-process replacement for the device {@code servicemanager} (A1 step 2).
 *
 * <p>The original {@code android.os.ServiceManager} reaches this object through
 * {@code BinderInternal.getContextObject()} and
 * {@code ServiceManagerProxy.getNativeServiceManager()}, which the Windows
 * engine implements by returning {@link #contextObject()}. The original AIDL
 * {@code IServiceManager.Stub.asInterface} then finds this local object through
 * {@code queryLocalInterface}, so no Parcel is marshalled and no Binder driver is
 * used.
 *
 * <p>Only AndroDos host code registers services, through {@link #register}. An
 * application's {@code ServiceManager.addService} is refused, as on a device
 * where apps may not publish system services. Every call is recorded in
 * {@link #calls()} so the probe can reject unexpected traffic.
 */
public final class HostServiceManager extends IServiceManager.Stub {
    private static final HostServiceManager INSTANCE = new HostServiceManager();
    private final TreeMap<String, IBinder> services = new TreeMap<>();
    private final List<String> calls = new ArrayList<>();

    private HostServiceManager() {}

    /** The context object (handle 0 on a device). Called by the engine's JNI. */
    public static IBinder contextObject() {
        return INSTANCE;
    }

    /** Host-only registration. Replacing an existing name is refused. */
    public static void register(String name, IBinder binder) {
        if (name == null || name.isEmpty() || binder == null) {
            throw new IllegalArgumentException("AndroDos host service needs a name and a binder");
        }
        synchronized (INSTANCE) {
            if (INSTANCE.services.putIfAbsent(name, binder) != null) {
                throw new IllegalStateException("AndroDos host service already registered: " + name);
            }
        }
    }

    /** Snapshot of every call made through the IServiceManager interface. */
    public static List<String> calls() {
        synchronized (INSTANCE) {
            return Collections.unmodifiableList(new ArrayList<>(INSTANCE.calls));
        }
    }

    private IBinder lookup(String method, String name) {
        record(method + " " + name);
        if (HostBluetooth.SERVICE.equals(name)) {
            // Only a PC with Bluetooth has it; whether this is one is known when an app asks.
            return HostBluetooth.present() ? HostBluetooth.get().asBinder() : null;
        }
        synchronized (this) {
            return name == null ? null : services.get(name);
        }
    }

    private synchronized void record(String call) {
        calls.add(call);
    }

    private static Service wrap(IBinder binder) {
        ServiceWithMetadata metadata = new ServiceWithMetadata();
        metadata.service = binder;
        metadata.isLazyService = false;
        return Service.serviceWithMetadata(metadata);
    }

    @Override
    public IBinder getService(String name) {
        return lookup("getService", name);
    }

    @Override
    public Service getService2(String name) {
        return wrap(lookup("getService2", name));
    }

    @Override
    public IBinder checkService(String name) {
        return lookup("checkService", name);
    }

    @Override
    public Service checkService2(String name) {
        return wrap(lookup("checkService2", name));
    }

    @Override
    public void addService(String name, IBinder service, boolean allowIsolated, int dumpPriority) {
        record("addService " + name);
        throw new SecurityException("AndroDos: applications may not publish system services (" + name + ")");
    }

    @Override
    public synchronized String[] listServices(int dumpPriority) {
        calls.add("listServices");
        return services.keySet().toArray(new String[0]);
    }

    @Override
    public void registerForNotifications(String name, IServiceCallback callback) {
        record("registerForNotifications " + name);
        throw new UnsupportedOperationException("AndroDos host: service notifications are not available");
    }

    @Override
    public void unregisterForNotifications(String name, IServiceCallback callback) {
        record("unregisterForNotifications " + name);
        throw new UnsupportedOperationException("AndroDos host: service notifications are not available");
    }

    @Override
    public boolean isDeclared(String name) {
        record("isDeclared " + name);
        return false; // No VINTF-declared AIDL HALs exist in the host.
    }

    @Override
    public String[] getDeclaredInstances(String iface) {
        record("getDeclaredInstances " + iface);
        return new String[0];
    }

    @Override
    public String updatableViaApex(String name) {
        record("updatableViaApex " + name);
        return null;
    }

    @Override
    public String[] getUpdatableNames(String apexName) {
        record("getUpdatableNames " + apexName);
        return new String[0];
    }

    @Override
    public ConnectionInfo getConnectionInfo(String name) {
        record("getConnectionInfo " + name);
        return null;
    }

    @Override
    public void registerClientCallback(String name, IBinder service, IClientCallback callback) {
        record("registerClientCallback " + name);
        throw new UnsupportedOperationException("AndroDos host: lazy service callbacks are not available");
    }

    @Override
    public void tryUnregisterService(String name, IBinder service) {
        record("tryUnregisterService " + name);
        throw new SecurityException("AndroDos: applications may not unregister system services (" + name + ")");
    }

    @Override
    public ServiceDebugInfo[] getServiceDebugInfo() {
        record("getServiceDebugInfo");
        return new ServiceDebugInfo[0];
    }
}
