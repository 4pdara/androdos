# Hosted cryptography configuration

The source-built host boot jars now select the original Android BouncyCastle
provider plus the original CertPath provider. Conscrypt's native Windows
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

The signed-Java Windows acceptance now requires the actual BC MessageDigest
provider for SHA-1 and SHA-256. For each algorithm it compares empty input,
`abc`, and 513 bytes derived from the actual boot-jar size against Windows CNG
loaded explicitly from System32. It also requires NoSuchAlgorithmException
for an absent algorithm. This configuration and acceptance are written/built
locally; inspect the ensuing Windows run before claiming digest qualification.
