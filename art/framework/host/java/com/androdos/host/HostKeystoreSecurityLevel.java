// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.security.keymint.Algorithm;
import android.hardware.security.keymint.BlockMode;
import android.hardware.security.keymint.Digest;
import android.hardware.security.keymint.EcCurve;
import android.hardware.security.keymint.ErrorCode;
import android.hardware.security.keymint.KeyOrigin;
import android.hardware.security.keymint.KeyParameter;
import android.hardware.security.keymint.KeyPurpose;
import android.hardware.security.keymint.PaddingMode;
import android.hardware.security.keymint.Tag;
import android.os.Binder;
import android.os.IBinder;
import android.system.keystore2.AuthenticatorSpec;
import android.system.keystore2.CreateOperationResponse;
import android.system.keystore2.EphemeralStorageKeyResponse;
import android.system.keystore2.IKeystoreSecurityLevel;
import android.system.keystore2.KeyDescriptor;
import android.system.keystore2.KeyMetadata;
import android.system.keystore2.ResponseCode;

import java.math.BigInteger;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.SecureRandom;
import java.security.interfaces.ECPrivateKey;
import java.security.interfaces.RSAPrivateCrtKey;
import java.security.interfaces.RSAPrivateKey;
import java.security.spec.ECGenParameterSpec;
import java.security.spec.PKCS8EncodedKeySpec;
import java.security.spec.RSAKeyGenParameterSpec;
import java.util.ArrayList;
import java.util.List;

import javax.crypto.spec.SecretKeySpec;

/**
 * Host side of {@code IKeystoreSecurityLevel}: the software KeyMint behind
 * {@link HostKeystore}. Generates and imports AES, HMAC, EC (P-224/256/384/521)
 * and RSA keys with the platform providers, checks the key parameters as
 * KeyMint does (sizes, purposes, block modes, paddings, digests, MAC lengths,
 * caller nonces) and starts operations ({@link HostKeystoreOperation}).
 * Every key it makes is a SOFTWARE key; tags that need hardware it does not
 * have (rollback resistance, user presence, protected confirmation, early
 * boot, storage keys, device ID attestation) are refused.
 */
final class HostKeystoreSecurityLevel extends IKeystoreSecurityLevel.Default {
    private final Binder binder = new Binder(IKeystoreSecurityLevel.DESCRIPTOR);
    private final HostKeystore keystore;
    // Made on first use: the providers the app process starts with may not
    // offer SecureRandom (the hosted profile, before Conscrypt loads), and
    // registering the keystore must not fail the app; only its use does.
    private final Object randomLock = new Object();
    private SecureRandom random;

    private SecureRandom random() {
        synchronized (randomLock) {
            if (random == null) {
                random = new SecureRandom();
            }
            return random;
        }
    }

    /** Tags kept out of a key's characteristics (generation inputs, per-operation tags). */
    private static final int[] NOT_CHARACTERISTICS = {Tag.CERTIFICATE_SERIAL, Tag.CERTIFICATE_SUBJECT,
            Tag.CERTIFICATE_NOT_BEFORE, Tag.CERTIFICATE_NOT_AFTER, Tag.ATTESTATION_CHALLENGE,
            Tag.ATTESTATION_APPLICATION_ID, Tag.INCLUDE_UNIQUE_ID, Tag.NONCE, Tag.MAC_LENGTH, Tag.ASSOCIATED_DATA,
            Tag.ORIGIN, Tag.CREATION_DATETIME, Tag.APPLICATION_ID, Tag.APPLICATION_DATA, Tag.UNIQUE_ID,
            Tag.CONFIRMATION_TOKEN, Tag.RESET_SINCE_ID_ROTATION, Tag.ROOT_OF_TRUST, Tag.OS_VERSION,
            Tag.OS_PATCHLEVEL, Tag.VENDOR_PATCHLEVEL, Tag.BOOT_PATCHLEVEL, Tag.MODULE_HASH};
    /** Device ID attestation: never made here. */
    private static final int[] ID_ATTESTATION = {Tag.ATTESTATION_ID_BRAND, Tag.ATTESTATION_ID_DEVICE,
            Tag.ATTESTATION_ID_PRODUCT, Tag.ATTESTATION_ID_SERIAL, Tag.ATTESTATION_ID_IMEI, Tag.ATTESTATION_ID_MEID,
            Tag.ATTESTATION_ID_MANUFACTURER, Tag.ATTESTATION_ID_MODEL, Tag.ATTESTATION_ID_SECOND_IMEI,
            Tag.DEVICE_UNIQUE_ATTESTATION};

