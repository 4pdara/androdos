package com.androdos.resourcefixture;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyInfo;
import android.security.keystore.KeyProperties;

import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.cert.X509Certificate;
import java.security.spec.ECGenParameterSpec;
import java.util.Arrays;
import java.util.Collections;

import javax.crypto.Cipher;
import javax.crypto.KeyAgreement;
import javax.crypto.KeyGenerator;
import javax.crypto.Mac;
import javax.crypto.SecretKey;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.IvParameterSpec;

// AndroidKeyStore as an app uses it, through the original provider only. The
// first run generates an AES-GCM key and an EC P-256 key pair, encrypts and
// signs a fixed text and keeps the result in the app's files; every run
// decrypts and verifies it (so runs 2 and 3 prove the keys persisted), checks
// refusals (purpose, bad tag, caller IV, user authentication), KeyInfo, the
// certificate, and HMAC, AES-CBC/CTR, RSA and ECDH on temporary keys that are
// deleted again. The result is one deterministic line (keystore.txt).
final class KeystoreProbe {
    private static final byte[] TEXT = "AndroDos keystore שלום".getBytes(StandardCharsets.UTF_8);
    private static final String[] TEMPORARY = {"tmp-rsa", "tmp-rsa-encrypt", "tmp-hmac", "tmp-cbc", "tmp-ctr", "tmp-ecdh",
            "tmp-auth"};
    private final File files;
    private KeyStore store;
    private byte[] iv;
    private byte[] sealed;
    private byte[] signed;

    private KeystoreProbe(File files) {
        this.files = files;
    }

    static String run(File files) {
        return new KeystoreProbe(files).all();
    }

