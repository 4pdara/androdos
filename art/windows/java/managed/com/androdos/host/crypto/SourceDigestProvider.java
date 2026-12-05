// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
package com.androdos.host.crypto;

import java.security.Provider;

/** Host registration of original source-built Android BC implementations.
 * Android's BC mappings omit these registrations in favor of native Conscrypt.
 * This provider advertises only implementations present in our jars: the SHA
 * digests and the X.509 certificate factory (the original BC CertificateFactory,
 * which reads DER and PEM certificates, CRLs and cert paths).
 */
public final class SourceDigestProvider extends Provider {
    public SourceDigestProvider() {
        super("AndroDosSource",1.0,"Source-built Android BouncyCastle digests and X.509 for AndroDos");
        put("MessageDigest.SHA-1","com.android.org.bouncycastle.jcajce.provider.digest.SHA1$Digest");
        put("Alg.Alias.MessageDigest.SHA1","SHA-1");
        put("Alg.Alias.MessageDigest.SHA","SHA-1");
        put("Alg.Alias.MessageDigest.1.3.14.3.2.26","SHA-1");
        put("MessageDigest.SHA-256","com.android.org.bouncycastle.jcajce.provider.digest.SHA256$Digest");
        put("Alg.Alias.MessageDigest.SHA256","SHA-256");
        put("Alg.Alias.MessageDigest.2.16.840.1.101.3.4.2.1","SHA-256");
        put("CertificateFactory.X.509","com.android.org.bouncycastle.jcajce.provider.asymmetric.x509.CertificateFactory");
        put("Alg.Alias.CertificateFactory.X509","X.509");
    }
}
