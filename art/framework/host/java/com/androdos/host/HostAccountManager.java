// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.accounts.Account;
import android.accounts.AccountManager;
import android.accounts.AuthenticatorDescription;
import android.accounts.IAccountManager;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;

import java.util.Collections;
import java.util.Map;

/**
 * Host side of {@code IAccountManager} ({@code account}), which
 * {@link AccountManager} needs (without it {@code AccountManager.get} has a
 * null service: Wikipedia stopped in its notification receiver, matrix run
 * 49233299806). AndroDos has no accounts and no authenticators yet (Google
 * accounts need Play services, M4), so the answers are AccountManagerService's
 * for such a device: no accounts of any type, no authenticator types, an
 * explicit add refused (no authenticator owns the type).
 */
final class HostAccountManager extends IAccountManager.Default {
    static final String DESCRIPTOR = "android.accounts.IAccountManager";
    static final String SERVICE = "account";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostAccountManager() {
        binder.attachInterface(this, DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public AuthenticatorDescription[] getAuthenticatorTypes(int userId) {
        return new AuthenticatorDescription[0];
    }

    @Override
    public Account[] getAccountsForPackage(String packageName, int uid, String opPackageName) {
        return new Account[0];
    }

    @Override
    public Account[] getAccountsByTypeForPackage(String type, String packageName, String opPackageName) {
        return new Account[0];
    }

    @Override
    public Account[] getAccountsAsUser(String accountType, int userId, String opPackageName) {
        HostLog.record("account.getAccountsAsUser " + accountType + " -> 0");
        return new Account[0];
    }

    @Override
    public Map getAccountsAndVisibilityForPackage(String packageName, String accountType) {
        return Collections.emptyMap();
    }

    @Override
    public Map getPackagesAndVisibilityForAccount(Account account) {
        return Collections.emptyMap();
    }

    @Override
    public boolean addAccountExplicitly(Account account, String password, Bundle extras, String opPackageName) {
        return false;
    }

    @Override
    public boolean addAccountExplicitlyWithVisibility(Account account, String password, Bundle extras, Map visibility, String opPackageName) {
        return false;
    }
}
