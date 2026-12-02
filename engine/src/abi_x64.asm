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
EXTERN host_resource_map:PROC
PUBLIC guest_resource_map
EXTERN host_resource_map_low4g:PROC
PUBLIC guest_resource_map_low4g
EXTERN host_resource_protect:PROC
PUBLIC guest_resource_protect
EXTERN host_resource_unmap:PROC
PUBLIC guest_resource_unmap
EXTERN host_resource_create:PROC
PUBLIC guest_resource_create
EXTERN host_resource_join:PROC
PUBLIC guest_resource_join
EXTERN host_resource_self:PROC
PUBLIC guest_resource_self
EXTERN host_resource_wait:PROC
PUBLIC guest_resource_wait
EXTERN host_resource_wake:PROC
PUBLIC guest_resource_wake
EXTERN host_resource_sync_wait:PROC
PUBLIC guest_resource_sync_wait
EXTERN host_resource_sync_wake:PROC
PUBLIC guest_resource_sync_wake
EXTERN host_resource_storage:PROC
PUBLIC guest_resource_storage
EXTERN host_resource_clock:PROC
PUBLIC guest_resource_clock
EXTERN host_resource_palette:PROC
PUBLIC guest_resource_palette
EXTERN host_resource_art_dex:PROC
PUBLIC guest_resource_art_dex
EXTERN host_resource_art_memmap:PROC
PUBLIC guest_resource_art_memmap
EXTERN host_native_width:PROC
PUBLIC guest_native_width
EXTERN host_native_height:PROC
PUBLIC guest_native_height
EXTERN host_native_format:PROC
PUBLIC guest_native_format
EXTERN host_native_lock:PROC
PUBLIC guest_native_lock
EXTERN host_native_post:PROC
PUBLIC guest_native_post
EXTERN host_native_log:PROC
PUBLIC guest_native_log
EXTERN host_native_finish:PROC
PUBLIC guest_native_finish
PUBLIC invoke_native
.code
invoke_native PROC FRAME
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
    mov rdx, r9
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
invoke_native ENDP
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
guest_resource_map PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_map
    add rsp, 28h
    ret
guest_resource_map ENDP

guest_resource_map_low4g PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_map_low4g
    add rsp, 28h
    ret
guest_resource_map_low4g ENDP

guest_resource_protect PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_protect
    add rsp, 28h
    ret
guest_resource_protect ENDP

guest_resource_unmap PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_unmap
    add rsp, 28h
    ret
guest_resource_unmap ENDP

guest_resource_create PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_create
    add rsp, 28h
    ret
guest_resource_create ENDP

guest_resource_join PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_join
    add rsp, 28h
    ret
guest_resource_join ENDP

guest_resource_self PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    call host_resource_self
    add rsp, 28h
    ret
guest_resource_self ENDP

guest_resource_wait PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_wait
    add rsp, 28h
    ret
guest_resource_wait ENDP

guest_resource_wake PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_wake
    add rsp, 28h
    ret
guest_resource_wake ENDP
guest_resource_sync_wait PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_sync_wait
    add rsp, 28h
    ret
guest_resource_sync_wait ENDP

guest_resource_sync_wake PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_sync_wake
    add rsp, 28h
    ret
guest_resource_sync_wake ENDP
guest_resource_storage PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_storage
    add rsp, 28h
    ret
guest_resource_storage ENDP

guest_resource_clock PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rcx, rdi
    call host_resource_clock
    add rsp, 28h
    ret
guest_resource_clock ENDP

guest_resource_palette PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rdx, rsi
    mov rcx, rdi
    call host_resource_palette
    add rsp, 28h
    ret
guest_resource_palette ENDP

guest_resource_art_dex PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rcx, rdi
    call host_resource_art_dex
    add rsp, 28h
    ret
guest_resource_art_dex ENDP

guest_resource_art_memmap PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov rcx, rdi
    call host_resource_art_memmap
    add rsp, 28h
    ret
guest_resource_art_memmap ENDP
guest_native_width PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_width
    add rsp, 28h
    ret
guest_native_width ENDP

guest_native_height PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_height
    add rsp, 28h
    ret
guest_native_height ENDP

guest_native_format PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_format
    add rsp, 28h
    ret
guest_native_format ENDP

guest_native_lock PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_lock
    add rsp, 28h
    ret
guest_native_lock ENDP

guest_native_post PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_post
    add rsp, 28h
    ret
guest_native_post ENDP

guest_native_log PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_log
    add rsp, 28h
    ret
guest_native_log ENDP

guest_native_finish PROC FRAME
    sub rsp, 28h
    .allocstack 28h
    .endprolog
    mov r8, rdx
    mov rdx, rsi
    mov rcx, rdi
    call host_native_finish
    add rsp, 28h
    ret
guest_native_finish ENDP

END
