// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.accounts.Account;
import android.accounts.AccountManager;
import android.accounts.AuthenticatorDescription;
import android.accounts.IAccountManager;
import android.accounts.IAccountManagerResponse;
import android.content.Intent;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.RemoteException;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Host side of {@code IAccountManager} ({@code account}), which
 * {@link AccountManager} needs (without it {@code AccountManager.get} has a
 * null service: Wikipedia stopped in its notification receiver, matrix run
 * 49233299806). Without a system app that authenticates accounts the
 * answers are AccountManagerService's for such a device: no accounts of any
 * type, no authenticator types, an explicit add refused, a request to an
 * authenticator answered with "bind failure".
 *
 * <p>With system apps that have processes of their own
 * (art/framework/SYSTEM-APPS.md "Accounts") the accounts of a type live in the
 * process of the package that authenticates it ({@link HostAccounts}): this
 * service sends each call there, and puts together what several answer. Who
 * asks is for that process to know, from the engine.
 */
final class HostAccountManager extends IAccountManager.Default {
    static final String DESCRIPTOR = "android.accounts.IAccountManager";
    static final String SERVICE = "account";
    private final Binder binder = new Binder(DESCRIPTOR);

    HostAccountManager() {
        binder.attachInterface((IAccountManager) Proxy.newProxyInstance(HostAccountManager.class.getClassLoader(),
                new Class<?>[] {IAccountManager.class}, new InvocationHandler() {
                    @Override public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
                        if ("asBinder".equals(method.getName())) {
                            return binder;
                        }
                        // A question of this process's, whoever it is answering now.
                        long identity = Binder.clearCallingIdentity();
                        try {
                            return route(method, args);
                        } catch (InvocationTargetException e) {
                            throw e.getCause();
                        } finally {
                            Binder.restoreCallingIdentity(identity);
                        }
                    }
                }), DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    /** The account service of a type's process: this one's own accounts, or another's. */
    private static IAccountManager owner(HostAccounts.Type type) {
        return !type.owner.remote() ? HostAccounts.own() : IAccountManager.Stub.asInterface(HostPeer.accounts(type.owner));
    }

    /** One of each process that authenticates (or, of one type, its). */
    private static List<IAccountManager> owners(String type) {
        Map<Integer, IAccountManager> found = new LinkedHashMap<>();
        for (HostAccounts.Type t : HostAccounts.types().values()) {
            if ((type == null || type.equals(t.description.type)) && !found.containsKey(t.owner.user)) {
                IAccountManager owner = owner(t);
                if (owner != null) {
                    found.put(t.owner.user, owner);
                }
            }
        }
        return new ArrayList<>(found.values());
    }

    /** Which argument is the account type, of the methods that take no Account. */
    private static int typeArgument(String method) {
        switch (method) {
            case "getAccountsByTypeForPackage":
            case "getAccountsAsUser":
            case "invalidateAuthToken":
                return 0;
            case "getAccountByTypeAndFeatures":
            case "getAccountsByFeatures":
            case "addAccount":
            case "addAccountAsUser":
            case "editProperties":
            case "getAuthTokenLabel":
            case "startAddAccountSession":
            case "getAccountsAndVisibilityForPackage":
                return 1;
            default:
                return -1;
        }
    }

    private Object route(Method method, Object[] args) throws Throwable {
        String name = method.getName();
        String type = null;
        for (Object arg : args == null ? new Object[0] : args) {
            if (arg instanceof Account) {
                type = ((Account) arg).type;
                break;
            }
        }
        int at = typeArgument(name);
        if (type == null && at >= 0) {
            type = (String) args[at];
        }
        if ("getAuthenticatorTypes".equals(name)) {
            return descriptions();
        }
        if ("finishSessionAsUser".equals(name)) {
            Bundle step = (Bundle) args[1];
            if (step == null || step.size() == 0) {
                throw new IllegalArgumentException("sessionBundle is empty");
            }
            type = HostAccounts.stepType(step);
            if (type == null) {
                ((IAccountManagerResponse) args[0]).onError(AccountManager.ERROR_CODE_BAD_REQUEST, "failed to decrypt session bundle");
                return null;
            }
        }
        List<IAccountManager> owners = owners(type);
        if (method.getReturnType() == Account[].class) {
            List<Account> all = new ArrayList<>();
            for (IAccountManager owner : owners) {
                all.addAll(Arrays.asList((Account[]) method.invoke(owner, args)));
            }
            HostLog.record("account." + name + " " + type + " -> " + all.size());
            return all.toArray(new Account[0]);
        }
        if ("getAccountsAndVisibilityForPackage".equals(name)) {
            Map<Object, Object> all = new HashMap<>();
            for (IAccountManager owner : owners) {
                all.putAll((Map<?, ?>) method.invoke(owner, args));
            }
            return all;
        }
        if (name.endsWith("AccountListener")) {
            for (IAccountManager owner : owners) {
                method.invoke(owner, args);
            }
            return null;
        }
        HostLog.record("account." + name + " " + type);
        if (type != null && !owners.isEmpty()) {
            IAccountManager owner = owners.get(0);
            if ((name.startsWith("addAccount") || "startAddAccountSession".equals(name) || "finishSessionAsUser".equals(name)) && args[0] instanceof IAccountManagerResponse) {
                args = args.clone();
                args[0] = new Added((IAccountManagerResponse) args[0]);
            }
            if (args.length > 0 && args[0] instanceof IAccountManagerResponse && owner.asBinder() instanceof HostRemoteBinder) {
                Object[] own = args.clone();
                own[0] = Answer.of((IAccountManagerResponse) args[0], owner.asBinder());
                return method.invoke(owner, own);
            }
            return method.invoke(owner, args);
        }
        if (args != null && args.length > 0 && args[0] instanceof IAccountManagerResponse) {
            IAccountManagerResponse response = (IAccountManagerResponse) args[0];
            if ("getAccountsByFeatures".equals(name)) {
                Bundle none = new Bundle();
                none.putParcelableArray(AccountManager.KEY_ACCOUNTS, new Account[0]);
                response.onResult(none);
            } else {
                response.onError(AccountManager.ERROR_CODE_REMOTE_EXCEPTION, "bind failure");
            }
            return null;
        }
        return method.invoke(this, args);
    }

    /** A new account's answer; when the user has not agreed to Google accounts, they are told where to. */
    private static final class Added extends IAccountManagerResponse.Stub {
        private final IAccountManagerResponse app;

        Added(IAccountManagerResponse app) {
            this.app = app;
        }

        @Override
        public void onResult(Bundle result) throws RemoteException {
            app.onResult(result);
        }

        @Override
        public void onError(int code, String message) throws RemoteException {
            if (!HostMicroG.NOT_AGREED.equals(message)) {
                app.onError(code, message);
                return;
            }
            // The app hears it after them: one that needs an account may close.
            HostToast.show(this, HostDesktop.text("google-account"), 7000, null, new Runnable() {
                @Override public void run() {
                    try {
                        app.onError(AccountManager.ERROR_CODE_CANCELED, "canceled");
                    } catch (RemoteException e) {
                        HostLog.record("account.response " + e);
                    }
                }
            });
        }
    }

    /**
     * Hears the answer of the accounts' process for the app, and its end. On a
     * device AccountManagerService outlives an authenticator that ends (its
     * sign-in screen failed, say) and answers "disconnected"
     * (Session.onServiceDisconnected); here the session ends with that
     * process, and without this the app would wait for ever.
     */
    private static final class Answer extends IAccountManagerResponse.Stub implements IBinder.DeathRecipient {
        private final IAccountManagerResponse app;
        private final IBinder accounts;
        private boolean answered;

        private Answer(IAccountManagerResponse app, IBinder accounts) {
            this.app = app;
            this.accounts = accounts;
        }

        static Answer of(IAccountManagerResponse app, IBinder accounts) throws RemoteException {
            Answer answer = new Answer(app, accounts);
            accounts.linkToDeath(answer, 0);
            return answer;
        }

        /** The last answer; what the process says after it, or after its end, is nobody's. */
        private boolean last(boolean ended) {
            synchronized (this) {
                if (answered) {
                    return false;
                }
                answered = true;
            }
            if (!ended) {
                accounts.unlinkToDeath(this, 0);
            }
            return true;
        }

        @Override
        public void onResult(Bundle result) throws RemoteException {
            result.setClassLoader(Intent.class.getClassLoader());
            boolean goesOn = result.getParcelable(AccountManager.KEY_INTENT, Intent.class) != null;  // a screen answers later
            if (goesOn ? !answered() : last(false)) {
                app.onResult(result);
            }
        }

        private synchronized boolean answered() {
            return answered;
        }

        @Override
        public void onError(int code, String message) throws RemoteException {
            if (last(false)) {
                app.onError(code, message);
            }
        }

        @Override
        public void binderDied() {
            if (last(true)) {
                HostLog.record("account.process ended before it answered");
                try {
                    app.onError(AccountManager.ERROR_CODE_REMOTE_EXCEPTION, "disconnected");
                } catch (RemoteException e) {
                    HostLog.record("account.response " + e);
                }
            }
        }
    }

    static AuthenticatorDescription[] descriptions() {
        List<AuthenticatorDescription> all = new ArrayList<>();
        for (HostAccounts.Type type : HostAccounts.types().values()) {
            all.add(type.description);
        }
        return all.toArray(new AuthenticatorDescription[0]);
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
