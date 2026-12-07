// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.security.keymint.Algorithm;
import android.hardware.security.keymint.BlockMode;
import android.hardware.security.keymint.Digest;
import android.hardware.security.keymint.ErrorCode;
import android.hardware.security.keymint.KeyParameter;
import android.hardware.security.keymint.KeyPurpose;
import android.hardware.security.keymint.PaddingMode;
import android.hardware.security.keymint.Tag;
import android.os.Binder;
import android.os.IBinder;
import android.system.keystore2.IKeystoreOperation;

import java.security.GeneralSecurityException;
import java.security.Key;
import java.security.KeyFactory;
import java.security.MessageDigest;
import java.security.PrivateKey;
import java.security.Provider;
import java.security.PublicKey;
import java.security.SecureRandom;
import java.security.Security;
import java.security.Signature;
import java.security.spec.MGF1ParameterSpec;
import java.security.spec.X509EncodedKeySpec;
import java.util.ArrayList;
import java.util.List;

import javax.crypto.AEADBadTagException;
import javax.crypto.BadPaddingException;
import javax.crypto.Cipher;
import javax.crypto.IllegalBlockSizeException;
import javax.crypto.KeyAgreement;
import javax.crypto.Mac;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.IvParameterSpec;
import javax.crypto.spec.OAEPParameterSpec;
import javax.crypto.spec.PSource;

/**
 * Host side of {@code IKeystoreOperation}: one begun KeyMint operation
 * (cipher, MAC, signature or key agreement) on a key of {@link HostKeystore},
 * run with the platform's providers (Conscrypt/BoringSSL as AndroidOpenSSL).
 * {@link #begin} checks the begin parameters against the key's
 * authorizations as KeyMint does: the purpose, block mode, padding, digest,
 * MAC length and caller nonce must all be authorized, and the key must be
 * within its validity dates. Public-key operations (encrypt, verify) are not
 * offered, as in KeyMint: the original provider does them in software.
 * After finish, abort or any error the operation is gone
 * (INVALID_OPERATION_HANDLE).
 */
final class HostKeystoreOperation extends IKeystoreOperation.Default {
    private final Binder binder = new Binder(IKeystoreOperation.DESCRIPTOR);
    private final HostKeystore keystore;
    private final long keyId;
    private final List<KeyParameter> beginResult = new ArrayList<KeyParameter>();
    private int purpose;
    private Cipher cipher;
    private boolean aead;
    private boolean dataStarted;
    private Mac mac;
    private int macBytes;
    private int minMacBytes;
    private Signature signature;
    private Cipher rawRsa;
    private java.io.ByteArrayOutputStream rawInput;
    private KeyAgreement agreement;
    private String agreementAlgorithm;
    private boolean done;

