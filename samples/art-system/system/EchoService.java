// SPDX-License-Identifier: Apache-2.0
package com.androdos.systemfixture;

import android.app.Service;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;

// The system fixture's bound service (art/framework/SYSTEM-APPS.md): one
// Binder call, read with the original Parcel path (interface token, string
// in, two strings out). Its answer names what the service sees: the text it
// got, its package, the caller's UID, whether it runs as a system app, and
// the permissions its package holds, as PackageManager reports them.
public class EchoService extends Service {
    static final String DESCRIPTOR = "com.androdos.systemfixture.IEcho";
    static final int ECHO = IBinder.FIRST_CALL_TRANSACTION;
    static final String[] PERMISSIONS = {
        "android.permission.READ_PRIVILEGED_PHONE_STATE", "android.permission.INSTALL_PACKAGES",
        "android.permission.READ_CONTACTS", "android.permission.CAMERA", "android.permission.ACCESS_NETWORK_STATE"};

    private final Binder binder = new Binder() {
        @Override
        protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
            if (code != ECHO) {
                return super.onTransact(code, data, reply, flags);
            }
            data.enforceInterface(DESCRIPTOR);
            String text = data.readString();
            int caller = Binder.getCallingUid();
            reply.writeNoException();
            reply.writeString("echo " + text + " from system");
            reply.writeString("package=" + getPackageName() + " caller_uid=" + caller + " system="
                    + ((getApplicationInfo().flags & ApplicationInfo.FLAG_SYSTEM) != 0) + " permissions=" + permissions());
            return true;
        }
    };

    {
        binder.attachInterface(null, DESCRIPTOR);
    }

    String permissions() {
        StringBuilder text = new StringBuilder();
        PackageManager pm = getPackageManager();
        for (String permission : PERMISSIONS) {
            if (text.length() > 0) {
                text.append(',');
            }
            text.append(permission.substring(permission.lastIndexOf('.') + 1)).append(':')
                .append(pm.checkPermission(permission, getPackageName()) == PackageManager.PERMISSION_GRANTED ? "granted" : "denied");
        }
        return text.toString();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return binder;
    }
}