    private void progress(String step) {
        try (FileOutputStream out = new FileOutputStream(new File(files, "keystore-progress.txt"))) {
            out.write(step.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            // Recorded only when the app can write its own files.
        }
    }

    private static String outcome(Throwable t) {
        return (t.getClass().getSimpleName() + ":" + t.getMessage()).replace(' ', '_');
    }

    private static String chain(Throwable t) {
        StringBuilder text = new StringBuilder();
        for (Throwable c = t; c != null; c = c.getCause()) {
            text.append(c).append(" | ");
        }
        return text.toString();
    }

    private String all() {
        StringBuilder r = new StringBuilder();
        boolean persisted;
        try {
            progress("load");
            store = KeyStore.getInstance("AndroidKeyStore");
            store.load(null);
            persisted = store.containsAlias("fixture-aes") && store.containsAlias("fixture-ec");
            for (String alias : TEMPORARY) {
                if (store.containsAlias(alias)) {
                    store.deleteEntry(alias);
                }
            }
            File data = new File(files, "keystore-data.bin");
            if (!persisted) {
                progress("generate");
                generate();
                progress("seal");
                seal(data);
            }
            progress("read");
            read(data);
        } catch (Throwable t) {
            return "setup=" + outcome(t);
        }
        String aes;
        try {
            progress("aes");
            aes = aes() ? "ok" : "mismatch";
        } catch (Throwable t) {
            aes = outcome(t);
        }
        String ec;
        try {
            progress("ec");
            ec = ec() ? "ok" : "mismatch";
        } catch (Throwable t) {
            ec = outcome(t);
        }
        String purpose;
        try {
            progress("sign-refused");
            purpose = signRefused();
        } catch (Throwable t) {
            purpose = outcome(t);
        }
        String badTag;
        try {
            progress("bad-tag");
            badTag = badTag();
        } catch (Throwable t) {
            badTag = outcome(t);
        }
        String callerIv;
        try {
            progress("caller-iv-refused");
            callerIv = callerIvRefused();
        } catch (Throwable t) {
            callerIv = outcome(t);
        }
        String auth;
        try {
            progress("auth-refused");
            auth = authRefused();
        } catch (Throwable t) {
            auth = outcome(t);
        }
        String info;
        try {
            progress("keyinfo");
            info = keyInfo();
        } catch (Throwable t) {
            info = outcome(t);
        }
        String cert;
        try {
            progress("cert");
            cert = certificate();
        } catch (Throwable t) {
            cert = outcome(t);
        }
        String hmac;
        try {
            progress("hmac");
            hmac = hmac();
        } catch (Throwable t) {
            hmac = outcome(t);
        }
        String cbc;
        try {
            progress("aes-cbc");
            cbc = unauthenticated("tmp-cbc", KeyProperties.BLOCK_MODE_CBC, KeyProperties.ENCRYPTION_PADDING_PKCS7,
                    "AES/CBC/PKCS7Padding");
        } catch (Throwable t) {
            cbc = outcome(t);
        }
        String ctr;
        try {
            progress("aes-ctr");
            ctr = unauthenticated("tmp-ctr", KeyProperties.BLOCK_MODE_CTR, KeyProperties.ENCRYPTION_PADDING_NONE,
                    "AES/CTR/NoPadding");
        } catch (Throwable t) {
            ctr = outcome(t);
        }
        String rsa;
        try {
            progress("rsa");
            rsa = rsa();
        } catch (Throwable t) {
            rsa = outcome(t);
        }
        String ecdh;
        try {
            progress("ecdh");
            ecdh = ecdh();
        } catch (Throwable t) {
            ecdh = outcome(t);
        }
        String aliases;
        try {
            progress("aliases");
            for (String alias : TEMPORARY) {
                if (store.containsAlias(alias)) {
                    store.deleteEntry(alias);
                }
            }
            aliases = String.valueOf(Collections.list(store.aliases()).size());
        } catch (Throwable t) {
            aliases = outcome(t);
        }
        r.append("aes=").append(aes).append(" ec=").append(ec).append(" aliases=").append(aliases)
                .append(" persisted=").append(persisted).append(" sign-refused=").append(purpose)
                .append(" bad-tag=").append(badTag).append(" caller-iv-refused=").append(callerIv)
                .append(" auth-refused=").append(auth).append(" keyinfo=").append(info).append(" cert=").append(cert)
                .append(" hmac=").append(hmac).append(" aes-cbc=").append(cbc).append(" aes-ctr=").append(ctr)
                .append(" rsa=").append(rsa).append(" ecdh=").append(ecdh);
        progress("done");
        return r.toString();
    }

    // First run: the two persistent keys, and the text encrypted and signed with them.
    private void generate() throws Exception {
        KeyGenerator aes = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        aes.init(new KeyGenParameterSpec.Builder("fixture-aes",
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build());
        aes.generateKey();
        KeyPairGenerator ec = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, "AndroidKeyStore");
        ec.initialize(new KeyGenParameterSpec.Builder("fixture-ec",
                KeyProperties.PURPOSE_SIGN | KeyProperties.PURPOSE_VERIFY)
                .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                .setDigests(KeyProperties.DIGEST_SHA256)
                .build());
        ec.generateKeyPair();
    }

    private void seal(File data) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, (SecretKey) store.getKey("fixture-aes", null));
        byte[] nonce = cipher.getIV();
        byte[] ciphertext = cipher.doFinal(TEXT);
        Signature signer = Signature.getInstance("SHA256withECDSA");
        signer.initSign((PrivateKey) store.getKey("fixture-ec", null));
        signer.update(TEXT);
        byte[] signature = signer.sign();
        try (DataOutputStream out = new DataOutputStream(new FileOutputStream(data))) {
            for (byte[] b : new byte[][] {nonce, ciphertext, signature}) {
                out.writeInt(b.length);
                out.write(b);
            }
        }
    }

    private void read(File data) throws IOException {
        try (DataInputStream in = new DataInputStream(new FileInputStream(data))) {
            byte[][] parts = new byte[3][];
            for (int i = 0; i < 3; i++) {
                parts[i] = new byte[in.readInt()];
                in.readFully(parts[i]);
            }
            iv = parts[0];
            sealed = parts[1];
            signed = parts[2];
        }
    }

    // Every run: the first run's ciphertext and signature, and a fresh round trip.
    private boolean aes() throws Exception {
        SecretKey key = (SecretKey) store.getKey("fixture-aes", null);
        Cipher decrypt = Cipher.getInstance("AES/GCM/NoPadding");
        decrypt.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(128, iv));
        boolean kept = Arrays.equals(decrypt.doFinal(sealed), TEXT);
        Cipher encrypt = Cipher.getInstance("AES/GCM/NoPadding");
        encrypt.init(Cipher.ENCRYPT_MODE, key);
        encrypt.updateAAD(new byte[] {1, 2, 3});
        byte[] fresh = encrypt.doFinal(TEXT);
        decrypt.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(128, encrypt.getIV()));
        decrypt.updateAAD(new byte[] {1, 2, 3});
        return kept && encrypt.getIV().length == 12 && !Arrays.equals(encrypt.getIV(), iv)
                && Arrays.equals(decrypt.doFinal(fresh), TEXT);
    }

    private boolean ec() throws Exception {
        PublicKey key = store.getCertificate("fixture-ec").getPublicKey();
        Signature verifier = Signature.getInstance("SHA256withECDSA");
        verifier.initVerify(key);
        verifier.update(TEXT);
        boolean kept = verifier.verify(signed);
        Signature signer = Signature.getInstance("SHA256withECDSA");
        signer.initSign((PrivateKey) store.getKey("fixture-ec", null));
        signer.update(TEXT);
        byte[] fresh = signer.sign();
        verifier.initVerify(key);
        verifier.update(TEXT);
        boolean ok = verifier.verify(fresh);
        verifier.initVerify(key);
        verifier.update(new byte[] {0});
        return kept && ok && !verifier.verify(fresh);
    }

    // An RSA key for encryption only refuses to sign (KeyMint INCOMPATIBLE_PURPOSE).
    private String signRefused() throws Exception {
        KeyPairGenerator generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_RSA, "AndroidKeyStore");
        generator.initialize(new KeyGenParameterSpec.Builder("tmp-rsa-encrypt", KeyProperties.PURPOSE_ENCRYPT)
                .setKeySize(2048)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_RSA_OAEP)
                .setDigests(KeyProperties.DIGEST_SHA256)
                .build());
        KeyPair pair = generator.generateKeyPair();
        try {
            Signature signer = Signature.getInstance("SHA256withRSA");
            signer.initSign(pair.getPrivate());
            signer.update(TEXT);
            signer.sign();
            return "signed";
        } catch (java.security.InvalidKeyException e) {
            return chain(e).contains("internal Keystore code: -3") ? "ok" : outcome(e);
        }
    }

    // A changed GCM tag fails authentication.
    private String badTag() throws Exception {
        byte[] changed = sealed.clone();
        changed[changed.length - 1] ^= 1;
        Cipher decrypt = Cipher.getInstance("AES/GCM/NoPadding");
        decrypt.init(Cipher.DECRYPT_MODE, store.getKey("fixture-aes", null), new GCMParameterSpec(128, iv));
        try {
            decrypt.doFinal(changed);
            return "decrypted";
        } catch (javax.crypto.AEADBadTagException e) {
            return "ok";
        }
    }

    // Randomized encryption (the default): a caller-provided IV is refused.
    private String callerIvRefused() throws Exception {
        Cipher encrypt = Cipher.getInstance("AES/GCM/NoPadding");
        try {
            encrypt.init(Cipher.ENCRYPT_MODE, store.getKey("fixture-aes", null), new GCMParameterSpec(128, new byte[12]));
            encrypt.doFinal(TEXT);
            return "accepted";
        } catch (java.security.GeneralSecurityException e) {
            return chain(e).contains("Caller-provided IV not permitted") ? "ok" : outcome(e);
        }
    }

    // No secure lock screen and no biometrics: keys that need user
    // authentication are refused with the device's own errors.
    private String authRefused() throws Exception {
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        String biometric;
        try {
            generator.init(new KeyGenParameterSpec.Builder("tmp-auth",
                    KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .setUserAuthenticationRequired(true)
                    .build());
            generator.generateKey();
            biometric = "accepted";
        } catch (java.security.InvalidAlgorithmParameterException e) {
            biometric = chain(e).contains("At least one biometric must be enrolled") ? "ok" : outcome(e);
        }
        String credential;
        try {
            generator.init(new KeyGenParameterSpec.Builder("tmp-auth",
                    KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                    .setUserAuthenticationRequired(true)
                    .setUserAuthenticationParameters(30, KeyProperties.AUTH_DEVICE_CREDENTIAL)
                    .build());
            generator.generateKey();
            credential = "accepted";
        } catch (java.security.InvalidAlgorithmParameterException e) {
            credential = chain(e).contains("Secure lock screen must be enabled") ? "ok" : outcome(e);
        }
        return "ok".equals(biometric) && "ok".equals(credential) ? "ok" : biometric + "/" + credential;
    }

    // KeyInfo: a software key (never secure hardware) with the parameters it was made with.
    private String keyInfo() throws Exception {
        SecretKey aes = (SecretKey) store.getKey("fixture-aes", null);
        KeyInfo a = (KeyInfo) SecretKeyFactory.getInstance(aes.getAlgorithm(), "AndroidKeyStore").getKeySpec(aes, KeyInfo.class);
        PrivateKey ecKey = (PrivateKey) store.getKey("fixture-ec", null);
        KeyInfo e = java.security.KeyFactory.getInstance(ecKey.getAlgorithm(), "AndroidKeyStore").getKeySpec(ecKey, KeyInfo.class);
        String aesInfo = a.isInsideSecureHardware() + "," + a.getSecurityLevel() + "," + a.getKeySize() + "," + a.getPurposes()
                + "," + Arrays.toString(a.getBlockModes()) + "," + a.isUserAuthenticationRequired() + "," + a.getOrigin()
                + "," + a.getKeystoreAlias();
        String ecInfo = e.isInsideSecureHardware() + "," + e.getSecurityLevel() + "," + e.getKeySize() + "," + e.getPurposes()
                + "," + Arrays.toString(e.getDigests()) + "," + e.getOrigin();
        String expectedAes = "false," + KeyProperties.SECURITY_LEVEL_SOFTWARE + ",256,"
                + (KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT) + ",[GCM],false,"
                + KeyProperties.ORIGIN_GENERATED + ",fixture-aes";
        String expectedEc = "false," + KeyProperties.SECURITY_LEVEL_SOFTWARE + ",256,"
                + (KeyProperties.PURPOSE_SIGN | KeyProperties.PURPOSE_VERIFY) + ",[SHA-256]," + KeyProperties.ORIGIN_GENERATED;
        return expectedAes.equals(aesInfo) && expectedEc.equals(ecInfo) ? "ok" : (aesInfo + "/" + ecInfo).replace(' ', '_');
    }

    // A self-signed certificate (no attestation chain) for the EC key.
    private String certificate() throws Exception {
        Certificate[] chain = store.getCertificateChain("fixture-ec");
        X509Certificate leaf = (X509Certificate) chain[0];
        leaf.verify(leaf.getPublicKey());
        boolean self = leaf.getSubjectX500Principal().equals(leaf.getIssuerX500Principal());
        return chain.length == 1 && self && leaf.getExtensionValue("1.3.6.1.4.1.11129.2.1.17") == null ? "ok"
                : "chain=" + chain.length + ",self=" + self;
    }

    private String hmac() throws Exception {
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_HMAC_SHA256, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder("tmp-hmac", KeyProperties.PURPOSE_SIGN).build());
        SecretKey key = generator.generateKey();
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(key);
        byte[] first = mac.doFinal(TEXT);
        byte[] again = mac.doFinal(TEXT);
        byte[] other = mac.doFinal(new byte[] {0});
        return first.length == 32 && Arrays.equals(first, again) && !Arrays.equals(first, other) ? "ok" : "mismatch";
    }

    private String unauthenticated(String alias, String mode, String padding, String transformation) throws Exception {
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(mode)
                .setEncryptionPaddings(padding)
                .build());
        SecretKey key = generator.generateKey();
        Cipher encrypt = Cipher.getInstance(transformation);
        encrypt.init(Cipher.ENCRYPT_MODE, key);
        byte[] ciphertext = encrypt.doFinal(TEXT);
        Cipher decrypt = Cipher.getInstance(transformation);
        decrypt.init(Cipher.DECRYPT_MODE, key, new IvParameterSpec(encrypt.getIV()));
        return encrypt.getIV().length == 16 && Arrays.equals(decrypt.doFinal(ciphertext), TEXT) ? "ok" : "mismatch";
    }

    // RSA 2048: PKCS#1 and PSS signatures, OAEP and PKCS#1 encryption (the
    // public-key halves in software, as on a device).
    private String rsa() throws Exception {
        KeyPairGenerator generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_RSA, "AndroidKeyStore");
        generator.initialize(new KeyGenParameterSpec.Builder("tmp-rsa", KeyProperties.PURPOSE_SIGN
                | KeyProperties.PURPOSE_VERIFY | KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setKeySize(2048)
                .setDigests(KeyProperties.DIGEST_SHA256)
                .setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1, KeyProperties.SIGNATURE_PADDING_RSA_PSS)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_RSA_OAEP, KeyProperties.ENCRYPTION_PADDING_RSA_PKCS1)
                .build());
        KeyPair pair = generator.generateKeyPair();
        StringBuilder failed = new StringBuilder();
        for (String algorithm : new String[] {"SHA256withRSA", "SHA256withRSA/PSS"}) {
            Signature signer = Signature.getInstance(algorithm);
            signer.initSign(pair.getPrivate());
            signer.update(TEXT);
            byte[] signature = signer.sign();
            Signature verifier = Signature.getInstance(algorithm);
            verifier.initVerify(pair.getPublic());
            verifier.update(TEXT);
            if (!verifier.verify(signature)) {
                failed.append(algorithm).append(',');
            }
        }
        // OAEP as Android documents it for keystore keys: SHA-256, MGF1 with SHA-1.
        javax.crypto.spec.OAEPParameterSpec oaep = new javax.crypto.spec.OAEPParameterSpec("SHA-256", "MGF1",
                java.security.spec.MGF1ParameterSpec.SHA1, javax.crypto.spec.PSource.PSpecified.DEFAULT);
        for (String transformation : new String[] {"RSA/ECB/OAEPPadding", "RSA/ECB/PKCS1Padding"}) {
            boolean padded = transformation.contains("OAEP");
            Cipher encrypt = Cipher.getInstance(transformation);
            if (padded) {
                encrypt.init(Cipher.ENCRYPT_MODE, pair.getPublic(), oaep);
            } else {
                encrypt.init(Cipher.ENCRYPT_MODE, pair.getPublic());
            }
            byte[] ciphertext = encrypt.doFinal(TEXT);
            Cipher decrypt = Cipher.getInstance(transformation);
            if (padded) {
                decrypt.init(Cipher.DECRYPT_MODE, pair.getPrivate(), oaep);
            } else {
                decrypt.init(Cipher.DECRYPT_MODE, pair.getPrivate());
            }
            if (!Arrays.equals(decrypt.doFinal(ciphertext), TEXT)) {
                failed.append(transformation).append(',');
            }
        }
        return failed.length() == 0 ? "ok" : "failed:" + failed;
    }

    // ECDH with a keystore key agrees with the peer's software ECDH.
    private String ecdh() throws Exception {
        KeyPairGenerator generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, "AndroidKeyStore");
        generator.initialize(new KeyGenParameterSpec.Builder("tmp-ecdh", KeyProperties.PURPOSE_AGREE_KEY)
                .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                .build());
        KeyPair mine = generator.generateKeyPair();
        KeyPairGenerator software = KeyPairGenerator.getInstance("EC");
        software.initialize(new ECGenParameterSpec("secp256r1"));
        KeyPair peer = software.generateKeyPair();
        KeyAgreement agreement = KeyAgreement.getInstance("ECDH", "AndroidKeyStore");
        agreement.init(mine.getPrivate());
        agreement.doPhase(peer.getPublic(), true);
        byte[] secret = agreement.generateSecret();
        KeyAgreement other = KeyAgreement.getInstance("ECDH");
        other.init(peer.getPrivate());
        other.doPhase(mine.getPublic(), true);
        return secret.length == 32 && Arrays.equals(secret, other.generateSecret()) ? "ok" : "mismatch";
    }

    static void write(File files, String result) {
        try (FileOutputStream out = new FileOutputStream(new File(files, "keystore.txt"))) {
            out.write(result.getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            // Recorded only when the app can write its own files.
        }
    }
}
