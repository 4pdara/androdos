# AndroidKeyStore host (keystore2)

Apps use `KeyStore.getInstance("AndroidKeyStore")`, `KeyGenParameterSpec`,
`KeyGenerator`, `KeyPairGenerator`, `Cipher`, `Signature`, `Mac` and
`KeyAgreement` on keystore keys. The Framework's own provider
(`android.security.keystore2`) and client (`android.security.KeyStore2`) run
unchanged. They reach the AndroDos host over the original AIDL, in process:

| Service name | Host class | Role |
|---|---|---|
| `android.system.keystore2.IKeystoreService/default` | `HostKeystore` | entries, aliases, metadata, delete, certificates |
| (returned by `getSecurityLevel`) | `HostKeystoreSecurityLevel` | generate, import, begin operations |
| (returned by `createOperation`) | `HostKeystoreOperation` | `updateAad`, `update`, `finish`, `abort` |
| `android.service.gatekeeper.IGateKeeperService` | `HostGateKeeper` | secure user ID 0: no lock screen credential |
| `auth` | `HostAuthService` | Windows Hello as a weak biometric, which no key can use (`HELLO-HOST.md`) |

`HostSecurity` installs `AndroidKeyStoreProvider` as the zygote does for every
app (`AndroidKeyStoreBCWorkaround` above BC, `AndroidKeyStore` last).

## Keys and algorithms

The crypto runs in the host with the platform providers: Conscrypt (BoringSSL)
as `AndroidOpenSSL`. No new native crypto code was added.

- **AES** 128/192/256: GCM (96 to 128-bit tags, at least the key's
  `MIN_MAC_LENGTH`, AAD before data), CBC and ECB with no padding or PKCS#7,
  CTR.
- **HMAC** SHA-1 and SHA-2, 64 to 512-bit keys, MAC length checked against the
  key's minimum and the digest size; verification in constant time.
- **EC** P-224, P-256, P-384, P-521: ECDSA with any authorized digest
  (including NONE), ECDH (`AGREE_KEY`, the peer key as X.509 in `finish`).
  Curve 25519 (Ed25519/X25519) is refused with `UNSUPPORTED_EC_CURVE`.
- **RSA** 512 to 8192 bits: PKCS#1 and PSS signatures (PSS uses MGF1 with the
  message digest and a digest-length salt, as KeyMint), raw signatures, OAEP
  (any authorized digest; MGF1 digest checked against `RSA_OAEP_MGF_DIGEST`,
  SHA-1 by default), PKCS#1 and raw decryption.
- Public-key operations (encrypt, verify) are not offered, as in KeyMint: the
  original provider does them in software with the certificate's public key.
- Import: AES/HMAC raw, EC/RSA PKCS#8; size, curve and exponent must match
  the key data (`IMPORT_PARAMETER_MISMATCH`). Wrapped (secure) import is
  refused (`UNIMPLEMENTED`).

## What is enforced

At `begin`, as KeyMint does: the purpose must be authorized
(`INCOMPATIBLE_PURPOSE`), and so must the block mode, padding, digest, OAEP
MGF1 digest; GCM and HMAC MAC lengths are checked; a caller-provided IV or
nonce on encryption is refused (`CALLER_NONCE_PROHIBITED`) unless the key was
made with `setRandomizedEncryptionRequired(false)`; the IV is generated and
returned otherwise; decryption needs it. Validity dates: `ACTIVE_DATETIME`,
`ORIGINATION_EXPIRE_DATETIME` (encrypt, sign) and `USAGE_EXPIRE_DATETIME`
(decrypt, verify). `USAGE_COUNT_LIMIT` keys are deleted when used up.
After `finish`, `abort` or an error, the operation answers
`INVALID_OPERATION_HANDLE`. A changed GCM tag fails with `VERIFICATION_FAILED`
(the app gets `AEADBadTagException`), bad padding with `INVALID_ARGUMENT`.

At generation: key sizes, curves, purposes per algorithm, block modes and
paddings, GCM/HMAC minimum MAC lengths. Tags that need hardware AndroDos does
not have are refused: rollback resistance, early-boot-only, storage keys,
trusted user presence, trusted confirmation, device ID attestation
(`CANNOT_ATTEST_IDS`). StrongBox is refused with `HARDWARE_TYPE_UNAVAILABLE`
(the app gets `StrongBoxUnavailableException`).

**User authentication.** The Windows session is the lock; there is no Android
lock screen credential and no biometric sensor that a key could be bound to
(Windows Hello is a weak one, `HELLO-HOST.md`). Gatekeeper answers secure
user ID 0 and `auth` answers no authenticator IDs, so the original provider
refuses such keys with the same errors as a device without a secure lock
screen: `At least one biometric must be enrolled to create keys requiring
user authentication for every use` (biometric-only keys) and `Secure lock
screen must be enabled to create keys requiring user authentication`
(time-bound keys), as `InvalidAlgorithmParameterException` from `init`.
`BiometricManager.canAuthenticate(BIOMETRIC_STRONG)` answers
`BIOMETRIC_ERROR_NO_HARDWARE` (`BIOMETRIC_ERROR_NONE_ENROLLED` when a device
credential is acceptable).

