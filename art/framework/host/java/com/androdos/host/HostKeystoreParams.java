// SPDX-License-Identifier: Apache-2.0
package com.androdos.host;

import android.hardware.security.keymint.Digest;
import android.hardware.security.keymint.KeyParameter;
import android.hardware.security.keymint.KeyParameterValue;
import android.hardware.security.keymint.Tag;
import android.os.ServiceSpecificException;

import java.io.ByteArrayOutputStream;
import java.math.BigInteger;
import java.security.KeyFactory;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.Signature;
import java.security.interfaces.ECPrivateKey;
import java.security.interfaces.RSAPrivateCrtKey;
import java.security.spec.ECFieldFp;
import java.security.spec.ECParameterSpec;
import java.security.spec.ECPoint;
import java.security.spec.ECPublicKeySpec;
import java.security.spec.RSAPublicKeySpec;
import java.util.ArrayList;
import java.util.Calendar;
import java.util.List;
import java.util.TimeZone;

/**
 * KeyMint parameter helpers for the host keystore ({@link HostKeystore}):
 * typed access to {@code KeyParameter} lists, the KeyMint error codes as
 * {@code ServiceSpecificException}s (what the original keystore2 client
 * turns into {@code KeyStoreException}s), and the self-signed X.509
 * certificate a software keystore gives an asymmetric key. No attestation
 * extension is ever written: AndroDos has no attestation key.
 */
final class HostKeystoreParams {
    private HostKeystoreParams() {}

    static ServiceSpecificException error(int code, String message) {
        return new ServiceSpecificException(code, message);
    }

    /** The value of a parameter as a number (enums, integers, longs, dates, booleans). */
    static long number(KeyParameter p) {
        KeyParameterValue v = p.value;
        if (v == null) {
            return 0;
        }
        switch (v.getTag()) {
            case KeyParameterValue.algorithm: return v.getAlgorithm();
            case KeyParameterValue.blockMode: return v.getBlockMode();
            case KeyParameterValue.paddingMode: return v.getPaddingMode();
            case KeyParameterValue.digest: return v.getDigest();
            case KeyParameterValue.ecCurve: return v.getEcCurve();
            case KeyParameterValue.origin: return v.getOrigin();
            case KeyParameterValue.keyPurpose: return v.getKeyPurpose();
            case KeyParameterValue.hardwareAuthenticatorType: return v.getHardwareAuthenticatorType();
            case KeyParameterValue.securityLevel: return v.getSecurityLevel();
            case KeyParameterValue.boolValue: return v.getBoolValue() ? 1 : 0;
            case KeyParameterValue.integer: return v.getInteger();
            case KeyParameterValue.longInteger: return v.getLongInteger();
            case KeyParameterValue.dateTime: return v.getDateTime();
            default: return 0;
        }
    }

    static boolean has(KeyParameter[] params, int tag) {
        if (params != null) {
            for (KeyParameter p : params) {
                if (p != null && p.tag == tag) {
                    return true;
                }
            }
        }
        return false;
    }

    static boolean hasValue(KeyParameter[] params, int tag, long value) {
        if (params != null) {
            for (KeyParameter p : params) {
                if (p != null && p.tag == tag && number(p) == value) {
                    return true;
                }
            }
        }
        return false;
    }

    /** The first value of a tag, or {@code fallback} when it is absent. */
    static long get(KeyParameter[] params, int tag, long fallback) {
        if (params != null) {
            for (KeyParameter p : params) {
                if (p != null && p.tag == tag) {
                    return number(p);
                }
            }
        }
        return fallback;
    }

    static List<Long> all(KeyParameter[] params, int tag) {
        List<Long> values = new ArrayList<Long>();
        if (params != null) {
            for (KeyParameter p : params) {
                if (p != null && p.tag == tag) {
                    values.add(number(p));
                }
            }
        }
        return values;
    }

    static byte[] blob(KeyParameter[] params, int tag) {
        if (params != null) {
            for (KeyParameter p : params) {
                if (p != null && p.tag == tag && p.value != null && p.value.getTag() == KeyParameterValue.blob) {
                    return p.value.getBlob();
                }
            }
        }
        return null;
    }

    /** Exactly one value of a tag (a begin parameter), or {@code missing} as the error. */
    static long single(KeyParameter[] params, int tag, int missing, String name) {
        List<Long> values = all(params, tag);
        if (values.isEmpty()) {
            throw error(missing, name + " not specified");
        }
        if (values.size() > 1) {
            throw error(android.hardware.security.keymint.ErrorCode.INVALID_ARGUMENT, "more than one " + name);
        }
        return values.get(0);
    }

