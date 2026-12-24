// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.accounts.Account;
import android.accounts.AccountManager;
import android.accounts.AuthenticatorDescription;
import android.accounts.IAccountAuthenticator;
import android.accounts.IAccountAuthenticatorResponse;
import android.accounts.IAccountManager;
import android.accounts.IAccountManagerResponse;
import android.app.IServiceConnection;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentSender;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageParser;
import android.content.pm.ServiceInfo;
import android.content.res.TypedArray;
import android.content.res.XmlResourceParser;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Process;
import android.os.RemoteException;
import android.os.UserHandle;
import android.util.Xml;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.xmlpull.v1.XmlPullParser;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;

/**
 * AccountManagerService for the account types this process's packages
 * authenticate (art/framework/SYSTEM-APPS.md "Accounts"): in a system app's
 * process, the accounts themselves, kept in the system user's own data, and
 * the sessions with its authenticator. Callers are other processes, with the
 * UID the engine gave them, or this one ({@link HostAccountManager}, which
 * routes each type to the process that owns it).
 *
 * <p>The rules are AccountManagerService's: only a package signed like the
 * authenticator (or of its UID) reads or changes passwords, user data and
 * tokens, adds or removes accounts by itself, or sets who sees them;
 * another sees an account when the authenticator said so (visibility), and gets
 * a token only through the authenticator, which is told the caller's UID,
 * or, for one that does not decide itself (no customTokens), when it was given
 * access. An activity the authenticator answers with must be its own.
 * When an app asks for "the account" of a type and there are several, or one it
 * does not see yet, the user chooses in Android's chooser
 * ({@link HostAccountScreens}).
 * A sign-in in two steps (startAddAccountSession, finishSession): what the
 * authenticator says between them stays in this process, where the platform
 * hands it out encrypted with a key of its own, and ends with it as that key.
 * Not here: the platform's access dialog (for authenticators without
 * customTokens).
 */
final class HostAccounts extends IAccountManager.Stub {
    private static final File FILE = new File("/data/system/androdos-accounts.json");
    private static final Object LOCK = new Object();
    private static HostAccounts instance;
    private static Map<String, Type> types;
    private static final ExecutorService pool = Executors.newCachedThreadPool(new ThreadFactory() {
        @Override public Thread newThread(Runnable task) {
            Thread thread = new Thread(task, "AndroDos accounts");
            thread.setDaemon(true);
            return thread;
        }
    });

    /** An account type and the service that authenticates it. */
    static final class Type {
        final AuthenticatorDescription description;
        final ServiceInfo service;
        final HostSystemApps.SystemApp owner;

        Type(AuthenticatorDescription description, ServiceInfo service, HostSystemApps.SystemApp owner) {
            this.description = description;
            this.service = service;
            this.owner = owner;
        }
    }

    private static final class Stored {
        Account account;
        String password;
        String previous;
        final Map<String, String> data = new TreeMap<>();
        final Map<String, String> tokens = new TreeMap<>();
        final Map<String, Integer> visibility = new TreeMap<>();
        /** "UID token type": access an authenticator without customTokens gave. */
        final List<String> access = new ArrayList<>();
    }

    private static final class Listener {
        final int uid;
        final String packageName;
        final String[] types;

        Listener(int uid, String packageName, String[] types) {
            this.uid = uid;
            this.packageName = packageName;
            this.types = types;
        }
    }

    private final List<Stored> accounts = new ArrayList<>();
    private final List<Listener> listeners = new ArrayList<>();

    private HostAccounts() {
        read();
    }

    /** This process's accounts, or null in an app's. */
    static HostAccounts own() {
        synchronized (LOCK) {
            if (instance == null && HostRemote.user() != 0) {
                instance = new HostAccounts();
            }
            return instance;
        }
    }

    static IBinder binder() {
        HostAccounts own = own();
        return own == null ? null : own.asBinder();
    }

    /** The account types of the system apps that have processes, as RegisteredServicesCache reads them. */
    static Map<String, Type> types() {
        synchronized (LOCK) {
            if (types != null) {
                return types;
            }
        }
        Map<String, Type> found = new LinkedHashMap<>();
        List<HostSystemApps.SystemApp> apps = new ArrayList<>(HostSystemApps.all());
        if (HostSystemApps.own() != null) {
            apps.add(0, HostSystemApps.own());
        }
        PackageManager manager = android.app.ActivityThread.currentApplication().getPackageManager();
        for (HostSystemApps.SystemApp app : apps) {
            if (app.user == 0) {
                continue;
            }
            for (PackageParser.Service s : app.parsed.services) {
                ServiceInfo info = authenticates(s) ? app.serviceInfo(s, PackageManager.GET_META_DATA) : null;
                AuthenticatorDescription description = info == null ? null : describe(manager, info);
                if (description != null && !found.containsKey(description.type)) {
                    found.put(description.type, new Type(description, info, app));
                }
            }
        }
        synchronized (LOCK) {
            types = found;
        }
        return found;
    }

    private static boolean authenticates(PackageParser.Service s) {
        for (PackageParser.ServiceIntentInfo filter : s.intents) {
            if (filter.hasAction(AccountManager.ACTION_AUTHENTICATOR_INTENT)) {
                return true;
            }
        }
        return false;
    }