## Metadata, security level, attestation

Every key is a **software** key: each authorization has
`SecurityLevel.SOFTWARE`, so `KeyInfo.isInsideSecureHardware()` is false and
`KeyInfo.getSecurityLevel()` is `SECURITY_LEVEL_SOFTWARE`. The software
KeyMint answers for the default (TEE) security level request, as on the
Android emulator; nothing claims TEE or StrongBox. The characteristics are the
generation parameters (without certificate and attestation inputs) plus
`ORIGIN` and `CREATION_DATETIME`, so `KeyInfo` (through `SecretKeyFactory` or
`KeyFactory.getKeySpec`) reports the key size, purposes, modes, paddings,
digests, validity dates and origin.

There is **no attestation**. An asymmetric key gets a self-signed X.509 v3
certificate signed with its own key (subject, serial and validity from
`KeyGenParameterSpec`, no extensions); `getCertificateChain` has that one
certificate. An attestation challenge is accepted but produces no attestation
extension: an app that verifies attestation sees an unattested key.

## Storage and its protection

Per app, in the app's own data: `/data/misc/keystore/` through the guest
`/data` mount (`ANDROID_DATA/misc/keystore` inside the app's AppContainer
data directory). Keys survive app restarts and the restart simulation.

- `androdos-master.key`: `ADKM`, version 1, protector 1, then a Windows DPAPI
  blob (`CryptProtectData` for the current Windows user, no UI, entropy
  `AndroDos keystore <package>`) of a random 256-bit master key. DPAPI is
  called from the engine (`art/windows/java/framework_keystore.cpp`,
  registered with the other host natives; crypt32.dll is loaded from System32
  on first use).
- `androdos-keys.bin`: `ADKS`, version 1, cipher 1, a 96-bit nonce, then every
  entry (alias, key ID, characteristics, key material: raw for secret keys,
  PKCS#8 for private keys, certificates) sealed with AES-256-GCM under the
  master key; the header is authenticated. Writes go to a `.new` copy that is
  flushed and renamed into place.

Key material is never written in clear. If DPAPI fails, no key is stored
(`SYSTEM_ERROR`); if the store cannot be read, it is left untouched and the
keystore reports `SYSTEM_ERROR` rather than starting empty. The Windows test
checks the DPAPI blob header and that no alias appears in the sealed file.

## Gaps (what a bank-grade app would still miss)

- **No isolation from the app.** keystore2 is a separate process on Android;
  here the keystore runs inside the app's own process (the AppContainer is the
  boundary between apps, not between an app and its keys). The key material
  is non-exportable through the API but is in the process's memory, so code
  running in the app can read it. Key material in memory is not locked or
  wiped after every use.
- **DPAPI scope.** The master key is bound to the Windows user, not to the
  AppContainer: another process of the same Windows user can unprotect it
  (the test does). The AppContainer's ACLs on the app's data are what keep
  other apps out. No TPM-backed or Windows Hello-bound key is used.
- **No user authentication of keys**, so no auth-bound keys, no `BiometricPrompt`
  with a `CryptoObject`, no `setUnlockedDeviceRequired` beyond "never locked", no
  `KeyPermanentlyInvalidatedException` on credential change.
- **No hardware security:** no TEE, StrongBox, rollback resistance, Protected
  Confirmation, user presence, or secure key import.
- **No key attestation** and no device ID attestation; Play Integrity /
  SafetyNet style checks fail.
- Not implemented: Curve 25519 keys, 3DES, grants to other apps (refused with
  `PERMISSION_DENIED`), `MAX_USES_PER_BOOT`, `MIN_SECONDS_BETWEEN_OPS`,
  `APPLICATION_ID`/`APPLICATION_DATA` binding.

## Test

The resource fixture (`samples/art-resource/KeystoreProbe.java`) writes one
line to `keystore.txt`. Run 1 generates an AES-256-GCM key and an EC P-256
key pair, encrypts and signs a fixed text and keeps the result in its files;
every run decrypts and verifies run 1's data, checks the refusals (sign with
an encrypt-only RSA key, a changed GCM tag, a caller IV, keys needing user
authentication), `KeyInfo`, the self-signed certificate, HMAC-SHA256,
AES-CBC/PKCS7 and CTR, RSA-2048 (PKCS#1 and PSS signatures, OAEP and PKCS#1
encryption) and ECDH on temporary keys it deletes, then lists the aliases.
`scripts/framework-windows-tests.py` (`product_run`) requires, per run:

```
aes=ok ec=ok aliases=2 persisted=<false|true|true> sign-refused=ok bad-tag=ok caller-iv-refused=ok auth-refused=ok keyinfo=ok cert=ok hmac=ok aes-cbc=ok aes-ctr=ok rsa=ok ecdh=ok
```

Run 3 follows the restart simulation (the AppContainer profile registration
deleted) and must still open run 1's keys.
