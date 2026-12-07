// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import java.security.Provider;
import java.security.Security;

/**
 * The app process's security providers in Android's order
 * (libcore security.properties): Conscrypt's OpenSSLProvider
 * ("AndroidOpenSSL"), CertPathProvider, BouncyCastle, Conscrypt's
 * JSSEProvider. The hosted core profile (art/vm/java-source-profile.json)
 * registers source-built digests instead until Conscrypt's native library is
 * present; once libjavacrypto loads (scripts/conscrypt-windows-build.py), the
 * platform order is restored and the stand-in provider removed. Without the
 * library the profile is kept and the reason recorded. The AndroidKeyStore
 * providers are installed in both cases.
 */
final class HostSecurity {
    private static String state = "not installed";

    private HostSecurity() {}

    static synchronized void install() {
        Provider openssl;
        Provider jsse;
        try {
            openssl = (Provider) Class.forName("com.android.org.conscrypt.OpenSSLProvider").getConstructor().newInstance();
            jsse = (Provider) Class.forName("com.android.org.conscrypt.JSSEProvider").getConstructor().newInstance();
        } catch (ReflectiveOperationException | RuntimeException | LinkageError e) {
            Throwable cause = e instanceof java.lang.reflect.InvocationTargetException ? e.getCause() : e;
            state = "hosted profile kept: " + cause;
            installKeystore();
            HostLog.record("security " + state);
            return;
        }
        Security.removeProvider("AndroDosSource");
        Security.removeProvider(openssl.getName());
        Security.removeProvider(jsse.getName());
        Security.insertProviderAt(openssl, 1);
        Security.addProvider(jsse);
        // TLS over the socket's streams (Conscrypt's engine socket): the
        // platform's file-descriptor socket runs BoringSSL on the kernel
        // descriptor number, and a Java descriptor here numbers an entry of
        // the engine's socket table, not a Winsock handle.
        try {
            Class.forName("com.android.org.conscrypt.Conscrypt").getMethod("setUseEngineSocketByDefault", boolean.class)
                    .invoke(null, true);
        } catch (ReflectiveOperationException | RuntimeException e) {
            HostLog.record("security engine socket " + e);
        }
        installKeystore();
        StringBuilder order = new StringBuilder();
        for (Provider p : Security.getProviders()) {
            order.append(p.getName()).append(' ');
        }
        state = "platform providers " + order.toString().trim();
        HostLog.record("security " + state);
    }

    /**
     * The AndroidKeyStore providers, as the zygote installs them for every
     * app (ZygoteInit.warmUpJcaProviders): AndroidKeyStoreBCWorkaround above
     * BC, AndroidKeyStore last. Keys live in the host keystore (HostKeystore).
     */
    private static void installKeystore() {
        try {
            android.security.keystore2.AndroidKeyStoreProvider.install();
        } catch (RuntimeException | LinkageError e) {
            HostLog.record("security keystore provider " + e);
        }
    }

    static synchronized String state() {
        return state;
    }
}