    private static AuthenticatorDescription describe(PackageManager manager, ServiceInfo info) {
        try (XmlResourceParser parser = info.loadXmlMetaData(manager, AccountManager.AUTHENTICATOR_META_DATA_NAME)) {
            if (parser == null) {
                return null;
            }
            int event = parser.next();
            while (event != XmlPullParser.START_TAG && event != XmlPullParser.END_DOCUMENT) {
                event = parser.next();
            }
            if (!AccountManager.AUTHENTICATOR_ATTRIBUTES_NAME.equals(parser.getName())) {
                return null;
            }
            TypedArray a = manager.getResourcesForApplication(info.applicationInfo).obtainAttributes(Xml.asAttributeSet(parser),
                    com.android.internal.R.styleable.AccountAuthenticator);
            try {
                String type = a.getString(com.android.internal.R.styleable.AccountAuthenticator_accountType);
                return type == null || type.isEmpty() ? null : new AuthenticatorDescription(type, info.packageName,
                        a.getResourceId(com.android.internal.R.styleable.AccountAuthenticator_label, 0),
                        a.getResourceId(com.android.internal.R.styleable.AccountAuthenticator_icon, 0),
                        a.getResourceId(com.android.internal.R.styleable.AccountAuthenticator_smallIcon, 0),
                        a.getResourceId(com.android.internal.R.styleable.AccountAuthenticator_accountPreferences, 0),
                        a.getBoolean(com.android.internal.R.styleable.AccountAuthenticator_customTokens, false));
            } finally {
                a.recycle();
            }
        } catch (Exception e) {
            HostLog.record("accounts.describe " + info.name + " " + e);
            return null;
        }
    }

    // The store.

    private void read() {
        if (!FILE.isFile()) {
            return;
        }
        try {
            JSONArray list = new JSONArray(new String(Files.readAllBytes(FILE.toPath()), StandardCharsets.UTF_8));
            for (int i = 0; i < list.length(); i++) {
                JSONObject o = list.getJSONObject(i);
                Stored s = new Stored();
                s.account = new Account(o.getString("name"), o.getString("type"));
                s.password = o.has("password") ? o.getString("password") : null;
                s.previous = o.has("previous") ? o.getString("previous") : null;
                strings(o.getJSONObject("data"), s.data);
                strings(o.getJSONObject("tokens"), s.tokens);
                JSONObject visibility = o.getJSONObject("visibility");
                for (java.util.Iterator<String> k = visibility.keys(); k.hasNext(); ) {
                    String key = k.next();
                    s.visibility.put(key, visibility.getInt(key));
                }
                accounts.add(s);
            }
        } catch (IOException | JSONException | RuntimeException e) {
            // Kept aside: a damaged file must not become an empty list silently.
            FILE.renameTo(new File(FILE.getPath() + ".damaged"));
            System.err.println("ANDRODOS_ACCOUNTS unreadable " + e.getClass().getName());
            accounts.clear();
        }
    }

    private static void strings(JSONObject from, Map<String, String> to) throws JSONException {
        for (java.util.Iterator<String> k = from.keys(); k.hasNext(); ) {
            String key = k.next();
            to.put(key, from.getString(key));
        }
    }