    private HostKeystoreOperation(HostKeystore keystore, long keyId) {
        this.keystore = keystore;
        this.keyId = keyId;
        binder.attachInterface(this, IKeystoreOperation.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int getInterfaceVersion() {
        return IKeystoreOperation.VERSION;
    }

    @Override
    public String getInterfaceHash() {
        return IKeystoreOperation.HASH;
    }

    KeyParameter[] beginResult() {
        return beginResult.toArray(new KeyParameter[0]);
    }

    private static android.os.ServiceSpecificException error(int code, String message) {
        return HostKeystoreParams.error(code, message);
    }

    /** The platform provider (Conscrypt) when it is installed. */
    static Provider platform() {
        return Security.getProvider("AndroidOpenSSL");
    }

    static Cipher cipher(String transformation) throws GeneralSecurityException {
        Provider p = platform();
        return p != null ? Cipher.getInstance(transformation, p) : Cipher.getInstance(transformation);
    }

    static Signature signature(String algorithm) throws GeneralSecurityException {
        Provider p = platform();
        return p != null ? Signature.getInstance(algorithm, p) : Signature.getInstance(algorithm);
    }

    private static Mac mac(String algorithm) throws GeneralSecurityException {
        Provider p = platform();
        return p != null ? Mac.getInstance(algorithm, p) : Mac.getInstance(algorithm);
    }

    private static boolean authorized(KeyParameter[] key, int tag, long value) {
        return HostKeystoreParams.hasValue(key, tag, value);
    }

    // ----- begin -----

    static HostKeystoreOperation begin(HostKeystore keystore, long keyId, String alias, KeyParameter[] key, Key secret,
            KeyParameter[] params, SecureRandom random) {
        int purpose = (int) HostKeystoreParams.single(params, Tag.PURPOSE, ErrorCode.UNSUPPORTED_PURPOSE, "Purpose");
        if (!authorized(key, Tag.PURPOSE, purpose)) {
            throw error(ErrorCode.INCOMPATIBLE_PURPOSE, "Key not authorized for purpose " + purpose);
        }
        int algorithm = (int) HostKeystoreParams.get(key, Tag.ALGORITHM, -1);
        long requested = HostKeystoreParams.get(params, Tag.ALGORITHM, algorithm);
        if (requested != algorithm) {
            throw error(ErrorCode.INCOMPATIBLE_ALGORITHM, "Key algorithm differs");
        }
        long now = System.currentTimeMillis();
        long active = HostKeystoreParams.get(key, Tag.ACTIVE_DATETIME, Long.MIN_VALUE);
        if (now < active) {
            throw error(ErrorCode.KEY_NOT_YET_VALID, "Key not yet valid");
        }
        if (purpose == KeyPurpose.ENCRYPT || purpose == KeyPurpose.SIGN) {
            if (now > HostKeystoreParams.get(key, Tag.ORIGINATION_EXPIRE_DATETIME, Long.MAX_VALUE)) {
                throw error(ErrorCode.KEY_EXPIRED, "Key expired for origination");
            }
        } else if (purpose == KeyPurpose.DECRYPT || purpose == KeyPurpose.VERIFY) {
            if (now > HostKeystoreParams.get(key, Tag.USAGE_EXPIRE_DATETIME, Long.MAX_VALUE)) {
                throw error(ErrorCode.KEY_EXPIRED, "Key expired for consumption");
            }
        }
        // Keys bound to a user authentication cannot be used: no lock screen
        // credential or biometric exists to authenticate (the framework
        // already refuses to create such keys, see HostGateKeeper).
        if (HostKeystoreParams.has(key, Tag.USER_SECURE_ID) && !HostKeystoreParams.has(key, Tag.NO_AUTH_REQUIRED)) {
            throw error(ErrorCode.KEY_USER_NOT_AUTHENTICATED, "User not authenticated");
        }
        HostKeystoreOperation op = new HostKeystoreOperation(keystore, keyId);
        op.purpose = purpose;
        try {
            switch (algorithm) {
                case Algorithm.AES: op.beginAes(key, secret, params, random); break;
                case Algorithm.HMAC: op.beginHmac(key, secret, params); break;
                case Algorithm.EC: op.beginEc(key, (PrivateKey) secret, params); break;
                case Algorithm.RSA: op.beginRsa(key, (PrivateKey) secret, params); break;
                default: throw error(ErrorCode.UNSUPPORTED_ALGORITHM, "Unsupported algorithm " + algorithm);
            }
        } catch (GeneralSecurityException e) {
            throw error(ErrorCode.UNKNOWN_ERROR, "Operation cannot begin: " + e);
        }
        HostLog.record("keystore.begin " + alias + " purpose=" + purpose);
        return op;
    }

    private void beginAes(KeyParameter[] key, Key secret, KeyParameter[] params, SecureRandom random)
            throws GeneralSecurityException {
        if (purpose != KeyPurpose.ENCRYPT && purpose != KeyPurpose.DECRYPT) {
            throw error(ErrorCode.UNSUPPORTED_PURPOSE, "AES keys only encrypt and decrypt");
        }
        int mode = (int) HostKeystoreParams.single(params, Tag.BLOCK_MODE, ErrorCode.UNSUPPORTED_BLOCK_MODE, "Block mode");
        if (!authorized(key, Tag.BLOCK_MODE, mode)) {
            throw error(ErrorCode.INCOMPATIBLE_BLOCK_MODE, "Key not authorized for block mode " + mode);
        }
        int padding = (int) HostKeystoreParams.single(params, Tag.PADDING, ErrorCode.UNSUPPORTED_PADDING_MODE, "Padding");
        if (!authorized(key, Tag.PADDING, padding)) {
            throw error(ErrorCode.INCOMPATIBLE_PADDING_MODE, "Key not authorized for padding " + padding);
        }
        if (padding != PaddingMode.NONE && (padding != PaddingMode.PKCS7 || mode == BlockMode.GCM || mode == BlockMode.CTR)) {
            throw error(ErrorCode.INCOMPATIBLE_PADDING_MODE, "Padding " + padding + " with block mode " + mode);
        }
        boolean encrypt = purpose == KeyPurpose.ENCRYPT;
        int nonceBytes = mode == BlockMode.GCM ? 12 : mode == BlockMode.ECB ? 0 : 16;
        byte[] nonce = HostKeystoreParams.blob(params, Tag.NONCE);
        if (nonceBytes == 0) {
            if (nonce != null) {
                throw error(ErrorCode.INVALID_NONCE, "ECB takes no nonce");
            }
        } else if (nonce != null) {
            // A caller-provided IV is refused unless the key allows it
            // (KeyGenParameterSpec.setRandomizedEncryptionRequired(false)).
            if (encrypt && !HostKeystoreParams.has(key, Tag.CALLER_NONCE)) {
                throw error(ErrorCode.CALLER_NONCE_PROHIBITED, "Caller nonce not permitted");
            }
            if (nonce.length != nonceBytes) {
                throw error(ErrorCode.INVALID_NONCE, "Nonce must be " + nonceBytes + " bytes");
            }
        } else if (encrypt) {
            nonce = new byte[nonceBytes];
            random.nextBytes(nonce);
            beginResult.add(HostKeystoreParams.blobParam(Tag.NONCE, nonce));
        } else {
            throw error(ErrorCode.MISSING_NONCE, "Decryption needs the nonce");
        }
        int opmode = encrypt ? Cipher.ENCRYPT_MODE : Cipher.DECRYPT_MODE;
        switch (mode) {
            case BlockMode.GCM: {
                long macLength = HostKeystoreParams.get(params, Tag.MAC_LENGTH, -1);
                if (macLength == -1) {
                    throw error(ErrorCode.MISSING_MAC_LENGTH, "GCM needs a MAC length");
                }
                if (macLength % 8 != 0 || macLength > 128 || macLength < 96) {
                    throw error(ErrorCode.UNSUPPORTED_MAC_LENGTH, "GCM MAC length " + macLength);
                }
                if (macLength < HostKeystoreParams.get(key, Tag.MIN_MAC_LENGTH, 128)) {
                    throw error(ErrorCode.INVALID_MAC_LENGTH, "MAC length below the key's minimum");
                }
                cipher = cipher("AES/GCM/NoPadding");
                cipher.init(opmode, secret, new GCMParameterSpec((int) macLength, nonce));
                aead = true;
                break;
            }
            case BlockMode.CBC:
                cipher = cipher(padding == PaddingMode.PKCS7 ? "AES/CBC/PKCS5Padding" : "AES/CBC/NoPadding");
                cipher.init(opmode, secret, new IvParameterSpec(nonce));
                break;
            case BlockMode.CTR:
                cipher = cipher("AES/CTR/NoPadding");
                cipher.init(opmode, secret, new IvParameterSpec(nonce));
                break;
            case BlockMode.ECB:
                cipher = cipher(padding == PaddingMode.PKCS7 ? "AES/ECB/PKCS5Padding" : "AES/ECB/NoPadding");
                cipher.init(opmode, secret);
                break;
            default:
                throw error(ErrorCode.UNSUPPORTED_BLOCK_MODE, "Block mode " + mode);
        }
    }

    private void beginHmac(KeyParameter[] key, Key secret, KeyParameter[] params) throws GeneralSecurityException {
        if (purpose != KeyPurpose.SIGN && purpose != KeyPurpose.VERIFY) {
            throw error(ErrorCode.UNSUPPORTED_PURPOSE, "HMAC keys only sign and verify");
        }
        long digest = HostKeystoreParams.single(params, Tag.DIGEST, ErrorCode.UNSUPPORTED_DIGEST, "Digest");
        if (!authorized(key, Tag.DIGEST, digest)) {
            throw error(ErrorCode.INCOMPATIBLE_DIGEST, "Key not authorized for digest " + digest);
        }
        int bits = HostKeystoreParams.digestBits(digest);
        minMacBytes = (int) HostKeystoreParams.get(key, Tag.MIN_MAC_LENGTH, bits) / 8;
        if (purpose == KeyPurpose.SIGN) {
            long macLength = HostKeystoreParams.get(params, Tag.MAC_LENGTH, -1);
            if (macLength == -1) {
                throw error(ErrorCode.MISSING_MAC_LENGTH, "HMAC signing needs a MAC length");
            }
            if (macLength % 8 != 0 || macLength > bits) {
                throw error(ErrorCode.UNSUPPORTED_MAC_LENGTH, "HMAC MAC length " + macLength);
            }
            if (macLength / 8 < minMacBytes) {
                throw error(ErrorCode.INVALID_MAC_LENGTH, "MAC length below the key's minimum");
            }
            macBytes = (int) macLength / 8;
        }
        mac = mac("Hmac" + HostKeystoreParams.digestPrefix(digest));
        mac.init(secret);
    }

    private void beginEc(KeyParameter[] key, PrivateKey secret, KeyParameter[] params) throws GeneralSecurityException {
        if (purpose == KeyPurpose.AGREE_KEY) {
            Provider p = platform();
            agreement = p != null ? KeyAgreement.getInstance("ECDH", p) : KeyAgreement.getInstance("ECDH");
            agreement.init(secret);
            agreementAlgorithm = "EC";
            return;
        }
        if (purpose != KeyPurpose.SIGN) {
            throw error(ErrorCode.UNSUPPORTED_PURPOSE, "EC public-key operations are done by the caller");
        }
        long digest = HostKeystoreParams.single(params, Tag.DIGEST, ErrorCode.UNSUPPORTED_DIGEST, "Digest");
        if (!authorized(key, Tag.DIGEST, digest)) {
            throw error(ErrorCode.INCOMPATIBLE_DIGEST, "Key not authorized for digest " + digest);
        }
        String prefix = digest == Digest.NONE ? "NONE" : HostKeystoreParams.digestPrefix(digest);
        if (prefix == null) {
            throw error(ErrorCode.UNSUPPORTED_DIGEST, "Digest " + digest);
        }
        signature = signature(prefix + "withECDSA");
        signature.initSign(secret);
    }

    private void beginRsa(KeyParameter[] key, PrivateKey secret, KeyParameter[] params) throws GeneralSecurityException {
        if (purpose != KeyPurpose.SIGN && purpose != KeyPurpose.DECRYPT) {
            throw error(ErrorCode.UNSUPPORTED_PURPOSE, "RSA public-key operations are done by the caller");
        }
        int padding = (int) HostKeystoreParams.single(params, Tag.PADDING, ErrorCode.UNSUPPORTED_PADDING_MODE, "Padding");
        boolean signing = purpose == KeyPurpose.SIGN;
        boolean fits = signing
                ? padding == PaddingMode.NONE || padding == PaddingMode.RSA_PKCS1_1_5_SIGN || padding == PaddingMode.RSA_PSS
                : padding == PaddingMode.NONE || padding == PaddingMode.RSA_OAEP || padding == PaddingMode.RSA_PKCS1_1_5_ENCRYPT;
        if (!fits) {
            throw error(ErrorCode.UNSUPPORTED_PADDING_MODE, "Padding " + padding + " for purpose " + purpose);
        }
        if (!authorized(key, Tag.PADDING, padding)) {
            throw error(ErrorCode.INCOMPATIBLE_PADDING_MODE, "Key not authorized for padding " + padding);
        }
        long digest = HostKeystoreParams.get(params, Tag.DIGEST, Digest.NONE);
        boolean digestUsed = signing || padding == PaddingMode.RSA_OAEP;
        if (digestUsed && !authorized(key, Tag.DIGEST, digest)) {
            throw error(ErrorCode.INCOMPATIBLE_DIGEST, "Key not authorized for digest " + digest);
        }
        if (signing) {
            if (padding == PaddingMode.NONE) {
                if (digest != Digest.NONE) {
                    throw error(ErrorCode.INCOMPATIBLE_DIGEST, "Unpadded RSA signing takes no digest");
                }
                rawRsa = cipher("RSA/ECB/NoPadding");
                rawRsa.init(Cipher.ENCRYPT_MODE, secret);
                rawInput = new java.io.ByteArrayOutputStream();
                return;
            }
            String prefix = digest == Digest.NONE ? "NONE" : HostKeystoreParams.digestPrefix(digest);
            if (prefix == null || (padding == PaddingMode.RSA_PSS && digest == Digest.NONE)) {
                throw error(ErrorCode.INCOMPATIBLE_DIGEST, "Digest " + digest + " with padding " + padding);
            }
            if (padding == PaddingMode.RSA_PSS) {
                // MGF1 with the message digest, salt as long as the digest (KeyMint).
                String name = HostKeystoreParams.digestName(digest);
                try {
                    signature = signature(prefix + "withRSA/PSS");
                    signature.initSign(secret);
                    return;
                } catch (java.security.NoSuchAlgorithmException | java.security.InvalidKeyException e) {
                    // Without Conscrypt: the standard name with explicit parameters.
                    signature = signature("RSASSA-PSS");
                    signature.initSign(secret);
                    signature.setParameter(new java.security.spec.PSSParameterSpec(name, "MGF1",
                            new MGF1ParameterSpec(name), HostKeystoreParams.digestBits(digest) / 8, 1));
                    return;
                }
            } else {
                signature = signature(prefix + "withRSA");
            }
            signature.initSign(secret);
            return;
        }
        switch (padding) {
            case PaddingMode.RSA_OAEP: {
                String name = HostKeystoreParams.digestName(digest);
                if (name == null || digest == Digest.MD5) {
                    throw error(ErrorCode.INCOMPATIBLE_DIGEST, "OAEP needs a SHA digest");
                }
                long mgf = HostKeystoreParams.get(params, Tag.RSA_OAEP_MGF_DIGEST, Digest.SHA1);
                if (HostKeystoreParams.has(params, Tag.RSA_OAEP_MGF_DIGEST)
                        && !authorized(key, Tag.RSA_OAEP_MGF_DIGEST, mgf)) {
                    throw error(ErrorCode.INCOMPATIBLE_MGF_DIGEST, "Key not authorized for MGF1 digest " + mgf);
                }
                String mgfName = HostKeystoreParams.digestName(mgf);
                if (mgfName == null || mgf == Digest.MD5) {
                    throw error(ErrorCode.UNSUPPORTED_MGF_DIGEST, "MGF1 digest " + mgf);
                }
                cipher = cipher("RSA/ECB/OAEPPadding");
                cipher.init(Cipher.DECRYPT_MODE, secret, new OAEPParameterSpec(name, "MGF1",
                        new MGF1ParameterSpec(mgfName), PSource.PSpecified.DEFAULT));
                break;
            }
            case PaddingMode.RSA_PKCS1_1_5_ENCRYPT:
                cipher = cipher("RSA/ECB/PKCS1Padding");
                cipher.init(Cipher.DECRYPT_MODE, secret);
                break;
            default:
                cipher = cipher("RSA/ECB/NoPadding");
                cipher.init(Cipher.DECRYPT_MODE, secret);
                break;
        }
    }

    // ----- IKeystoreOperation -----

    private void check() {
        if (done) {
            throw error(ErrorCode.INVALID_OPERATION_HANDLE, "Operation finished or aborted");
        }
    }

    private android.os.ServiceSpecificException fail(int code, String message) {
        done = true;
        return error(code, message);
    }

    @Override
    public void updateAad(byte[] input) {
        synchronized (this) {
            check();
            if (!aead) {
                throw fail(ErrorCode.INVALID_TAG, "Associated data needs GCM");
            }
            if (dataStarted) {
                throw fail(ErrorCode.INVALID_TAG, "Associated data after data");
            }
            if (input != null && input.length > 0) {
                cipher.updateAAD(input);
            }
        }
    }

    @Override
    public byte[] update(byte[] input) {
        synchronized (this) {
            check();
            if (input == null || input.length == 0) {
                return null;
            }
            dataStarted = true;
            try {
                if (cipher != null) {
                    byte[] out = cipher.update(input);
                    return out == null ? new byte[0] : out;
                }
                if (mac != null) {
                    mac.update(input);
                } else if (signature != null) {
                    signature.update(input);
                } else if (rawInput != null) {
                    rawInput.write(input, 0, input.length);
                } else if (agreement != null) {
                    throw fail(ErrorCode.INVALID_ARGUMENT, "Key agreement takes the peer key in finish");
                }
                return null;
            } catch (GeneralSecurityException | RuntimeException e) {
                if (e instanceof android.os.ServiceSpecificException) {
                    throw (android.os.ServiceSpecificException) e;
                }
                throw fail(ErrorCode.UNKNOWN_ERROR, "Update failed: " + e);
            }
        }
    }

    @Override
    public byte[] finish(byte[] input, byte[] signed) {
        byte[] result;
        synchronized (this) {
            check();
            done = true;
            byte[] in = input == null ? new byte[0] : input;
            try {
                if (cipher != null) {
                    result = cipher.doFinal(in);
                } else if (mac != null) {
                    byte[] full = mac.doFinal(in);
                    if (purpose == KeyPurpose.SIGN) {
                        result = java.util.Arrays.copyOf(full, macBytes);
                    } else {
                        if (signed == null || signed.length < minMacBytes || signed.length > full.length) {
                            throw error(ErrorCode.INVALID_MAC_LENGTH, "MAC length");
                        }
                        if (!MessageDigest.isEqual(java.util.Arrays.copyOf(full, signed.length), signed)) {
                            throw error(ErrorCode.VERIFICATION_FAILED, "MAC verification failed");
                        }
                        result = null;
                    }
                } else if (signature != null) {
                    signature.update(in);
                    result = signature.sign();
                } else if (rawInput != null) {
                    rawInput.write(in, 0, in.length);
                    result = rawRsa.doFinal(rawInput.toByteArray());
                } else if (agreement != null) {
                    PublicKey peer = KeyFactory.getInstance(agreementAlgorithm).generatePublic(new X509EncodedKeySpec(in));
                    agreement.doPhase(peer, true);
                    result = agreement.generateSecret();
                } else {
                    throw error(ErrorCode.UNKNOWN_ERROR, "No operation");
                }
            } catch (AEADBadTagException e) {
                throw error(ErrorCode.VERIFICATION_FAILED, "Authentication tag mismatch");
            } catch (BadPaddingException e) {
                throw error(ErrorCode.INVALID_ARGUMENT, "Bad padding");
            } catch (IllegalBlockSizeException e) {
                throw error(ErrorCode.INVALID_INPUT_LENGTH, "Input length");
            } catch (java.security.spec.InvalidKeySpecException | java.security.InvalidKeyException e) {
                throw error(ErrorCode.INVALID_ARGUMENT, "Peer key: " + e);
            } catch (GeneralSecurityException | RuntimeException e) {
                if (e instanceof android.os.ServiceSpecificException) {
                    throw (android.os.ServiceSpecificException) e;
                }
                throw error(ErrorCode.UNKNOWN_ERROR, "Finish failed: " + e);
            }
        }
        keystore.used(keyId);
        return result;
    }

    @Override
    public void abort() {
        synchronized (this) {
            check();
            done = true;
        }
    }
}
