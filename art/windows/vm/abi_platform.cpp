#include "runtime_abi.h"
#include <cstring>

extern "C" ART_RUNTIME_ABI void* androdos_art_sysv_memcpy(void* destination,const void* source,size_t bytes) {
    return std::memcpy(destination,source,bytes);
}
