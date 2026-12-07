#pragma once
// SHA-1 for the ELF build ID that dex2oat writes (art/dex2oat/linker/elf_writer_quick.cc),
// computed with Windows CNG (bcrypt) instead of BoringSSL's libcrypto_static.
#include <stddef.h>
#include <stdint.h>

#define SHA_DIGEST_LENGTH 20

typedef struct androdos_sha_ctx {
  void* hash;
} SHA_CTX;

int SHA1_Init(SHA_CTX* context);
int SHA1_Update(SHA_CTX* context, const void* data, size_t length);
int SHA1_Final(uint8_t digest[SHA_DIGEST_LENGTH], SHA_CTX* context);
