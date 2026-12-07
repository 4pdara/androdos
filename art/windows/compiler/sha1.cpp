// SHA-1 through Windows CNG for dex2oat's ELF build ID (compat/openssl/sha.h).
// Failures abort: a build ID is never left partially computed.
#include "openssl/sha.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstdlib>

namespace {
BCRYPT_ALG_HANDLE Algorithm() {
  static BCRYPT_ALG_HANDLE algorithm = [] {
    BCRYPT_ALG_HANDLE handle = nullptr;
    if (BCryptOpenAlgorithmProvider(&handle, BCRYPT_SHA1_ALGORITHM, nullptr, 0) != 0) {
      std::abort();
    }
    return handle;
  }();
  return algorithm;
}
}  // namespace

int SHA1_Init(SHA_CTX* context) {
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptCreateHash(Algorithm(), &hash, nullptr, 0, nullptr, 0, 0) != 0) {
    std::abort();
  }
  context->hash = hash;
  return 1;
}

int SHA1_Update(SHA_CTX* context, const void* data, size_t length) {
  const auto* bytes = static_cast<const unsigned char*>(data);
  while (length != 0) {
    const ULONG chunk = length > 0x40000000u ? 0x40000000u : static_cast<ULONG>(length);
    if (BCryptHashData(context->hash, const_cast<PUCHAR>(bytes), chunk, 0) != 0) {
      std::abort();
    }
    bytes += chunk;
    length -= chunk;
  }
  return 1;
}

int SHA1_Final(uint8_t digest[SHA_DIGEST_LENGTH], SHA_CTX* context) {
  if (BCryptFinishHash(context->hash, digest, SHA_DIGEST_LENGTH, 0) != 0 ||
      BCryptDestroyHash(context->hash) != 0) {
    std::abort();
  }
  context->hash = nullptr;
  return 1;
}