    static KeyParameter enumParam(int tag, int value) {
        KeyParameter p = new KeyParameter();
        p.tag = tag;
        switch (tag) {
            case Tag.ALGORITHM: p.value = KeyParameterValue.algorithm(value); break;
            case Tag.BLOCK_MODE: p.value = KeyParameterValue.blockMode(value); break;
            case Tag.PADDING: p.value = KeyParameterValue.paddingMode(value); break;
            case Tag.DIGEST:
            case Tag.RSA_OAEP_MGF_DIGEST: p.value = KeyParameterValue.digest(value); break;
            case Tag.EC_CURVE: p.value = KeyParameterValue.ecCurve(value); break;
            case Tag.ORIGIN: p.value = KeyParameterValue.origin(value); break;
            case Tag.PURPOSE: p.value = KeyParameterValue.keyPurpose(value); break;
            case Tag.USER_AUTH_TYPE: p.value = KeyParameterValue.hardwareAuthenticatorType(value); break;
            case Tag.HARDWARE_TYPE: p.value = KeyParameterValue.securityLevel(value); break;
            default: p.value = KeyParameterValue.integer(value); break;
        }
        return p;
    }

    static KeyParameter intParam(int tag, int value) {
        KeyParameter p = new KeyParameter();
        p.tag = tag;
        p.value = KeyParameterValue.integer(value);
        return p;
    }

    static KeyParameter longParam(int tag, long value) {
        KeyParameter p = new KeyParameter();
        p.tag = tag;
        p.value = KeyParameterValue.longInteger(value);
        return p;
    }

    static KeyParameter dateParam(int tag, long value) {
        KeyParameter p = new KeyParameter();
        p.tag = tag;
        p.value = KeyParameterValue.dateTime(value);
        return p;
    }

    static KeyParameter blobParam(int tag, byte[] value) {
        KeyParameter p = new KeyParameter();
        p.tag = tag;
        p.value = KeyParameterValue.blob(value);
        return p;
    }

    /** Writes one parameter for the encrypted key store (tag, value kind, value). */
    static void write(java.io.DataOutputStream out, KeyParameter p) throws java.io.IOException {
        out.writeInt(p.tag);
        int kind = p.value == null ? KeyParameterValue.invalid : p.value.getTag();
        out.writeInt(kind);
        switch (kind) {
            case KeyParameterValue.boolValue: out.writeBoolean(p.value.getBoolValue()); break;
            case KeyParameterValue.longInteger: out.writeLong(p.value.getLongInteger()); break;
            case KeyParameterValue.dateTime: out.writeLong(p.value.getDateTime()); break;
            case KeyParameterValue.blob:
                byte[] b = p.value.getBlob();
                out.writeInt(b == null ? 0 : b.length);
                if (b != null) {
                    out.write(b);
                }
                break;
            case KeyParameterValue.invalid: out.writeInt(0); break;
            default: out.writeInt((int) number(p)); break;
        }
    }

    static KeyParameter read(java.io.DataInputStream in) throws java.io.IOException {
        KeyParameter p = new KeyParameter();
        p.tag = in.readInt();
        int kind = in.readInt();
        switch (kind) {
            case KeyParameterValue.algorithm: p.value = KeyParameterValue.algorithm(in.readInt()); break;
            case KeyParameterValue.blockMode: p.value = KeyParameterValue.blockMode(in.readInt()); break;
            case KeyParameterValue.paddingMode: p.value = KeyParameterValue.paddingMode(in.readInt()); break;
            case KeyParameterValue.digest: p.value = KeyParameterValue.digest(in.readInt()); break;
            case KeyParameterValue.ecCurve: p.value = KeyParameterValue.ecCurve(in.readInt()); break;
            case KeyParameterValue.origin: p.value = KeyParameterValue.origin(in.readInt()); break;
            case KeyParameterValue.keyPurpose: p.value = KeyParameterValue.keyPurpose(in.readInt()); break;
            case KeyParameterValue.hardwareAuthenticatorType:
                p.value = KeyParameterValue.hardwareAuthenticatorType(in.readInt()); break;
            case KeyParameterValue.securityLevel: p.value = KeyParameterValue.securityLevel(in.readInt()); break;
            case KeyParameterValue.integer: p.value = KeyParameterValue.integer(in.readInt()); break;
            case KeyParameterValue.boolValue: p.value = KeyParameterValue.boolValue(in.readBoolean()); break;
            case KeyParameterValue.longInteger: p.value = KeyParameterValue.longInteger(in.readLong()); break;
            case KeyParameterValue.dateTime: p.value = KeyParameterValue.dateTime(in.readLong()); break;
            case KeyParameterValue.blob:
                int n = in.readInt();
                if (n < 0 || n > (1 << 20)) {
                    throw new java.io.IOException("Corrupt key parameter");
                }
                byte[] b = new byte[n];
                in.readFully(b);
                p.value = KeyParameterValue.blob(b);
                break;
            case KeyParameterValue.invalid: in.readInt(); p.value = KeyParameterValue.invalid(0); break;
            default: throw new java.io.IOException("Unknown key parameter kind " + kind);
        }
        return p;
    }

