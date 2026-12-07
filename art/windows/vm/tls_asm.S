// A6 M0: the current ART Thread* from its fixed TEB TLS slot (index 63,
// TEB.TlsSlots[63] at %gs:0x1678). GS continues to identify the Windows TEB.
// No function calls, dynamic TLS allocation, or borrowed segment registers.
.text
.globl androdos_windows_asm_current_thread
.def androdos_windows_asm_current_thread; .scl 2; .type 32; .endef
.seh_proc androdos_windows_asm_current_thread
androdos_windows_asm_current_thread:
.seh_endprologue
    movq %gs:0x1678, %rax
    ret
.seh_endproc