    HostKeystoreSecurityLevel(HostKeystore keystore) {
        this.keystore = keystore;
        binder.attachInterface(this, IKeystoreSecurityLevel.DESCRIPTOR);
    }

    @Override
    public IBinder asBinder() {
        return binder;
    }

    @Override
    public int getInterfaceVersion() {
        return IKeystoreSecurityLevel.VERSION;
    }

    @Override
    public String getInterfaceHash() {
        return IKeystoreSecurityLevel.HASH;
    }

    private static android.os.ServiceSpecificException error(int code, String message) {
        return HostKeystoreParams.error(code, message);
    }

    // ----- Key generation and import -----

    @Override
    public KeyMetadata generateKey(KeyDescriptor key, KeyDescriptor attestationKey, KeyParameter[] params, int flags,
            byte[] entropy) {
        int algorithm = (int) HostKeystoreParams.single(params, Tag.ALGORITHM, ErrorCode.UNSUPPORTED_ALGORITHM,
                "Algorithm");
        List<KeyParameter> characteristics = check(params, algorithm);
        byte[] material;
        byte[] certificate = null;
        java.security.Key parsed;
        try {
            switch (algorithm) {
                case Algorithm.AES:
                case Algorithm.HMAC: {
                    int bits = (int) HostKeystoreParams.get(params, Tag.KEY_SIZE, -1);
                    material = new byte[bits / 8];
                    random().nextBytes(material);
                    parsed = new SecretKeySpec(material, secretAlgorithm(algorithm, characteristics));
                    break;
                }
                case Algorithm.EC: {
                    KeyPairGenerator generator = KeyPairGenerator.getInstance("EC");
                    generator.initialize(new ECGenParameterSpec(curveName(curveOf(characteristics))), random());
                    KeyPair pair = generator.generateKeyPair();
                    material = pair.getPrivate().getEncoded();
                    certificate = HostKeystoreParams.selfSigned(pair.getPrivate(), pair.getPublic(), params);
                    parsed = pair.getPrivate();
                    break;
                }
                case Algorithm.RSA: {
                    int bits = (int) HostKeystoreParams.get(characteristics.toArray(new KeyParameter[0]), Tag.KEY_SIZE, -1);
                    long exponent = HostKeystoreParams.get(params, Tag.RSA_PUBLIC_EXPONENT, 65537);
                    KeyPairGenerator generator = KeyPairGenerator.getInstance("RSA");
                    generator.initialize(new RSAKeyGenParameterSpec(bits, BigInteger.valueOf(exponent)), random());
                    KeyPair pair = generator.generateKeyPair();
                    material = pair.getPrivate().getEncoded();
                    certificate = HostKeystoreParams.selfSigned(pair.getPrivate(), pair.getPublic(), params);
                    parsed = pair.getPrivate();
                    break;
                }
                default:
                    throw error(ErrorCode.UNSUPPORTED_ALGORITHM, "Unsupported algorithm " + algorithm);
            }
        } catch (GeneralSecurityException e) {
            throw error(ErrorCode.UNKNOWN_ERROR, "Key generation failed: " + e);
        }
        characteristics.add(HostKeystoreParams.enumParam(Tag.ORIGIN, KeyOrigin.GENERATED));
        characteristics.add(HostKeystoreParams.dateParam(Tag.CREATION_DATETIME, System.currentTimeMillis()));
        synchronized (keystore) {
            HostKeystore.Entry e = keystore.store(key, characteristics.toArray(new KeyParameter[0]), material,
                    certificate, parsed);
            HostLog.record("keystore.generate " + e.alias + " algorithm=" + algorithm);
            return keystore.metadata(e);
        }
    }