    /** JCA digest name of a KeyMint digest, or null for NONE/unknown. */
    static String digestName(long digest) {
        switch ((int) digest) {
            case Digest.MD5: return "MD5";
            case Digest.SHA1: return "SHA-1";
            case Digest.SHA_2_224: return "SHA-224";
            case Digest.SHA_2_256: return "SHA-256";
            case Digest.SHA_2_384: return "SHA-384";
            case Digest.SHA_2_512: return "SHA-512";
            default: return null;
        }
    }

    /** Short JCA digest name as in "SHA256withECDSA", or null for NONE. */
    static String digestPrefix(long digest) {
        switch ((int) digest) {
            case Digest.MD5: return "MD5";
            case Digest.SHA1: return "SHA1";
            case Digest.SHA_2_224: return "SHA224";
            case Digest.SHA_2_256: return "SHA256";
            case Digest.SHA_2_384: return "SHA384";
            case Digest.SHA_2_512: return "SHA512";
            default: return null;
        }
    }

    static int digestBits(long digest) {
        switch ((int) digest) {
            case Digest.MD5: return 128;
            case Digest.SHA1: return 160;
            case Digest.SHA_2_224: return 224;
            case Digest.SHA_2_256: return 256;
            case Digest.SHA_2_384: return 384;
            case Digest.SHA_2_512: return 512;
            default: return -1;
        }
    }

    // ----- Public keys of imported private keys -----

    /** The public key that belongs to a private key, or null when it cannot be derived. */
    static PublicKey publicKeyOf(PrivateKey key) throws java.security.GeneralSecurityException {
        if (key instanceof RSAPrivateCrtKey) {
            RSAPrivateCrtKey rsa = (RSAPrivateCrtKey) key;
            return KeyFactory.getInstance("RSA").generatePublic(
                    new RSAPublicKeySpec(rsa.getModulus(), rsa.getPublicExponent()));
        }
        if (key instanceof ECPrivateKey) {
            ECPrivateKey ec = (ECPrivateKey) key;
            ECParameterSpec spec = ec.getParams();
            ECPoint q = multiply(spec, ec.getS());
            return KeyFactory.getInstance("EC").generatePublic(new ECPublicKeySpec(q, spec));
        }
        return null;
    }

    /** d * G on a prime curve (affine double-and-add; used once per imported key). */
    private static ECPoint multiply(ECParameterSpec spec, BigInteger d) {
        BigInteger p = ((ECFieldFp) spec.getCurve().getField()).getP();
        BigInteger a = spec.getCurve().getA();
        ECPoint result = ECPoint.POINT_INFINITY;
        ECPoint addend = spec.getGenerator();
        for (int i = 0; i < d.bitLength(); i++) {
            if (d.testBit(i)) {
                result = add(result, addend, p, a);
            }
            addend = add(addend, addend, p, a);
        }
        return result;
    }

    private static ECPoint add(ECPoint s, ECPoint t, BigInteger p, BigInteger a) {
        if (s.equals(ECPoint.POINT_INFINITY)) {
            return t;
        }
        if (t.equals(ECPoint.POINT_INFINITY)) {
            return s;
        }
        BigInteger lambda;
        if (s.getAffineX().equals(t.getAffineX())) {
            if (!s.getAffineY().equals(t.getAffineY()) || s.getAffineY().signum() == 0) {
                return ECPoint.POINT_INFINITY;
            }
            BigInteger x = s.getAffineX();
            lambda = x.multiply(x).multiply(BigInteger.valueOf(3)).add(a)
                    .multiply(s.getAffineY().shiftLeft(1).modInverse(p)).mod(p);
        } else {
            lambda = t.getAffineY().subtract(s.getAffineY())
                    .multiply(t.getAffineX().subtract(s.getAffineX()).modInverse(p)).mod(p);
        }
        BigInteger x = lambda.multiply(lambda).subtract(s.getAffineX()).subtract(t.getAffineX()).mod(p);
        BigInteger y = lambda.multiply(s.getAffineX().subtract(x)).subtract(s.getAffineY()).mod(p);
        return new ECPoint(x, y);
    }