    /** With LOCK held. */
    private void write() {
        JSONArray list = new JSONArray();
        try {
            for (Stored s : accounts) {
                JSONObject o = new JSONObject().put("name", s.account.name).put("type", s.account.type);
                if (s.password != null) {
                    o.put("password", s.password);
                }
                if (s.previous != null) {
                    o.put("previous", s.previous);
                }
                list.put(o.put("data", new JSONObject(s.data)).put("tokens", new JSONObject(s.tokens))
                        .put("visibility", new JSONObject(s.visibility)));
            }
            File next = new File(FILE.getPath() + ".new");
            FILE.getParentFile().mkdirs();
            try (FileOutputStream out = new FileOutputStream(next)) {
                out.write(list.toString().getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            if (!next.renameTo(FILE)) {
                throw new IOException("rename");
            }
        } catch (IOException | JSONException e) {
            System.err.println("ANDRODOS_ACCOUNTS not written " + e);
        }
    }

    /** With LOCK held. */
    private Stored find(Account account) {
        for (Stored s : accounts) {
            if (account != null && s.account.name.equals(account.name) && s.account.type.equals(account.type)) {
                return s;
            }
        }
        return null;
    }

    // Who may what.

    private static Type own(String type) {
        Type found = type == null ? null : types().get(type);
        return found == null || found.owner.remote() ? null : found;
    }

    private static boolean uidIsAuthenticator(Type type, int uid) {
        return type != null && type.owner.uid == uid;
    }

    /** isAccountManagedByCaller: the authenticator's UID, or signed like it. */
    private static boolean managed(String accountType, int uid) {
        Type type = own(accountType);
        return type != null && (uidIsAuthenticator(type, uid) || HostActivityLauncher.packages().checkUidSignatures(type.owner.uid, uid)
                == PackageManager.SIGNATURE_MATCH);
    }

    private static int manager(String accountType, String what) {
        int uid = Binder.getCallingUid();
        if (!managed(accountType, uid)) {
            String text = "uid " + uid + " cannot " + what + " accounts of type: " + accountType;
            System.err.println("ANDRODOS_ACCOUNTS_REFUSED " + text);
            throw new SecurityException(text);
        }
        return uid;
    }

    private static boolean owns(int uid, String packageName) {
        String[] names = HostActivityLauncher.packages().getPackagesForUid(uid);
        return packageName != null && names != null && Arrays.asList(names).contains(packageName);
    }

    /** resolveAccountVisibility. */
    private static int visibility(Stored s, String packageName) {
        HostPackageManager packages = HostActivityLauncher.packages();
        android.content.pm.ApplicationInfo app = packages.getApplicationInfo(packageName, 0, 0);
        Type type = own(s.account.type);
        if (app == null || type == null) {
            return AccountManager.VISIBILITY_NOT_VISIBLE;
        }
        if (uidIsAuthenticator(type, app.uid)) {
            return AccountManager.VISIBILITY_VISIBLE;
        }
        Integer said = s.visibility.get(packageName);
        if (said != null && said != AccountManager.VISIBILITY_UNDEFINED) {
            return said;
        }
        boolean legacy = managed(s.account.type, app.uid)
                || app.targetSdkVersion < Build.VERSION_CODES.O && HostPermissions.holds(android.Manifest.permission.GET_ACCOUNTS, app.uid)
                || HostPermissions.holds("android.permission.GET_ACCOUNTS_PRIVILEGED", app.uid);
        Integer general = s.visibility.get(legacy ? AccountManager.PACKAGE_NAME_KEY_LEGACY_VISIBLE
                : AccountManager.PACKAGE_NAME_KEY_LEGACY_NOT_VISIBLE);
        return general != null && general != AccountManager.VISIBILITY_UNDEFINED ? general
                : legacy ? AccountManager.VISIBILITY_USER_MANAGED_VISIBLE : AccountManager.VISIBILITY_USER_MANAGED_NOT_VISIBLE;
    }

    private static boolean visible(Stored s, String packageName) {
        int v = visibility(s, packageName);
        return v == AccountManager.VISIBILITY_VISIBLE || v == AccountManager.VISIBILITY_USER_MANAGED_VISIBLE;
    }

    private boolean sees(Account account, String packageName) {
        Stored s;
        synchronized (LOCK) {
            s = find(account);
        }
        return s != null && visible(s, packageName);
    }

    private static boolean visible(Stored s, int uid) {
        String[] names = HostActivityLauncher.packages().getPackagesForUid(uid);
        if (names != null) {
            for (String name : names) {
                if (visible(s, name)) {
                    return true;
                }
            }
        }
        return false;
    }

    private Account[] list(String type, int uid, String packageName) {
        List<Account> list = new ArrayList<>();
        for (Stored s : copy()) {
            if ((type == null || type.equals(s.account.type)) && (packageName != null ? visible(s, packageName) : visible(s, uid))) {
                list.add(s.account);
            }
        }
        return list.toArray(new Account[0]);
    }

    private List<Stored> copy() {
        synchronized (LOCK) {
            return new ArrayList<>(accounts);
        }
    }

    // Questions.

    @Override
    public AuthenticatorDescription[] getAuthenticatorTypes(int userId) {
        return HostAccountManager.descriptions();
    }

    @Override
    public Account[] getAccountsAsUser(String type, int userId, String opPackageName) {
        int uid = Binder.getCallingUid();
        Account[] list = list(type, uid, owns(uid, opPackageName) ? opPackageName : null);
        HostLog.record("accounts.get " + type + " uid=" + uid + " -> " + list.length);
        return list;
    }

    @Override
    public Account[] getAccountsForPackage(String packageName, int uid, String opPackageName) {
        int caller = Binder.getCallingUid();
        if (caller == android.os.Process.myUid() && uid != caller) {
            // The account chooser (HostAccountScreens), which the system runs for the app that asked: what that app sees.
            return list(null, uid, packageName);
        }
        if (caller != uid || !owns(uid, packageName)) {
            throw new SecurityException("getAccountsForPackage() called from unauthorized uid " + caller + " with uid=" + uid);
        }
        return list(null, uid, packageName);
    }

    @Override
    public Account[] getAccountsByTypeForPackage(String type, String packageName, String opPackageName) {
        int caller = Binder.getCallingUid();
        if (!owns(caller, packageName) && !managed(type, caller)) {
            return new Account[0];
        }
        return list(type, caller, packageName);
    }

    @Override
    public Map getAccountsAndVisibilityForPackage(String packageName, String accountType) {
        Map<Account, Integer> result = new HashMap<>();
        int caller = Binder.getCallingUid();
        if (accountType != null && !managed(accountType, caller)) {
            return result;
        }
        for (Stored s : copy()) {
            if ((accountType == null || accountType.equals(s.account.type)) && managed(s.account.type, caller)) {
                result.put(s.account, visibility(s, packageName));
            }
        }
        return result;
    }

    @Override
    public Map getPackagesAndVisibilityForAccount(Account account) {
        manager(account.type, "get visibility of");
        synchronized (LOCK) {
            Stored s = find(account);
            return s == null ? new HashMap<String, Integer>() : new HashMap<>(s.visibility);
        }
    }

    @Override
    public int getAccountVisibility(Account account, String packageName) {
        int uid = Binder.getCallingUid();
        if (!managed(account.type, uid) && !owns(uid, packageName)) {
            throw new SecurityException("uid " + uid + " cannot get secrets for accounts of type: " + account.type);
        }
        Stored s;
        synchronized (LOCK) {
            s = find(account);
        }
        return s == null ? AccountManager.VISIBILITY_NOT_VISIBLE
                : AccountManager.PACKAGE_NAME_KEY_LEGACY_VISIBLE.equals(packageName)
                || AccountManager.PACKAGE_NAME_KEY_LEGACY_NOT_VISIBLE.equals(packageName)
                ? s.visibility.containsKey(packageName) ? s.visibility.get(packageName) : AccountManager.VISIBILITY_UNDEFINED
                : visibility(s, packageName);
    }

    @Override
    public boolean setAccountVisibility(Account account, String packageName, int visibility) {
        manager(account.type, "set visibility of");
        synchronized (LOCK) {
            Stored s = find(account);
            if (s == null || packageName == null) {
                return false;
            }
            s.visibility.put(packageName, visibility);
            write();
        }
        changed(account.type, packageName);
        return true;
    }

    @Override
    public String getPassword(Account account) {
        manager(account.type, "get secrets for");
        synchronized (LOCK) {
            Stored s = find(account);
            return s == null ? null : s.password;
        }
    }

    @Override
    public String getUserData(Account account, String key) {
        manager(account.type, "get user data for");
        synchronized (LOCK) {
            Stored s = find(account);
            return s == null ? null : s.data.get(key);
        }
    }

    @Override
    public String peekAuthToken(Account account, String tokenType) {
        manager(account.type, "peek the authtokens associated with");
        synchronized (LOCK) {
            Stored s = find(account);
            return s == null ? null : s.tokens.get(tokenType);
        }
    }

    @Override
    public String getPreviousName(Account account) {
        synchronized (LOCK) {
            Stored s = find(account);
            return s == null || !visible(s, Binder.getCallingUid()) ? null : s.previous;
        }
    }

    // Changes.

    @Override
    public boolean addAccountExplicitly(Account account, String password, Bundle extras, String opPackageName) {
        return addAccountExplicitlyWithVisibility(account, password, extras, null, opPackageName);
    }

    @Override
    public boolean addAccountExplicitlyWithVisibility(Account account, String password, Bundle extras, Map visibility, String opPackageName) {
        manager(account.type, "explicitly add");
        synchronized (LOCK) {
            if (find(account) != null) {
                return false;
            }
            Stored s = new Stored();
            s.account = new Account(account.name, account.type);
            s.password = password;
            if (extras != null) {
                for (String key : extras.keySet()) {
                    String value = extras.getString(key);
                    if (value != null) {
                        s.data.put(key, value);
                    }
                }
            }
            if (visibility != null) {
                for (Object e : visibility.entrySet()) {
                    s.visibility.put((String) ((Map.Entry<?, ?>) e).getKey(), (Integer) ((Map.Entry<?, ?>) e).getValue());
                }
            }
            accounts.add(s);
            write();
        }
        HostLog.record("accounts.added type=" + account.type);
        System.err.println("ANDRODOS_ACCOUNT added type=" + account.type);
        changed(account.type, null);
        return true;
    }

    private boolean remove(Account account) {
        synchronized (LOCK) {
            Stored s = find(account);
            if (s == null) {
                return false;
            }
            accounts.remove(s);
            write();
        }
        System.err.println("ANDRODOS_ACCOUNT removed type=" + account.type);
        changed(account.type, null);
        return true;
    }

    @Override
    public boolean removeAccountExplicitly(Account account) {
        manager(account.type, "explicitly remove");
        return remove(account);
    }

    @Override
    public void setPassword(Account account, String password) {
        manager(account.type, "set secrets for");
        synchronized (LOCK) {
            Stored s = find(account);
            if (s != null) {
                s.password = password;
                s.tokens.clear();
                write();
            }
        }
    }

    @Override
    public void clearPassword(Account account) {
        setPassword(account, null);
    }

    @Override
    public void setUserData(Account account, String key, String value) {
        manager(account.type, "set user data for");
        synchronized (LOCK) {
            Stored s = find(account);
            if (s != null && key != null) {
                if (value == null) {
                    s.data.remove(key);
                } else {
                    s.data.put(key, value);
                }
                write();
            }
        }
    }

    @Override
    public void setAuthToken(Account account, String tokenType, String token) {
        manager(account.type, "set auth tokens associated with");
        token(account, tokenType, token);
    }

    private void token(Account account, String tokenType, String token) {
        synchronized (LOCK) {
            Stored s = find(account);
            if (s != null && tokenType != null) {
                if (token == null) {
                    s.tokens.remove(tokenType);
                } else {
                    s.tokens.put(tokenType, token);
                }
                write();
            }
        }
    }

    @Override
    public void invalidateAuthToken(String accountType, String token) {
        synchronized (LOCK) {
            boolean found = false;
            for (Stored s : accounts) {
                found |= s.account.type.equals(accountType) && s.tokens.values().removeAll(java.util.Collections.singleton(token));
            }
            if (found) {
                write();
            }
        }
    }

    @Override
    public boolean accountAuthenticated(Account account) {
        manager(account.type, "notify authentication for");
        synchronized (LOCK) {
            return find(account) != null;
        }
    }

    @Override
    public void updateAppPermission(Account account, String tokenType, int uid, boolean value) {
        manager(account.type, "grant access to");
        synchronized (LOCK) {
            Stored s = find(account);
            if (s != null) {
                s.access.remove(uid + " " + tokenType);
                if (value) {
                    s.access.add(uid + " " + tokenType);
                }
            }
        }
    }

    @Override
    public void renameAccount(IAccountManagerResponse response, Account account, String name) throws RemoteException {
        manager(account.type, "rename");
        Bundle result = new Bundle();
        synchronized (LOCK) {
            Stored s = find(account);
            if (s != null && name != null && find(new Account(name, account.type)) == null) {
                s.previous = account.name;
                s.account = new Account(name, account.type);
                write();
                result.putString(AccountManager.KEY_ACCOUNT_NAME, name);
                result.putString(AccountManager.KEY_ACCOUNT_TYPE, account.type);
            }
        }
        if (result.isEmpty()) {
            response.onError(AccountManager.ERROR_CODE_BAD_REQUEST, "no such account, or the name exists");
            return;
        }
        changed(account.type, null);
        response.onResult(result);
    }

    // Who hears of changes.

    @Override
    public void registerAccountListener(String[] accountTypes, String opPackageName) {
        int uid = Binder.getCallingUid();
        if (!owns(uid, opPackageName)) {
            throw new SecurityException("Package " + opPackageName + " is not of uid " + uid);
        }
        synchronized (LOCK) {
            listeners.add(new Listener(uid, opPackageName, accountTypes));
        }
    }

    @Override
    public void unregisterAccountListener(String[] accountTypes, String opPackageName) {
        int uid = Binder.getCallingUid();
        synchronized (LOCK) {
            for (int i = 0; i < listeners.size(); i++) {
                Listener l = listeners.get(i);
                if (l.uid == uid && l.packageName.equals(opPackageName) && Arrays.equals(l.types, accountTypes)) {
                    listeners.remove(i);
                    return;
                }
            }
        }
    }

    private void changed(String type, String onlyPackage) {
        java.util.Set<String> packages = new java.util.TreeSet<>();
        synchronized (LOCK) {
            for (Listener l : listeners) {
                if ((l.types == null || Arrays.asList(l.types).contains(type)) && (onlyPackage == null || onlyPackage.equals(l.packageName))) {
                    packages.add(l.packageName);
                }
            }
        }
        long identity = Binder.clearCallingIdentity();
        try {
            for (String name : packages) {
                HostBroadcasts.deliver(new Intent(AccountManager.ACTION_VISIBLE_ACCOUNTS_CHANGED).setPackage(name), null, null, null, 0, null, null);
            }
            HostBroadcasts.deliver(new Intent(AccountManager.LOGIN_ACCOUNTS_CHANGED_ACTION), null, null, null, 0, null, null);
        } finally {
            Binder.restoreCallingIdentity(identity);
        }
    }

    // Sessions with the authenticator.

    /** One request to the authenticator (AccountManagerService.Session). */
    private abstract static class Session extends IAccountAuthenticatorResponse.Stub implements IBinder.DeathRecipient {
        final Type type;
        final boolean activity;
        private IAccountManagerResponse response;
        private IServiceConnection connection;

        Session(Type type, IAccountManagerResponse response, boolean activity) {
            this.type = type;
            this.response = response;
            this.activity = activity;
        }

        abstract void run(IAccountAuthenticator authenticator) throws RemoteException;

        /** What the caller gets instead of the authenticator's result, which may have effects first; null: an error was sent. */
        Bundle result(Bundle result) {
            return result;
        }

        final void start() {
            if (type == null) {
                fail(AccountManager.ERROR_CODE_BAD_ARGUMENTS, "no such account type");
                return;
            }
            try {
                response.asBinder().linkToDeath(this, 0);
            } catch (RemoteException e) {
                close();
                return;
            }
            final IServiceConnection own = new IServiceConnection.Stub() {
                @Override public void connected(ComponentName name, final IBinder service, boolean dead) {
                    if (service == null || dead) {
                        return;
                    }
                    pool.execute(new Runnable() {
                        @Override public void run() {
                            HostRemote.asSystem(new Runnable() {
                                @Override public void run() {
                                    try {
                                        Session.this.run(IAccountAuthenticator.Stub.asInterface(service));
                                    } catch (RemoteException | RuntimeException e) {
                                        HostLog.record("accounts.authenticator " + e);
                                        fail(AccountManager.ERROR_CODE_REMOTE_EXCEPTION, "remote exception");
                                    }
                                }
                            });
                        }
                    });
                }
            };
            synchronized (this) {
                connection = own;
            }
            Intent intent = new Intent(AccountManager.ACTION_AUTHENTICATOR_INTENT)
                    .setComponent(new ComponentName(type.service.packageName, type.service.name));
            if (HostServiceRecords.bindFor(Process.myUid(), intent, null, own, android.content.Context.BIND_AUTO_CREATE) <= 0) {
                fail(AccountManager.ERROR_CODE_REMOTE_EXCEPTION, "bind failure");
            }
        }

        /** Who asked ended: so does the request, and what the authenticator still answers has no effect. */
        @Override
        public final void binderDied() {
            if (close() != null) {
                System.err.println("ANDRODOS_ACCOUNT_REQUEST_ENDED type=" + type.description.type + " reason=caller-ended");
                System.err.flush();
            }
        }

        private synchronized boolean open() {
            return response != null;
        }

        private synchronized IAccountManagerResponse close() {
            IAccountManagerResponse last = response;
            response = null;
            if (last != null) {
                try {
                    last.asBinder().unlinkToDeath(this, 0);
                } catch (java.util.NoSuchElementException e) {
                    HostLog.record("accounts.response was not linked");  // it failed before it was asked
                }
            }
            if (connection != null) {
                final IServiceConnection bound = connection;
                connection = null;
                pool.execute(new Runnable() {
                    @Override public void run() {
                        HostServiceRecords.unbind(bound);
                    }
                });
            }
            return last;
        }

        final void fail(int code, String message) {
            IAccountManagerResponse to = close();
            try {
                if (to != null) {
                    to.onError(code, message);
                }
            } catch (RemoteException e) {
                HostLog.record("accounts.response " + e);
            }
        }

        @Override
        public final void onRequestContinued() {}

        @Override
        public final void onError(int code, String message) {
            if (mine()) {
                fail(code, message);
            }
        }

        /** Only the authenticator answers: its package has this process. */
        private boolean mine() {
            return Binder.getCallingUid() == Process.myUid() || Binder.getCallingUid() == Process.SYSTEM_UID;
        }

        @Override
        public final void onResult(Bundle given) {
            if (!mine() || !open()) {
                return;
            }
            Bundle result = given == null ? null : result(new Bundle(given));
            Intent intent = null;
            if (result != null) {
                result.setClassLoader(Intent.class.getClassLoader());
                intent = result.getParcelable(AccountManager.KEY_INTENT, Intent.class);
                if (intent != null) {
                    intent = checked(intent);
                    if (intent == null) {
                        fail(AccountManager.ERROR_CODE_INVALID_RESPONSE, "invalid intent in bundle returned");
                        return;
                    }
                    result.putParcelable(AccountManager.KEY_INTENT, intent);
                }
            }
            IAccountManagerResponse to;
            if (activity && intent != null) {
                synchronized (this) {
                    to = response;  // the activity answers later, through the same session
                }
            } else {
                to = close();
            }
            if (to == null) {
                return;
            }
            try {
                int code = result == null ? 0 : result.getInt(AccountManager.KEY_ERROR_CODE, -1);
                if (result == null) {
                    to.onError(AccountManager.ERROR_CODE_INVALID_RESPONSE, "null bundle returned");
                } else if (code > 0 && intent == null) {
                    to.onError(code, result.getString(AccountManager.KEY_ERROR_MESSAGE));
                } else {
                    to.onResult(result);
                }
            } catch (RemoteException e) {
                HostLog.record("accounts.response " + e);
                close();
            }
        }

        /** checkKeyIntent: the activity must be the authenticator's (its UID, or signed like it); it is named exactly. */
        private Intent checked(Intent intent) {
            Intent copy = new Intent(intent);
            copy.setSelector(null);
            copy.removeFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                    | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
            android.content.pm.ResolveInfo found = HostActivityLauncher.packages().resolveIntent(copy, null, 0, 0);
            ActivityInfo info = found == null ? null : found.activityInfo;
            if (info == null || info.applicationInfo == null || !managed(type.description.type, info.applicationInfo.uid)) {
                System.err.println("ANDRODOS_ACCOUNTS_REFUSED activity " + (info == null ? "unresolved" : info.packageName + "/" + info.name));
                return null;
            }
            return copy.setComponent(new ComponentName(info.packageName, info.name));
        }
    }

    /** The options, with who asks: what the caller wrote about itself is replaced. */
    private static Bundle told(Bundle options, int uid, int pid) {
        Bundle told = options == null ? new Bundle() : new Bundle(options);
        String said = told.getString(AccountManager.KEY_ANDROID_PACKAGE_NAME);
        if (said != null && !owns(uid, said)) {
            throw new SecurityException("Uid " + uid + " is attempting to illegally masquerade as package " + said + "!");
        }
        told.putInt(AccountManager.KEY_CALLER_UID, uid);
        told.putInt(AccountManager.KEY_CALLER_PID, pid);
        return told;
    }

    /** Whether the user agreed to accounts of this type; if not, who asks was answered. */
    private static boolean agreed(Type type, IAccountManagerResponse response) {
        long identity = Binder.clearCallingIdentity();
        try {
            if (type != null && !HostMicroG.signsIn(type.owner)) {
                System.err.println("ANDRODOS_MICROG account refused reason=not-agreed");
                System.err.flush();
                try {
                    response.onError(AccountManager.ERROR_CODE_CANCELED, HostMicroG.NOT_AGREED);
                } catch (RemoteException e) {
                    HostLog.record("accounts.response " + e);
                }
                return false;
            }
            return true;
        } finally {
            Binder.restoreCallingIdentity(identity);
        }
    }

    @Override
    public void addAccount(IAccountManagerResponse response, final String accountType, final String tokenType, final String[] features,
            boolean expectActivity, Bundle options) {
        final Bundle told = told(options, Binder.getCallingUid(), Binder.getCallingPid());
        final Type type = own(accountType);
        if (!agreed(type, response)) {
            return;
        }
        new Session(type, response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.addAccount(this, accountType, tokenType, features, told);
            }

            @Override Bundle result(Bundle result) {
                result.remove(AccountManager.KEY_AUTHTOKEN);
                return result;
            }
        }.start();
    }

    @Override
    public void addAccountAsUser(IAccountManagerResponse response, String accountType, String tokenType, String[] features,
            boolean expectActivity, Bundle options, int userId) {
        addAccount(response, accountType, tokenType, features, expectActivity, options);
    }

    private boolean permitted(Type type, Account account, String tokenType, int uid) {
        if (type.description.customTokens || managed(account.type, uid)) {
            return true;
        }
        synchronized (LOCK) {
            Stored s = find(account);
            return s != null && s.access.contains(uid + " " + tokenType);
        }
    }

    @Override
    public void getAuthToken(IAccountManagerResponse response, final Account account, final String tokenType, boolean notifyOnFailure,
            boolean expectActivity, Bundle options) throws RemoteException {
        int uid = Binder.getCallingUid();
        final Type type = account == null || tokenType == null ? null : own(account.type);
        String known;
        synchronized (LOCK) {
            Stored s = type == null ? null : find(account);
            if (s == null) {
                response.onError(AccountManager.ERROR_CODE_BAD_ARGUMENTS, "no such account");
                return;
            }
            known = type.description.customTokens ? null : s.tokens.get(tokenType);
        }
        final Bundle told = told(options, uid, Binder.getCallingPid());
        if (told.getString(AccountManager.KEY_ANDROID_PACKAGE_NAME) == null) {
            throw new SecurityException("Uid " + uid + " did not name its package");
        }
        if (!permitted(type, account, tokenType, uid)) {
            // The platform's dialog that asks the user for this is not here.
            System.err.println("ANDRODOS_ACCOUNTS_REFUSED token type=" + account.type + " uid=" + uid);
            response.onError(AccountManager.ERROR_CODE_BAD_AUTHENTICATION, "access to the account was not given");
            return;
        }
        if (known != null) {
            Bundle result = new Bundle();
            result.putString(AccountManager.KEY_AUTHTOKEN, known);
            result.putString(AccountManager.KEY_ACCOUNT_NAME, account.name);
            result.putString(AccountManager.KEY_ACCOUNT_TYPE, account.type);
            response.onResult(result);
            return;
        }
        if (notifyOnFailure) {
            told.putBoolean(AccountManager.KEY_NOTIFY_ON_FAILURE, true);
        }
        new Session(type, response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.getAuthToken(this, account, tokenType, told);
            }

            @Override Bundle result(Bundle result) {
                String token = result.getString(AccountManager.KEY_AUTHTOKEN);
                if (token != null && !type.description.customTokens) {
                    token(account, tokenType, token);
                }
                return result;
            }
        }.start();
    }

