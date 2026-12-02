// Windows x64 native PE TLS access. GS continues to identify the Windows TEB.
// No function calls, dynamic TLS allocation, or borrowed segment registers.
.text
.globl androdos_windows_asm_current_thread
.def androdos_windows_asm_current_thread; .scl 2; .type 32; .endef
.seh_proc androdos_windows_asm_current_thread
androdos_windows_asm_current_thread:
.seh_endprologue
    movl _tls_index(%rip), %eax
    movq %gs:0x58, %r11
    movq (%r11,%rax,8), %rax
    movq androdos_art_current_thread@SECREL32(%rax), %rax
    ret
.seh_endproc