    @Override
    public KeyMetadata importKey(KeyDescriptor key, KeyDescriptor attestationKey, KeyParameter[] params, int flags,
            byte[] keyData) {
        int algorithm = (int) HostKeystoreParams.single(params, Tag.ALGORITHM, ErrorCode.UNSUPPORTED_ALGORITHM,
                "Algorithm");
        if (keyData == null || keyData.length == 0) {
            throw error(ErrorCode.INVALID_ARGUMENT, "No key data");
        }
        List<KeyParameter> given = new ArrayList<KeyParameter>();
        for (KeyParameter p : params) {
            given.add(p);
        }
        byte[] material;
        byte[] certificate = null;
        java.security.Key parsed;
        try {
            switch (algorithm) {
                case Algorithm.AES:
                case Algorithm.HMAC: {
                    // keystore2 imports symmetric keys in RAW format.
                    int bits = keyData.length * 8;
                    long size = HostKeystoreParams.get(params, Tag.KEY_SIZE, -1);
                    if (size != -1 && size != bits) {
                        throw error(ErrorCode.IMPORT_PARAMETER_MISMATCH, "Key size differs from the key data");
                    }
                    if (size == -1) {
                        given.add(HostKeystoreParams.intParam(Tag.KEY_SIZE, bits));
                    }
                    material = keyData.clone();
                    parsed = null;
                    break;
                }
                case Algorithm.EC:
                case Algorithm.RSA: {
                    // Asymmetric keys come as PKCS#8.
                    PrivateKey privateKey = KeyFactory.getInstance(algorithm == Algorithm.EC ? "EC" : "RSA")
                            .generatePrivate(new PKCS8EncodedKeySpec(keyData));
                    int bits;
                    if (privateKey instanceof ECPrivateKey) {
                        bits = ((ECPrivateKey) privateKey).getParams().getCurve().getField().getFieldSize();
                        int curve = curveForSize(bits);
                        long givenCurve = HostKeystoreParams.get(params, Tag.EC_CURVE, -1);
                        if (curve < 0 || (givenCurve != -1 && givenCurve != curve)) {
                            throw error(ErrorCode.IMPORT_PARAMETER_MISMATCH, "EC curve differs from the key data");
                        }
                        if (givenCurve == -1) {
                            given.add(HostKeystoreParams.enumParam(Tag.EC_CURVE, curve));
                        }
                    } else if (privateKey instanceof RSAPrivateKey) {
                        bits = ((RSAPrivateKey) privateKey).getModulus().bitLength();
                        if (privateKey instanceof RSAPrivateCrtKey) {
                            long exponent = ((RSAPrivateCrtKey) privateKey).getPublicExponent().longValue();
                            long givenExponent = HostKeystoreParams.get(params, Tag.RSA_PUBLIC_EXPONENT, -1);
                            if (givenExponent != -1 && givenExponent != exponent) {
                                throw error(ErrorCode.IMPORT_PARAMETER_MISMATCH, "RSA exponent differs from the key data");
                            }
                            if (givenExponent == -1) {
                                given.add(HostKeystoreParams.longParam(Tag.RSA_PUBLIC_EXPONENT, exponent));
                            }
                        }
                    } else {
                        throw error(ErrorCode.INCOMPATIBLE_ALGORITHM, "Key data is not an " + algorithm + " key");
                    }
                    long size = HostKeystoreParams.get(params, Tag.KEY_SIZE, -1);
                    if (size != -1 && size != bits) {
                        throw error(ErrorCode.IMPORT_PARAMETER_MISMATCH, "Key size differs from the key data");
                    }
                    if (size == -1) {
                        given.add(HostKeystoreParams.intParam(Tag.KEY_SIZE, bits));
                    }
                    material = privateKey.getEncoded();
                    PublicKey publicKey = HostKeystoreParams.publicKeyOf(privateKey);
                    if (publicKey != null) {
                        certificate = HostKeystoreParams.selfSigned(privateKey, publicKey, params);
                    }
                    parsed = privateKey;
                    break;
                }
                default:
                    throw error(ErrorCode.UNSUPPORTED_ALGORITHM, "Unsupported algorithm " + algorithm);
            }
        } catch (GeneralSecurityException | IllegalArgumentException e) {
            throw error(ErrorCode.INVALID_ARGUMENT, "Key data cannot be imported: " + e);
        }
        KeyParameter[] all = given.toArray(new KeyParameter[0]);
        List<KeyParameter> characteristics = check(all, algorithm);
        if (parsed == null) {
            parsed = new SecretKeySpec(material, secretAlgorithm(algorithm, characteristics));
        }
        characteristics.add(HostKeystoreParams.enumParam(Tag.ORIGIN, KeyOrigin.IMPORTED));
        characteristics.add(HostKeystoreParams.dateParam(Tag.CREATION_DATETIME, System.currentTimeMillis()));
        synchronized (keystore) {
            HostKeystore.Entry e = keystore.store(key, characteristics.toArray(new KeyParameter[0]), material,
                    certificate, parsed);
            HostLog.record("keystore.import " + e.alias + " algorithm=" + algorithm);
            return keystore.metadata(e);
        }
    }