    @Override
    public void updateCredentials(IAccountManagerResponse response, final Account account, final String tokenType, boolean expectActivity,
            Bundle options) {
        final Bundle told = told(options, Binder.getCallingUid(), Binder.getCallingPid());
        new Session(present(account), response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.updateCredentials(this, account, tokenType, told);
            }
        }.start();
    }

    @Override
    public void confirmCredentialsAsUser(IAccountManagerResponse response, final Account account, Bundle options, boolean expectActivity,
            int userId) {
        final Bundle told = told(options, Binder.getCallingUid(), Binder.getCallingPid());
        new Session(present(account), response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.confirmCredentials(this, account, told);
            }
        }.start();
    }

    @Override
    public void editProperties(IAccountManagerResponse response, final String accountType, boolean expectActivity) {
        manager(accountType, "edit authenticator properties for");
        new Session(own(accountType), response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.editProperties(this, accountType);
            }
        }.start();
    }

    /** The type of an account the caller sees, or null. */
    private Type present(Account account) {
        Stored s;
        synchronized (LOCK) {
            s = find(account);
        }
        return s != null && visible(s, Binder.getCallingUid()) ? own(account.type) : null;
    }

    @Override
    public void hasFeatures(IAccountManagerResponse response, final Account account, final String[] features, int userId, String opPackageName) {
        new Session(present(account), response, false) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.hasFeatures(this, account, features);
            }
        }.start();
    }

    @Override
    public void getAccountsByFeatures(IAccountManagerResponse response, String type, String[] features, String opPackageName)
            throws RemoteException {
        int uid = Binder.getCallingUid();
        features(response, own(type), list(type, uid, owns(uid, opPackageName) ? opPackageName : null), 0, features, new ArrayList<Account>(), null);
    }

    @Override
    public void getAccountByTypeAndFeatures(IAccountManagerResponse response, String type, String[] features, String opPackageName)
            throws RemoteException {
        int uid = Binder.getCallingUid();
        String[] names = HostActivityLauncher.packages().getPackagesForUid(uid);
        if (names == null) {
            throw new SecurityException("uid " + uid + " has no package");
        }
        Asker asker = new Asker(uid, owns(uid, opPackageName) ? opPackageName : names[0], HostPeer.client(0));
        List<Account> all = new ArrayList<>();
        for (Stored s : copy()) {
            // Also one the app may see once the user chose it.
            if (s.account.type.equals(type) && (visible(s, asker.packageName)
                    || visibility(s, asker.packageName) == AccountManager.VISIBILITY_USER_MANAGED_NOT_VISIBLE)) {
                all.add(s.account);
            }
        }
        features(response, own(type), all.toArray(new Account[0]), 0, features, new ArrayList<Account>(), asker);
    }

    /** Who asked for one account, for the chooser that may have to open after the authenticator answered. */
    private static final class Asker {
        final int uid;
        final String packageName;
        final int client;

        Asker(int uid, String packageName, int client) {
            this.uid = uid;
            this.packageName = packageName;
            this.client = client;
        }
    }

    /**
     * The user chooses, in the chooser that newChooseAccountIntent opens (the
     * platform's other one, ChooseAccountActivity, only lists): with "add
     * account", and the app sees the chosen one from then on. The chooser is in
     * the asking app's task, so it closes with the app.
     */
    private static void choose(final IAccountManagerResponse response, Asker asker, String type, String[] features, List<Account> having) {
        Intent intent = HostAccountScreens.choose(type, having)
                .putExtra(android.accounts.ChooseTypeAndAccountActivity.EXTRA_ADD_ACCOUNT_REQUIRED_FEATURES_STRING_ARRAY, features);
        HostPeer.Result chosen = new HostPeer.Result() {
            @Override void result(int code, Intent data) {
                String name = code != android.app.Activity.RESULT_OK || data == null ? null : data.getStringExtra(AccountManager.KEY_ACCOUNT_NAME);
                try {
                    if (name == null) {
                        response.onError(AccountManager.ERROR_CODE_CANCELED, "canceled");
                        return;
                    }
                    Bundle result = new Bundle();
                    result.putString(AccountManager.KEY_ACCOUNT_NAME, name);
                    result.putString(AccountManager.KEY_ACCOUNT_TYPE, data.getStringExtra(AccountManager.KEY_ACCOUNT_TYPE));
                    response.onResult(result);
                } catch (RemoteException e) {
                    HostLog.record("accounts.chosen " + e);
                }
            }
        };
        HostLog.record("accounts.choose type=" + type + " of " + having.size() + " for " + asker.packageName);
        if (HostTask.startFor(asker.uid, asker.packageName, intent, null, chosen, null, asker.client) < 0) {
            chosen.once(android.app.Activity.RESULT_CANCELED, null);
        }
    }

    /** Asks the authenticator about one account after another; with an {@code asker}, one of them is the answer. */
    private void features(final IAccountManagerResponse response, final Type type, final Account[] all, final int next, final String[] features,
            final List<Account> having, final Asker asker) throws RemoteException {
        if (!response.asBinder().isBinderAlive()) {
            return;  // who asked ended
        }
        if (features == null || features.length == 0) {
            having.clear();
            having.addAll(Arrays.asList(all));
        } else if (next < all.length) {
            new Session(type, new IAccountManagerResponse.Stub() {
                @Override public void onResult(Bundle result) throws RemoteException {
                    if (result.getBoolean(AccountManager.KEY_BOOLEAN_RESULT, false)) {
                        having.add(all[next]);
                    }
                    features(response, type, all, next + 1, features, having, asker);
                }

                @Override public void onError(int code, String message) throws RemoteException {
                    features(response, type, all, next + 1, features, having, asker);
                }
            }, false) {
                @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                    authenticator.hasFeatures(this, all[next], features);
                }
            }.start();
            return;
        }
        Bundle result = new Bundle();
        if (asker == null) {
            result.putParcelableArray(AccountManager.KEY_ACCOUNTS, having.toArray(new Account[0]));
        } else if (having.size() > 1 || having.size() == 1 && !sees(having.get(0), asker.packageName)) {
            choose(response, asker, type.description.type, features, having);
            return;
        } else if (having.size() == 1) {
            result.putString(AccountManager.KEY_ACCOUNT_NAME, having.get(0).name);
            result.putString(AccountManager.KEY_ACCOUNT_TYPE, having.get(0).type);
        }
        response.onResult(result);
    }

    @Override
    public void removeAccountAsUser(IAccountManagerResponse response, final Account account, boolean expectActivity, int userId) {
        manager(account.type, "remove");
        new Session(present(account), response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.getAccountRemovalAllowed(this, account);
            }

            @Override Bundle result(Bundle result) {
                if (!result.containsKey(AccountManager.KEY_INTENT) && result.getBoolean(AccountManager.KEY_BOOLEAN_RESULT)) {
                    result.putBoolean(AccountManager.KEY_BOOLEAN_RESULT, remove(account));
                }
                return result;
            }
        }.start();
    }

    @Override
    public void isCredentialsUpdateSuggested(IAccountManagerResponse response, final Account account, final String statusToken) {
        new Session(present(account), response, false) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.isCredentialsUpdateSuggested(this, account, statusToken);
            }
        }.start();
    }

    // A sign-in in two steps.

    /** In the bundle an app holds between the steps: which one it is. Nothing of what the authenticator said. */
    private static final String STEP = "androdos.session";
    private static final int MOST_STEPS = 64;
    private static final Map<String, Bundle> STEPS = new LinkedHashMap<>();

    /** The type a bundle of the first step is of; null: it is not one. */
    static String stepType(Bundle step) {
        return step == null || step.getString(STEP) == null ? null : step.getString(AccountManager.KEY_ACCOUNT_TYPE);
    }

    /** What the app gets of the first step's result: the password only as the platform gives it, and the session as a name for it. */
    private static Bundle firstStep(Bundle result, String accountType, boolean password) {
        result.remove(AccountManager.KEY_AUTHTOKEN);
        if (!password) {
            result.remove(AccountManager.KEY_PASSWORD);
        }
        Bundle said = result.getBundle(AccountManager.KEY_ACCOUNT_SESSION_BUNDLE);
        if (said != null) {
            Bundle kept = new Bundle(said);
            kept.putString(AccountManager.KEY_ACCOUNT_TYPE, accountType);
            String name = java.util.UUID.randomUUID().toString();
            synchronized (STEPS) {
                if (STEPS.size() >= MOST_STEPS) {
                    STEPS.remove(STEPS.keySet().iterator().next());
                }
                STEPS.put(name, kept);
            }
            Bundle step = new Bundle();
            step.putString(STEP, name);
            step.putString(AccountManager.KEY_ACCOUNT_TYPE, accountType);
            result.putBundle(AccountManager.KEY_ACCOUNT_SESSION_BUNDLE, step);
        }
        return result;
    }

    @Override
    public void startAddAccountSession(IAccountManagerResponse response, final String accountType, final String tokenType, final String[] features,
            boolean expectActivity, Bundle options) {
        final Bundle told = told(options, Binder.getCallingUid(), Binder.getCallingPid());
        final boolean password = managed(accountType, Binder.getCallingUid());
        Type type = own(accountType);
        if (!agreed(type, response)) {
            return;
        }
        new Session(type, response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.startAddAccountSession(this, accountType, tokenType, features, told);
            }

            @Override Bundle result(Bundle result) {
                return firstStep(result, accountType, password);
            }
        }.start();
    }

    @Override
    public void startUpdateCredentialsSession(IAccountManagerResponse response, final Account account, final String tokenType,
            boolean expectActivity, Bundle options) {
        final Bundle told = told(options, Binder.getCallingUid(), Binder.getCallingPid());
        final boolean password = managed(account.type, Binder.getCallingUid());
        new Session(present(account), response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.startUpdateCredentialsSession(this, account, tokenType, told);
            }

            @Override Bundle result(Bundle result) {
                return firstStep(result, account.type, password);
            }
        }.start();
    }

    @Override
    public void finishSessionAsUser(IAccountManagerResponse response, Bundle session, boolean expectActivity, Bundle appInfo, int userId)
            throws RemoteException {
        if (session == null || session.size() == 0) {
            throw new IllegalArgumentException("sessionBundle is empty");
        }
        Bundle kept;
        synchronized (STEPS) {
            kept = STEPS.get(session.getString(STEP));
        }
        if (kept == null) {
            response.onError(AccountManager.ERROR_CODE_BAD_REQUEST, "failed to decrypt session bundle");
            return;
        }
        final String accountType = kept.getString(AccountManager.KEY_ACCOUNT_TYPE);
        Bundle all = new Bundle(kept);
        if (appInfo != null) {
            all.putAll(appInfo);
        }
        final Bundle told = told(all, Binder.getCallingUid(), Binder.getCallingPid());
        Type type = own(accountType);
        if (!agreed(type, response)) {
            return;
        }
        new Session(type, response, expectActivity) {
            @Override void run(IAccountAuthenticator authenticator) throws RemoteException {
                authenticator.finishSession(this, accountType, told);
            }

            @Override Bundle result(Bundle result) {
                result.remove(AccountManager.KEY_AUTHTOKEN);
                return result;
            }
        }.start();
    }

    // What needs the platform's own UID, or parts that are not here.

    private static void unsupported(IAccountManagerResponse response) throws RemoteException {
        response.onError(AccountManager.ERROR_CODE_UNSUPPORTED_OPERATION, "not available");
    }

    @Override
    public void copyAccountToUser(IAccountManagerResponse response, Account account, int from, int to) throws RemoteException {
        unsupported(response);
    }

    @Override
    public void getAuthTokenLabel(IAccountManagerResponse response, String accountType, String tokenType) {
        throw new SecurityException("can only call from system");
    }

    @Override
    public void addSharedAccountsFromParentUser(int parent, int user, String opPackageName) {
        throw new SecurityException("can only call from system");
    }

    @Override
    public boolean someUserHasAccount(Account account) {
        throw new SecurityException("Only system can check for accounts across users");
    }

    @Override
    public boolean hasAccountAccess(Account account, String packageName, UserHandle user) {
        int uid = Binder.getCallingUid();
        if (!owns(uid, packageName) && !managed(account.type, uid)) {
            throw new SecurityException("Can be called only by system UID");
        }
        synchronized (LOCK) {
            Stored s = find(account);
            return s != null && visible(s, packageName);
        }
    }

    @Override
    public IntentSender createRequestAccountAccessIntentSenderAsUser(Account account, String packageName, UserHandle user) {
        return null;
    }

    @Override
    public void onAccountAccessed(String token) {}
}
