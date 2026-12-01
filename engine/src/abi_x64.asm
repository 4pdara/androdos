; Windows x64 <-> System V x86-64 probe bridge.
; The guest has no Windows unwind metadata; faults terminate its job.
option casemap:none
EXTERN host_read_file:PROC
EXTERN host_write_file:PROC
EXTERN host_tls_get_addr:PROC
PUBLIC invoke_guest
PUBLIC guest_read_file
PUBLIC guest_write_file
PUBLIC guest_tls_get_addr
.code
invoke_guest PROC FRAME
    push rdi
    .pushreg rdi
    push rsi
    .pushreg rsi
    sub rsp, 0A8h
    .allocstack 0A8h
    movdqu [rsp+00h], xmm6
    .savexmm128 xmm6, 00h
    movdqu [rsp+10h], xmm7
    .savexmm128 xmm7, 10h
    movdqu [rsp+20h], xmm8
    .savexmm128 xmm8, 20h
    movdqu [rsp+30h], xmm9
    .savexmm128 xmm9, 30h
    movdqu [rsp+40h], xmm10
    .savexmm128 xmm10, 40h
    movdqu [rsp+50h], xmm11
    .savexmm128 xmm11, 50h
    movdqu [rsp+60h], xmm12
    .savexmm128 xmm12, 60h
    movdqu [rsp+70h], xmm13
    .savexmm128 xmm13, 70h
    movdqu [rsp+80h], xmm14
    .savexmm128 xmm14, 80h
    movdqu [rsp+90h], xmm15
    .savexmm128 xmm15, 90h
    .endprolog
    mov rax, rcx
    mov rdi, rdx
    mov rsi, r8
    call rax
    movdqu xmm6, [rsp+00h]
    movdqu xmm7, [rsp+10h]
    movdqu xmm8, [rsp+20h]
    movdqu xmm9, [rsp+30h]
    movdqu xmm10, [rsp+40h]
    movdqu xmm11, [rsp+50h]
    movdqu xmm12, [rsp+60h]
    movdqu xmm13, [rsp+70h]
    movdqu xmm14, [rsp+80h]
    movdqu xmm15, [rsp+90h]
    add rsp, 0A8h
    pop rsi
    pop rdi
    ret
invoke_guest ENDP

guest_read_file PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_read_file
    add rsp, 28h
    ret
guest_read_file ENDP

guest_write_file PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_write_file
    add rsp, 28h
    ret
guest_write_file ENDP
guest_tls_get_addr PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rcx, rdi
    call host_tls_get_addr
    add rsp, 28h
    ret
guest_tls_get_addr ENDP
END