    @Override
    public KeyMetadata importWrappedKey(KeyDescriptor key, KeyDescriptor wrappingKey, byte[] maskingKey,
            KeyParameter[] params, AuthenticatorSpec[] authenticators) {
        throw error(ErrorCode.UNIMPLEMENTED, "Secure key import needs a secure element");
    }

    @Override
    public EphemeralStorageKeyResponse convertStorageKeyToEphemeral(KeyDescriptor storageKey) {
        throw error(ErrorCode.STORAGE_KEY_UNSUPPORTED, "No storage keys");
    }

    @Override
    public void deleteKey(KeyDescriptor key) {
        throw error(ResponseCode.INVALID_ARGUMENT, "No BLOB keys are issued here");
    }

    /**
     * Checks generation/import parameters as KeyMint does and returns the
     * key's characteristics (without ORIGIN and CREATION_DATETIME).
     */
    private static List<KeyParameter> check(KeyParameter[] params, int algorithm) {
        for (int tag : ID_ATTESTATION) {
            if (HostKeystoreParams.has(params, tag)) {
                throw error(ErrorCode.CANNOT_ATTEST_IDS, "Device IDs cannot be attested");
            }
        }
        if (HostKeystoreParams.has(params, Tag.ROLLBACK_RESISTANCE)) {
            throw error(ErrorCode.ROLLBACK_RESISTANCE_UNAVAILABLE, "No rollback resistance");
        }
        if (HostKeystoreParams.has(params, Tag.EARLY_BOOT_ONLY)) {
            throw error(ErrorCode.EARLY_BOOT_ENDED, "Early boot has ended");
        }
        if (HostKeystoreParams.has(params, Tag.STORAGE_KEY)) {
            throw error(ErrorCode.STORAGE_KEY_UNSUPPORTED, "No storage keys");
        }
        for (int tag : new int[] {Tag.TRUSTED_USER_PRESENCE_REQUIRED, Tag.TRUSTED_CONFIRMATION_REQUIRED,
                Tag.BOOTLOADER_ONLY, Tag.IDENTITY_CREDENTIAL_KEY}) {
            if (HostKeystoreParams.has(params, tag)) {
                throw error(ErrorCode.UNSUPPORTED_TAG, "Not available without secure hardware (tag " + tag + ")");
            }
        }
        List<Long> purposes = HostKeystoreParams.all(params, Tag.PURPOSE);
        List<Long> modes = HostKeystoreParams.all(params, Tag.BLOCK_MODE);
        List<Long> paddings = HostKeystoreParams.all(params, Tag.PADDING);
        List<Long> digests = HostKeystoreParams.all(params, Tag.DIGEST);
        long size = HostKeystoreParams.get(params, Tag.KEY_SIZE, -1);
        List<KeyParameter> extra = new ArrayList<KeyParameter>();
        switch (algorithm) {
            case Algorithm.AES:
                allow(purposes, ErrorCode.INCOMPATIBLE_PURPOSE, KeyPurpose.ENCRYPT, KeyPurpose.DECRYPT, KeyPurpose.WRAP_KEY);
                allow(modes, ErrorCode.UNSUPPORTED_BLOCK_MODE, BlockMode.ECB, BlockMode.CBC, BlockMode.CTR, BlockMode.GCM);
                allow(paddings, ErrorCode.UNSUPPORTED_PADDING_MODE, PaddingMode.NONE, PaddingMode.PKCS7);
                if (size != 128 && size != 192 && size != 256) {
                    throw error(ErrorCode.UNSUPPORTED_KEY_SIZE, "AES key size " + size);
                }
                if (modes.contains((long) BlockMode.GCM)) {
                    long min = HostKeystoreParams.get(params, Tag.MIN_MAC_LENGTH, -1);
                    if (min == -1) {
                        throw error(ErrorCode.MISSING_MIN_MAC_LENGTH, "GCM keys need a minimum MAC length");
                    }
                    if (min < 96 || min > 128 || min % 8 != 0) {
                        throw error(ErrorCode.UNSUPPORTED_MIN_MAC_LENGTH, "GCM minimum MAC length " + min);
                    }
                }
                break;
            case Algorithm.HMAC: {
                allow(purposes, ErrorCode.INCOMPATIBLE_PURPOSE, KeyPurpose.SIGN, KeyPurpose.VERIFY);
                if (size < 64 || size > 512 || size % 8 != 0) {
                    throw error(ErrorCode.UNSUPPORTED_KEY_SIZE, "HMAC key size " + size);
                }
                if (digests.size() != 1 || digests.get(0) == Digest.NONE || digests.get(0) == Digest.MD5) {
                    throw error(ErrorCode.UNSUPPORTED_DIGEST, "HMAC keys need exactly one SHA digest");
                }
                long min = HostKeystoreParams.get(params, Tag.MIN_MAC_LENGTH, -1);
                if (min == -1) {
                    throw error(ErrorCode.MISSING_MIN_MAC_LENGTH, "HMAC keys need a minimum MAC length");
                }
                if (min < 64 || min % 8 != 0 || min > HostKeystoreParams.digestBits(digests.get(0))) {
                    throw error(ErrorCode.UNSUPPORTED_MIN_MAC_LENGTH, "HMAC minimum MAC length " + min);
                }
                break;
            }
            case Algorithm.EC: {
                allow(purposes, ErrorCode.INCOMPATIBLE_PURPOSE, KeyPurpose.SIGN, KeyPurpose.VERIFY,
                        KeyPurpose.AGREE_KEY, KeyPurpose.ATTEST_KEY);
                long curve = HostKeystoreParams.get(params, Tag.EC_CURVE, -1);
                if (curve == EcCurve.CURVE_25519) {
                    throw error(ErrorCode.UNSUPPORTED_EC_CURVE, "Curve 25519 keys are not supported here");
                }
                if (curve == -1) {
                    curve = curveForSize((int) size);
                    if (curve < 0) {
                        throw error(ErrorCode.UNSUPPORTED_KEY_SIZE, "EC key size " + size);
                    }
                    extra.add(HostKeystoreParams.enumParam(Tag.EC_CURVE, (int) curve));
                } else if (curveName((int) curve) == null) {
                    throw error(ErrorCode.UNSUPPORTED_EC_CURVE, "EC curve " + curve);
                }
                int bits = curveBits((int) curve);
                if (size == -1) {
                    extra.add(HostKeystoreParams.intParam(Tag.KEY_SIZE, bits));
                } else if (size != bits) {
                    throw error(ErrorCode.INVALID_ARGUMENT, "EC key size does not match the curve");
                }
                break;
            }
            case Algorithm.RSA: {
                allow(purposes, ErrorCode.INCOMPATIBLE_PURPOSE, KeyPurpose.ENCRYPT, KeyPurpose.DECRYPT,
                        KeyPurpose.SIGN, KeyPurpose.VERIFY, KeyPurpose.WRAP_KEY, KeyPurpose.ATTEST_KEY);
                allow(paddings, ErrorCode.UNSUPPORTED_PADDING_MODE, PaddingMode.NONE, PaddingMode.RSA_OAEP,
                        PaddingMode.RSA_PSS, PaddingMode.RSA_PKCS1_1_5_ENCRYPT, PaddingMode.RSA_PKCS1_1_5_SIGN);
                if (size < 512 || size > 8192 || size % 8 != 0) {
                    throw error(ErrorCode.UNSUPPORTED_KEY_SIZE, "RSA key size " + size);
                }
                long exponent = HostKeystoreParams.get(params, Tag.RSA_PUBLIC_EXPONENT, -1);
                if (exponent == -1) {
                    extra.add(HostKeystoreParams.longParam(Tag.RSA_PUBLIC_EXPONENT, 65537));
                } else if (exponent < 3 || exponent % 2 == 0) {
                    throw error(ErrorCode.INVALID_ARGUMENT, "RSA public exponent " + exponent);
                }
                break;
            }
            default:
                throw error(ErrorCode.UNSUPPORTED_ALGORITHM, "Unsupported algorithm " + algorithm);
        }
        List<KeyParameter> characteristics = new ArrayList<KeyParameter>();
        outer:
        for (KeyParameter p : params) {
            if (p == null) {
                continue;
            }
            for (int tag : NOT_CHARACTERISTICS) {
                if (p.tag == tag) {
                    continue outer;
                }
            }
            characteristics.add(p);
        }
        characteristics.addAll(extra);
        return characteristics;
    }

