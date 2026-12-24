// SPDX-License-Identifier: Apache-2.0
package com.androdos.accountfixture;

import android.accounts.AbstractAccountAuthenticator;
import android.accounts.Account;
import android.accounts.AccountAuthenticatorResponse;
import android.accounts.AccountManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.IBinder;

/** The authenticator of the fixture's account type: a sign-in screen, and tokens made by the native library. */
public class AuthenticatorService extends Service {
    static final String HIDDEN = "hidden@example.invalid";
    private Authenticator authenticator;

    @Override
    public void onCreate() {
        authenticator = new Authenticator(this);
    }

    @Override
    public IBinder onBind(Intent intent) {
        return authenticator.getIBinder();
    }

    private static final class Authenticator extends AbstractAccountAuthenticator {
        private final Context context;

        Authenticator(Context context) {
            super(context);
            this.context = context;
        }

        @Override
        public Bundle addAccount(AccountAuthenticatorResponse response, String type, String tokenType, String[] features, Bundle options) {
            // The package the platform says asks (KEY_CALLER_UID), never what the options claim.
            String[] callers = context.getPackageManager().getPackagesForUid(options.getInt(AccountManager.KEY_CALLER_UID));
            Bundle result = new Bundle();
            if (options.getBoolean("foreign")) {
                // What the platform must refuse: a screen that is not the authenticator's.
                result.putParcelable(AccountManager.KEY_INTENT, new Intent().setClassName(callers[0], callers[0] + ".ClientActivity"));
                return result;
            }
            if (options.getBoolean("steps")) {
                // The second step of a sign-in in two (AbstractAccountAuthenticator keeps the first one's options). Adds nothing.
                result.putString(AccountManager.KEY_ACCOUNT_NAME, "steps:" + options.getString("first") + ":" + options.getString("second")
                        + ":" + (callers == null ? "none" : callers[0]));
                result.putString(AccountManager.KEY_ACCOUNT_TYPE, type);
                result.putString(AccountManager.KEY_AUTHTOKEN, "not for the app");
                return result;
            }
            if (options.getBoolean("hidden")) {
                // An account that nobody asked the user to show to an app yet.
                Account hidden = new Account(HIDDEN, type);
                result.putBoolean("added", AccountManager.get(context).addAccountExplicitly(hidden, "password", null));
                result.putString(AccountManager.KEY_ACCOUNT_NAME, hidden.name);
                result.putString(AccountManager.KEY_ACCOUNT_TYPE, hidden.type);
                return result;
            }
            result.putParcelable(AccountManager.KEY_INTENT, new Intent(context, SignInActivity.class)
                    .putExtra(AccountManager.KEY_ACCOUNT_AUTHENTICATOR_RESPONSE, response)
                    .putExtra("fails", options.getBoolean("fails"))
                    .putExtra("caller", callers == null ? "none" : callers[0]));
            return result;
        }

        @Override
        public Bundle getAuthToken(AccountAuthenticatorResponse response, Account account, String tokenType, Bundle options) {
            Bundle result = new Bundle();
            int uid = options.getInt(AccountManager.KEY_CALLER_UID);
            if ("consent".equals(tokenType) && !ConsentActivity.given) {
                result.putParcelable(AccountManager.KEY_INTENT, new Intent(context, SignInActivity.class).putExtra("consent", true));
                return result;
            }
            result.putString(AccountManager.KEY_ACCOUNT_NAME, account.name);
            result.putString(AccountManager.KEY_ACCOUNT_TYPE, account.type);
            result.putString(AccountManager.KEY_AUTHTOKEN, Tokens.make(account.name, uid) + ":boots=" + BootReceiver.count
                    + ":pid=" + android.os.Process.myPid());
            // A screen this app does not export, for the caller to open: as Google Play services' "resolutions".
            result.putParcelable("resolution", PendingIntent.getActivity(context, 7, new Intent(context, ConsentActivity.class),
                    PendingIntent.FLAG_IMMUTABLE));
            return result;
        }

        @Override
        public Bundle hasFeatures(AccountAuthenticatorResponse response, Account account, String[] features) {
            Bundle result = new Bundle();
            result.putBoolean(AccountManager.KEY_BOOLEAN_RESULT, features.length == 1
                    && ("fixture".equals(features[0]) || "hidden".equals(features[0]) && HIDDEN.equals(account.name)));
            return result;
        }

        @Override
        public Bundle editProperties(AccountAuthenticatorResponse response, String type) {
            throw new UnsupportedOperationException();
        }

        @Override
        public Bundle confirmCredentials(AccountAuthenticatorResponse response, Account account, Bundle options) {
            return null;
        }

        @Override
        public String getAuthTokenLabel(String tokenType) {
            return tokenType;
        }

        @Override
        public Bundle updateCredentials(AccountAuthenticatorResponse response, Account account, String tokenType, Bundle options) {
            throw new UnsupportedOperationException();
        }
    }
}
