/* AndroDos register canary for the AArch64 TLSDESC calling convention. */
.text
.globl androdos_tls_abi_canary
.type androdos_tls_abi_canary,%function
androdos_tls_abi_canary:
    sub sp, sp, #192
    stp x19,x20,[sp,#0]
    stp x29,x30,[sp,#16]
    stp q8,q9,[sp,#32]
    stp q10,q11,[sp,#64]
    stp q12,q13,[sp,#96]
    stp q14,q15,[sp,#128]
    mov x2,#102
    mov x3,#103
    mov x4,#104
    mov x5,#105
    mov x6,#106
    mov x7,#107
    mov x8,#108
    mov x9,#109
    mov x10,#110
    mov x11,#111
    mov x12,#112
    mov x13,#113
    mov x14,#114
    mov x15,#115
    mov x16,#116
    mov x17,#117
    movi v0.16b,#1
    movi v1.16b,#2
    movi v2.16b,#3
    movi v3.16b,#4
    movi v4.16b,#5
    movi v5.16b,#6
    movi v6.16b,#7
    movi v7.16b,#8
    movi v8.16b,#9
    movi v9.16b,#10
    movi v10.16b,#11
    movi v11.16b,#12
    movi v12.16b,#13
    movi v13.16b,#14
    movi v14.16b,#15
    movi v15.16b,#16
    movi v16.16b,#17
    movi v17.16b,#18
    movi v18.16b,#19
    movi v19.16b,#20
    movi v20.16b,#21
    movi v21.16b,#22
    movi v22.16b,#23
    movi v23.16b,#24
    movi v24.16b,#25
    movi v25.16b,#26
    movi v26.16b,#27
    movi v27.16b,#28
    movi v28.16b,#29
    movi v29.16b,#30
    movi v30.16b,#31
    movi v31.16b,#32
    adrp x0,:tlsdesc:androdos_tls_counter
    ldr x1,[x0,:tlsdesc_lo12:androdos_tls_counter]
    add x0,x0,:tlsdesc_lo12:androdos_tls_counter
    str x1,[sp,#160]
    mov x19,#0xa0000000
    msr nzcv,x19
    .tlsdesccall androdos_tls_counter
    blr x1
    mrs x19,nzcv
    mov x20,#0xa0000000
    cmp x19,x20
    b.ne 9f
    ldr x19,[sp,#160]
    cmp x1,x19
    b.ne 9f
    cmp x2,#102
    b.ne 9f
    cmp x3,#103
    b.ne 9f
    cmp x4,#104
    b.ne 9f
    cmp x5,#105
    b.ne 9f
    cmp x6,#106
    b.ne 9f
    cmp x7,#107
    b.ne 9f
    cmp x8,#108
    b.ne 9f
    cmp x9,#109
    b.ne 9f
    cmp x10,#110
    b.ne 9f
    cmp x11,#111
    b.ne 9f
    cmp x12,#112
    b.ne 9f
    cmp x13,#113
    b.ne 9f
    cmp x14,#114
    b.ne 9f
    cmp x15,#115
    b.ne 9f
    cmp x16,#116
    b.ne 9f
    cmp x17,#117
    b.ne 9f
    movz x20,#257
    movk x20,#257,lsl #16
    movk x20,#257,lsl #32
    movk x20,#257,lsl #48
    umov x19,v0.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v0.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#514
    movk x20,#514,lsl #16
    movk x20,#514,lsl #32
    movk x20,#514,lsl #48
    umov x19,v1.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v1.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#771
    movk x20,#771,lsl #16
    movk x20,#771,lsl #32
    movk x20,#771,lsl #48
    umov x19,v2.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v2.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#1028
    movk x20,#1028,lsl #16
    movk x20,#1028,lsl #32
    movk x20,#1028,lsl #48
    umov x19,v3.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v3.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#1285
    movk x20,#1285,lsl #16
    movk x20,#1285,lsl #32
    movk x20,#1285,lsl #48
    umov x19,v4.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v4.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#1542
    movk x20,#1542,lsl #16
    movk x20,#1542,lsl #32
    movk x20,#1542,lsl #48
    umov x19,v5.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v5.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#1799
    movk x20,#1799,lsl #16
    movk x20,#1799,lsl #32
    movk x20,#1799,lsl #48
    umov x19,v6.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v6.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#2056
    movk x20,#2056,lsl #16
    movk x20,#2056,lsl #32
    movk x20,#2056,lsl #48
    umov x19,v7.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v7.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#2313
    movk x20,#2313,lsl #16
    movk x20,#2313,lsl #32
    movk x20,#2313,lsl #48
    umov x19,v8.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v8.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#2570
    movk x20,#2570,lsl #16
    movk x20,#2570,lsl #32
    movk x20,#2570,lsl #48
    umov x19,v9.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v9.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#2827
    movk x20,#2827,lsl #16
    movk x20,#2827,lsl #32
    movk x20,#2827,lsl #48
    umov x19,v10.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v10.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#3084
    movk x20,#3084,lsl #16
    movk x20,#3084,lsl #32
    movk x20,#3084,lsl #48
    umov x19,v11.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v11.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#3341
    movk x20,#3341,lsl #16
    movk x20,#3341,lsl #32
    movk x20,#3341,lsl #48
    umov x19,v12.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v12.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#3598
    movk x20,#3598,lsl #16
    movk x20,#3598,lsl #32
    movk x20,#3598,lsl #48
    umov x19,v13.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v13.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#3855
    movk x20,#3855,lsl #16
    movk x20,#3855,lsl #32
    movk x20,#3855,lsl #48
    umov x19,v14.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v14.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#4112
    movk x20,#4112,lsl #16
    movk x20,#4112,lsl #32
    movk x20,#4112,lsl #48
    umov x19,v15.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v15.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#4369
    movk x20,#4369,lsl #16
    movk x20,#4369,lsl #32
    movk x20,#4369,lsl #48
    umov x19,v16.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v16.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#4626
    movk x20,#4626,lsl #16
    movk x20,#4626,lsl #32
    movk x20,#4626,lsl #48
    umov x19,v17.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v17.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#4883
    movk x20,#4883,lsl #16
    movk x20,#4883,lsl #32
    movk x20,#4883,lsl #48
    umov x19,v18.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v18.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#5140
    movk x20,#5140,lsl #16
    movk x20,#5140,lsl #32
    movk x20,#5140,lsl #48
    umov x19,v19.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v19.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#5397
    movk x20,#5397,lsl #16
    movk x20,#5397,lsl #32
    movk x20,#5397,lsl #48
    umov x19,v20.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v20.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#5654
    movk x20,#5654,lsl #16
    movk x20,#5654,lsl #32
    movk x20,#5654,lsl #48
    umov x19,v21.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v21.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#5911
    movk x20,#5911,lsl #16
    movk x20,#5911,lsl #32
    movk x20,#5911,lsl #48
    umov x19,v22.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v22.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#6168
    movk x20,#6168,lsl #16
    movk x20,#6168,lsl #32
    movk x20,#6168,lsl #48
    umov x19,v23.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v23.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#6425
    movk x20,#6425,lsl #16
    movk x20,#6425,lsl #32
    movk x20,#6425,lsl #48
    umov x19,v24.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v24.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#6682
    movk x20,#6682,lsl #16
    movk x20,#6682,lsl #32
    movk x20,#6682,lsl #48
    umov x19,v25.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v25.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#6939
    movk x20,#6939,lsl #16
    movk x20,#6939,lsl #32
    movk x20,#6939,lsl #48
    umov x19,v26.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v26.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#7196
    movk x20,#7196,lsl #16
    movk x20,#7196,lsl #32
    movk x20,#7196,lsl #48
    umov x19,v27.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v27.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#7453
    movk x20,#7453,lsl #16
    movk x20,#7453,lsl #32
    movk x20,#7453,lsl #48
    umov x19,v28.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v28.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#7710
    movk x20,#7710,lsl #16
    movk x20,#7710,lsl #32
    movk x20,#7710,lsl #48
    umov x19,v29.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v29.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#7967
    movk x20,#7967,lsl #16
    movk x20,#7967,lsl #32
    movk x20,#7967,lsl #48
    umov x19,v30.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v30.d[1]
    cmp x19,x20
    b.ne 9f
    movz x20,#8224
    movk x20,#8224,lsl #16
    movk x20,#8224,lsl #32
    movk x20,#8224,lsl #48
    umov x19,v31.d[0]
    cmp x19,x20
    b.ne 9f
    umov x19,v31.d[1]
    cmp x19,x20
    b.ne 9f
    mov x0,#1
    b 10f
9:
    mov x0,#0
10:
    ldp q8,q9,[sp,#32]
    ldp q10,q11,[sp,#64]
    ldp q12,q13,[sp,#96]
    ldp q14,q15,[sp,#128]
    ldp x29,x30,[sp,#16]
    ldp x19,x20,[sp,#0]
    add sp,sp,#192
    ret
.size androdos_tls_abi_canary,.-androdos_tls_abi_canary