    private static void allow(List<Long> values, int error, int... allowed) {
        for (long v : values) {
            boolean ok = false;
            for (int a : allowed) {
                ok |= v == a;
            }
            if (!ok) {
                throw error(error, "Value " + v + " not supported for this algorithm");
            }
        }
    }

    static String secretAlgorithm(int algorithm, List<KeyParameter> characteristics) {
        if (algorithm == Algorithm.AES) {
            return "AES";
        }
        long digest = HostKeystoreParams.get(characteristics.toArray(new KeyParameter[0]), Tag.DIGEST, Digest.SHA_2_256);
        return "Hmac" + HostKeystoreParams.digestPrefix(digest);
    }

    private static int curveOf(List<KeyParameter> characteristics) {
        return (int) HostKeystoreParams.get(characteristics.toArray(new KeyParameter[0]), Tag.EC_CURVE, EcCurve.P_256);
    }

    private static int curveForSize(int bits) {
        switch (bits) {
            case 224: return EcCurve.P_224;
            case 256: return EcCurve.P_256;
            case 384: return EcCurve.P_384;
            case 521: return EcCurve.P_521;
            default: return -1;
        }
    }

    private static int curveBits(int curve) {
        switch (curve) {
            case EcCurve.P_224: return 224;
            case EcCurve.P_256: return 256;
            case EcCurve.P_384: return 384;
            case EcCurve.P_521: return 521;
            default: return -1;
        }
    }

