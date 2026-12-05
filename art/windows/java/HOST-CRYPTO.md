# Hosted cryptography configuration

The source-built host boot jars now select the original Android BouncyCastle
implementations through AndroDosSource registration, plus the original BC and
CertPath providers. Conscrypt's native Windows
library is not implemented, so registering OpenSSLProvider/JSSEProvider made
the original JCA initialization fail while SystemProperties calculated its
partition-property digest. This exact failure was observed in Windows run
47214472448 after the zlib pointer correction passed both hosts.

The original security.properties bytes, provider-list edit and patched bytes
are SHA-256 pinned in java-source-profile.json. The builder creates a private
resource view; original extracted sources remain unchanged. Algorithm/certpath
restriction settings retain their original values. No native crypto API is
replaced by a success stub. TLS and general certificate/network compatibility
remain unqualified and require subsequent work.

Android deliberately comments out the BC digest registrations because its
default provider is native Conscrypt. Windows run 47216915006 exposed that
SHA-1 was not registered. SourceDigestProvider supplies the missing metadata
under its own host name and points to the unchanged original SHA1$Digest and
SHA256$Digest classes; it does not alter the hash implementations.

The signed-Java Windows acceptance now requires AndroDosSource for SHA-1 and
SHA-256, backed by those original implementation classes. For each algorithm it compares empty input,
`abc`, and 513 bytes derived from the actual boot-jar size against Windows CNG
loaded explicitly from System32. It also requires NoSuchAlgorithmException
for an absent algorithm. This configuration and acceptance passed the mandatory signed-Java step on
both Windows 2022 and Windows 2025 in run 47219640083 at a8df8bc. The full
Framework/resource run failed later at application resource-name lookup;
crypto-stage success is not complete resource or UI qualification.

X.509: the original NetworkSecurityConfig reads the system CA directory with
`CertificateFactory.getInstance("X.509")`, which Conscrypt answers on a device.
AndroDosSource now also maps `CertificateFactory.X.509` to the unchanged
original BC `jcajce.provider.asymmetric.x509.CertificateFactory` (activity
diagnostic, run 47582497698). TLS remains unqualified.
