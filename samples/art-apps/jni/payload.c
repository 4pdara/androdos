// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The code that libpacked.so keeps encrypted (packed.c). apps-fixture.py takes its bytes, so it
// refers to nothing outside itself: a system call of its own (getpid) and the thread's canary.
long payload(long n) {
    unsigned long before,after;long pid;
    __asm__ volatile("movq %%fs:0x28,%0":"=r"(before));
    __asm__ volatile("movl $39,%%eax\n\tsyscall":"=a"(pid)::"rcx","r11","memory");
    __asm__ volatile("movq %%fs:0x28,%0":"=r"(after));
    return before && before==after?pid*1000+n:-1;
}