    private static String curveName(int curve) {
        switch (curve) {
            case EcCurve.P_224: return "secp224r1";
            case EcCurve.P_256: return "secp256r1";
            case EcCurve.P_384: return "secp384r1";
            case EcCurve.P_521: return "secp521r1";
            default: return null;
        }
    }

    // ----- Operations -----

    @Override
    public CreateOperationResponse createOperation(KeyDescriptor key, KeyParameter[] params, boolean forced) {
        HostKeystore.Entry entry;
        KeyParameter[] characteristics;
        java.security.Key secret;
        synchronized (keystore) {
            entry = keystore.resolve(key);
            if (!entry.isKey()) {
                throw error(ResponseCode.KEY_NOT_FOUND, "Certificate entries have no key");
            }
            characteristics = entry.characteristics.clone();
            secret = keyOf(entry);
        }
        HostKeystoreOperation operation = HostKeystoreOperation.begin(keystore, entry.id, entry.alias,
                characteristics, secret, params == null ? new KeyParameter[0] : params, random());
        CreateOperationResponse response = new CreateOperationResponse();
        response.iOperation = operation;
        response.operationChallenge = null;
        KeyParameter[] out = operation.beginResult();
        if (out.length > 0) {
            response.parameters = new android.system.keystore2.KeyParameters();
            response.parameters.keyParameter = out;
        }
        return response;
    }

    private static java.security.Key keyOf(HostKeystore.Entry e) {
        if (e.key != null) {
            return e.key;
        }
        int algorithm = e.algorithm();
        try {
            switch (algorithm) {
                case Algorithm.AES:
                case Algorithm.HMAC: {
                    List<KeyParameter> list = new ArrayList<KeyParameter>();
                    for (KeyParameter p : e.characteristics) {
                        list.add(p);
                    }
                    e.key = new SecretKeySpec(e.material, secretAlgorithm(algorithm, list));
                    break;
                }
                case Algorithm.EC:
                    e.key = KeyFactory.getInstance("EC").generatePrivate(new PKCS8EncodedKeySpec(e.material));
                    break;
                case Algorithm.RSA:
                    e.key = KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(e.material));
                    break;
                default:
                    throw error(ErrorCode.UNSUPPORTED_ALGORITHM, "Unsupported algorithm " + algorithm);
            }
        } catch (GeneralSecurityException ex) {
            throw error(ErrorCode.INVALID_KEY_BLOB, "Stored key cannot be read: " + ex);
        }
        return e.key;
    }
}
