// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.os.Binder;
import android.os.IBinder;
import android.os.RemoteException;
import android.telephony.ServiceState;
import android.telephony.SignalStrength;
import android.telephony.SubscriptionManager;
import android.telephony.TelephonyCallback;
import android.telephony.TelephonyManager;

import com.android.internal.telephony.ICarrierConfigChangeListener;
import com.android.internal.telephony.ICarrierPrivilegesCallback;
import com.android.internal.telephony.IOnSubscriptionsChangedListener;
import com.android.internal.telephony.IPhoneStateListener;
import com.android.internal.telephony.ITelephonyRegistry;

/**
 * Host side of {@code ITelephonyRegistry} ({@code telephony.registry}). Every
 * device publishes it, so TelephonyManager.listen and registerTelephonyCallback
 * use it without a null check (media players pause for a call this way). A new
 * listener is told once what a phone without a SIM card says: no call, out of
 * service, no signal, no mobile data. Nothing changes later, so no listener is
 * kept.
 */
final class HostTelephonyRegistry extends ITelephonyRegistry.Default {
    static final String DESCRIPTOR = "com.android.internal.telephony.ITelephonyRegistry";
    static final String SERVICE = "telephony.registry";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostTelephonyRegistry() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public void listenWithEventList(boolean renounceFineLocationAccess, boolean renounceCoarseLocationAccess, int subId,
            String pkg, String featureId, IPhoneStateListener callback, int[] events, boolean notifyNow) {
        if (callback == null || events == null || !notifyNow) {
            return;
        }
        HostLog.record("telephony.listen " + events.length + " events");
        try {
            for (int event : events) {
                tell(callback, event);
            }
        } catch (RemoteException e) {
            HostLog.record("telephony.listen " + e);
        }
    }

    private static void tell(IPhoneStateListener callback, int event) throws RemoteException {
        switch (event) {
            case TelephonyCallback.EVENT_SERVICE_STATE_CHANGED:
                ServiceState state = new ServiceState();
                state.setStateOutOfService();
                callback.onServiceStateChanged(state);
                break;
            case TelephonyCallback.EVENT_SIGNAL_STRENGTH_CHANGED:
                callback.onSignalStrengthChanged(99);  // GSM: not known
                break;
            case TelephonyCallback.EVENT_SIGNAL_STRENGTHS_CHANGED:
                callback.onSignalStrengthsChanged(new SignalStrength());
                break;
            case TelephonyCallback.EVENT_MESSAGE_WAITING_INDICATOR_CHANGED:
                callback.onMessageWaitingIndicatorChanged(false);
                break;
            case TelephonyCallback.EVENT_CALL_FORWARDING_INDICATOR_CHANGED:
                callback.onCallForwardingIndicatorChanged(false);
                break;
            case TelephonyCallback.EVENT_CALL_STATE_CHANGED:
                callback.onCallStateChanged(TelephonyManager.CALL_STATE_IDLE);
                break;
            case TelephonyCallback.EVENT_LEGACY_CALL_STATE_CHANGED:
                callback.onLegacyCallStateChanged(TelephonyManager.CALL_STATE_IDLE, "");
                break;
            case TelephonyCallback.EVENT_DATA_CONNECTION_STATE_CHANGED:
                callback.onDataConnectionStateChanged(TelephonyManager.DATA_DISCONNECTED, TelephonyManager.NETWORK_TYPE_UNKNOWN);
                break;
            case TelephonyCallback.EVENT_DATA_ACTIVITY_CHANGED:
                callback.onDataActivity(TelephonyManager.DATA_ACTIVITY_NONE);
                break;
            case TelephonyCallback.EVENT_USER_MOBILE_DATA_STATE_CHANGED:
                callback.onUserMobileDataStateChanged(false);
                break;
            case TelephonyCallback.EVENT_ACTIVE_DATA_SUBSCRIPTION_ID_CHANGED:
                callback.onActiveDataSubIdChanged(SubscriptionManager.INVALID_SUBSCRIPTION_ID);
                break;
            default:
                break;  // nothing is known of it, and nothing happens
        }
    }

    /** The registry tells a new listener once; the app then finds no subscription. */
    @Override
    public void addOnSubscriptionsChangedListener(String pkg, String featureId, IOnSubscriptionsChangedListener callback) {
        try {
            callback.onSubscriptionsChanged();
        } catch (RemoteException e) {
            HostLog.record("telephony.subscriptions " + e);
        }
    }

    @Override
    public void addOnOpportunisticSubscriptionsChangedListener(String pkg, String featureId, IOnSubscriptionsChangedListener callback) {
        addOnSubscriptionsChangedListener(pkg, featureId, callback);
    }

    // Privileges and configurations of a carrier: there is none.
    @Override
    public void addCarrierPrivilegesCallback(int phoneId, ICarrierPrivilegesCallback callback, String pkg, String featureId) {}

    @Override
    public void addCarrierConfigChangeListener(ICarrierConfigChangeListener listener, String pkg, String featureId) {}
}
