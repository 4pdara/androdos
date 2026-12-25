// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// mmap with MAP_FIXED over the library's own pages, as a library packed with UPX puts its code and
// data back in its own place. C and C++, x86_64, arm64 and 32-bit ARM; the test apps run it.
// own_pages() is right with "" and else says what was wrong.
#pragma once
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { OP_PAGE = 4096 };
static __attribute__((aligned(OP_PAGE))) unsigned char op_data[4 * OP_PAGE];
#if defined(__x86_64__)
static const unsigned char op_answer[] = {0xb8, 42, 0, 0, 0, 0xc3};  // mov eax, 42; ret
#define OP_NOPS ".fill 12288, 1, 0x90\n"
#elif defined(__arm__)
static const unsigned char op_answer[] = {0x2a, 0x00, 0xa0, 0xe3, 0x1e, 0xff, 0x2f, 0xe1};  // mov r0, #42; bx lr
#define OP_NOPS ".fill 3072, 4, 0xe12fff1e\n"  // bx lr: a nop's first byte is 0
#else
static const unsigned char op_answer[] = {0x40, 0x05, 0x80, 0x52, 0xc0, 0x03, 0x5f, 0xd6};  // mov w0, #42; ret
#define OP_NOPS ".fill 3072, 4, 0xd503201f\n"
#endif
// Three pages of code of this library that nothing else runs.
__asm__(".pushsection .text.own_pages,\"ax\",%progbits\n.p2align 12\n.hidden op_code\n.globl op_code\nop_code:\n" OP_NOPS ".popsection\n");
#ifdef __cplusplus
extern "C" unsigned char op_code[3 * OP_PAGE];
#else
extern unsigned char op_code[3 * OP_PAGE];
#endif

static int op_is(const unsigned char* at, int value, int count) {
    for (int i = 0; i < count; ++i) if (at[i] != value) return 0;
    return 1;
}
static const char* own_pages(void) {
    static char text[160];
#define OP_WRONG(...) do { snprintf(text, sizeof text, __VA_ARGS__); return text; } while (0)
    memset(op_data, 7, sizeof op_data);
    unsigned char* page = op_data + OP_PAGE;
    // A length that is no whole page, as UPX asks.
    void* got = mmap(page, OP_PAGE + 100, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (got != page) OP_WRONG("data: %d", errno);
    if (!op_is(op_data, 7, OP_PAGE) || !op_is(page, 0, 2 * OP_PAGE) || !op_is(page + 2 * OP_PAGE, 7, OP_PAGE)) OP_WRONG("data: other pages");
    page[5] = 9;
    if (page[5] != 9) OP_WRONG("data: not writable");

    // The kernel does not write into a page that is locked: Chromium asks for a limit into its own to see that they are.
    if (mprotect(page, OP_PAGE, PROT_READ) != 0) OP_WRONG("locked: mprotect %d", errno);
    errno = 0;
    if (getrlimit(RLIMIT_NPROC, (struct rlimit*)(void*)page) != -1 || errno != EFAULT || page[5] != 9) OP_WRONG("locked: %d", errno);
    if (mprotect(page, OP_PAGE, PROT_READ | PROT_WRITE) != 0) OP_WRONG("unlocked: mprotect %d", errno);
    if (getrlimit(RLIMIT_NPROC, (struct rlimit*)(void*)page) != 0) OP_WRONG("unlocked: %d", errno);

    got = mmap(op_code, 2 * OP_PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (got != op_code) OP_WRONG("code: %d", errno);
    if (!op_is(op_code, 0, 2 * OP_PAGE) || op_code[2 * OP_PAGE] == 0) OP_WRONG("code: other pages");
    memcpy(op_code + 64, op_answer, sizeof op_answer);
    if (mprotect(op_code, 2 * OP_PAGE, PROT_READ | PROT_EXEC) != 0) OP_WRONG("code: mprotect %d", errno);
    __builtin___clear_cache((char*)op_code, (char*)op_code + 2 * OP_PAGE);
    int (*answer)(void) = (int (*)(void))(void*)(op_code + 64);
    if (answer() != 42) OP_WRONG("code: the new code gave %d", answer());

    // From a memory file, executable at once, as newer UPX does.
    const int file = (int)syscall(__NR_memfd_create, "own", 0);
    if (file < 0) OP_WRONG("memfd_create %d", errno);
    if (ftruncate(file, OP_PAGE) != 0 || pwrite(file, op_answer, sizeof op_answer, 128) != (ssize_t)sizeof op_answer) OP_WRONG("file %d", errno);
    got = mmap(op_code, OP_PAGE, PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, file, 0);
    close(file);
    if (got != op_code) OP_WRONG("file mapping: %d", errno);
    __builtin___clear_cache((char*)op_code, (char*)op_code + OP_PAGE);
    answer = (int (*)(void))(void*)(op_code + 128);
    if (answer() != 42 || op_code[64] != 0) OP_WRONG("file mapping: the code gave %d", answer());
    return "";
#undef OP_WRONG
}