    // ----- Self-signed certificate (DER) -----

    private static final byte[] ECDSA_SHA256 = {0x30, 0x0a, 0x06, 0x08, 0x2a, (byte) 0x86, 0x48, (byte) 0xce,
            0x3d, 0x04, 0x03, 0x02};
    private static final byte[] RSA_SHA256 = {0x30, 0x0d, 0x06, 0x09, 0x2a, (byte) 0x86, 0x48, (byte) 0x86,
            (byte) 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00};

    /**
     * A self-signed X.509 v3 certificate for the key pair, signed with its own
     * private key (as a software KeyMint does when there is no attestation
     * key): the subject, serial and validity the app asked for
     * (CERTIFICATE_SUBJECT/SERIAL/NOT_BEFORE/NOT_AFTER), no extensions.
     */
    static byte[] selfSigned(PrivateKey key, PublicKey publicKey, KeyParameter[] params)
            throws java.security.GeneralSecurityException {
        boolean ec = "EC".equalsIgnoreCase(publicKey.getAlgorithm());
        byte[] algorithm = ec ? ECDSA_SHA256 : RSA_SHA256;
        byte[] subject = blob(params, Tag.CERTIFICATE_SUBJECT);
        if (subject == null || subject.length == 0) {
            subject = new javax.security.auth.x500.X500Principal("CN=Android Keystore Key").getEncoded();
        }
        byte[] serial = blob(params, Tag.CERTIFICATE_SERIAL);
        if (serial == null || serial.length == 0) {
            serial = new byte[] {1};
        }
        long notBefore = get(params, Tag.CERTIFICATE_NOT_BEFORE, 0L);
        long notAfter = get(params, Tag.CERTIFICATE_NOT_AFTER, 2461449600000L); // 2048-01-01
        ByteArrayOutputStream tbs = new ByteArrayOutputStream();
        write(tbs, tlv(0xa0, tlv(0x02, new byte[] {2})));
        write(tbs, tlv(0x02, serial));
        write(tbs, algorithm);
        write(tbs, subject);
        write(tbs, tlv(0x30, concat(time(notBefore), time(notAfter))));
        write(tbs, subject);
        write(tbs, publicKey.getEncoded());
        byte[] tbsDer = tlv(0x30, tbs.toByteArray());
        Signature signer = HostKeystoreOperation.signature(ec ? "SHA256withECDSA" : "SHA256withRSA");
        signer.initSign(key);
        signer.update(tbsDer);
        byte[] signature = signer.sign();
        byte[] bits = new byte[signature.length + 1];
        System.arraycopy(signature, 0, bits, 1, signature.length);
        return tlv(0x30, concat(concat(tbsDer, algorithm), tlv(0x03, bits)));
    }

    private static byte[] time(long millis) {
        Calendar c = Calendar.getInstance(TimeZone.getTimeZone("UTC"));
        c.setTimeInMillis(millis);
        int year = c.get(Calendar.YEAR);
        String text = String.format(java.util.Locale.ROOT, "%02d%02d%02d%02d%02dZ", c.get(Calendar.MONTH) + 1,
                c.get(Calendar.DAY_OF_MONTH), c.get(Calendar.HOUR_OF_DAY), c.get(Calendar.MINUTE), c.get(Calendar.SECOND));
        if (year >= 1950 && year < 2050) {
            return tlv(0x17, (String.format(java.util.Locale.ROOT, "%02d", year % 100) + text)
                    .getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        }
        return tlv(0x18, (String.format(java.util.Locale.ROOT, "%04d", year) + text)
                .getBytes(java.nio.charset.StandardCharsets.US_ASCII));
    }

    private static byte[] tlv(int tag, byte[] content) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(tag);
        int n = content.length;
        if (n < 0x80) {
            out.write(n);
        } else if (n < 0x100) {
            out.write(0x81);
            out.write(n);
        } else if (n < 0x10000) {
            out.write(0x82);
            out.write(n >> 8);
            out.write(n);
        } else {
            out.write(0x83);
            out.write(n >> 16);
            out.write(n >> 8);
            out.write(n);
        }
        out.write(content, 0, n);
        return out.toByteArray();
    }

    private static byte[] concat(byte[] a, byte[] b) {
        byte[] r = new byte[a.length + b.length];
        System.arraycopy(a, 0, r, 0, a.length);
        System.arraycopy(b, 0, r, a.length, b.length);
        return r;
    }

    private static void write(ByteArrayOutputStream out, byte[] b) {
        out.write(b, 0, b.length);
    }
}
