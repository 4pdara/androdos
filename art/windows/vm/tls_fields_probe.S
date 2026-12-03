#include "asm_defines.h"
.text
.globl androdos_windows_tls_fields_probe
.def androdos_windows_tls_fields_probe; .scl 2; .type 32; .endef
androdos_windows_tls_fields_probe:
.cfi_startproc
    pushq %rbp
.cfi_adjust_cfa_offset 8
.cfi_offset %rbp,-16
    movq %rsp,%rbp
.cfi_def_cfa_register %rbp
    movabsq $0x1122334455667788,%r10
    movabsq $0x2233445566778899,%r11
    cmpq %rdi,%rdi
    movq %gs:THREAD_SELF_OFFSET,%rax
    jne .Lfailed
    cmpq %rdi,%rax
    jne .Lfailed
    movabsq $0x1122334455667788,%rdx
    cmpq %r10,%rdx
    jne .Lfailed
    movabsq $0x2233445566778899,%rdx
    cmpq %r11,%rdx
    jne .Lfailed
    movq %gs:THREAD_SELF_OFFSET,%r10
    cmpq %rdi,%r10
    jne .Lfailed
    movq %gs:THREAD_SELF_OFFSET,%r11
    cmpq %rdi,%r11
    jne .Lfailed
    movl %gs:THREAD_ID_OFFSET,%r10d
    movl $0xfedcba98,%edx
    cmpq %rdx,%r10
    jne .Lfailed
    movl %gs:THREAD_ID_OFFSET,%r11d
    cmpq %rdx,%r11
    jne .Lfailed
    cmpl $0xfedcba98,%gs:THREAD_ID_OFFSET
    jne .Lfailed
    movq %r11,%gs:THREAD_TOP_QUICK_FRAME_OFFSET
    movq %gs:THREAD_TOP_QUICK_FRAME_OFFSET,%rdx
    cmpq %r11,%rdx
    jne .Lfailed
    movabsq $0x445566778899aabb,%r10
    movq %r10,%gs:THREAD_TOP_QUICK_FRAME_OFFSET
    movq %gs:THREAD_TOP_QUICK_FRAME_OFFSET,%rdx
    cmpq %r10,%rdx
    jne .Lfailed
    movq %rsp,%gs:THREAD_TOP_QUICK_FRAME_OFFSET
    movq %gs:THREAD_TOP_QUICK_FRAME_OFFSET,%rax
    cmpq %rsp,%rax
    jne .Lfailed
    pushq %gs:THREAD_TOP_QUICK_FRAME_OFFSET
    popq %rdx
    cmpq %rsp,%rdx
    jne .Lfailed
    xorl %eax,%eax
    jmp .Lreturn
.Lfailed:
    movl $1,%eax
.Lreturn:
    popq %rbp
.cfi_def_cfa %rsp,8
.cfi_restore %rbp
    ret
.cfi_endproc

.globl androdos_windows_tls_rsp_probe
.def androdos_windows_tls_rsp_probe; .scl 2; .type 32; .endef
androdos_windows_tls_rsp_probe:
.cfi_startproc
    movq %gs:THREAD_SELF_OFFSET,%rax
    cmpq %rdi,%rax
    jne .Lrsp_failed
    movq %rsp,%gs:THREAD_TOP_QUICK_FRAME_OFFSET
    pushq %gs:THREAD_TOP_QUICK_FRAME_OFFSET
.cfi_adjust_cfa_offset 8
    popq %rdx
.cfi_adjust_cfa_offset -8
    cmpq %rsp,%rdx
    jne .Lrsp_failed
    movl %gs:THREAD_ID_OFFSET,%r11d
    movl $0xfedcba98,%edx
    cmpq %rdx,%r11
    jne .Lrsp_failed
    xorl %eax,%eax
    ret
.Lrsp_failed:
    movl $1,%eax
    ret
.cfi_endproc
