@ Socket_Recv(fd, address, length, flags). A host MMU walk cannot fault
@ in pages for a guest task. Let RISC OS resolve them before the transfer.
@ Keep privileged memory, invalid ranges and large requests on the original
@ path. Never write to the caller's buffer just to establish a mapping.
.syntax unified
.arm
.text
.ifdef HN_LEGACY
    @ Standalone entry for the 6.00 kit. R11 is the socket SWI offset.
    cmp r11,#5
    bne 3f
.else
    .global hostnet_prepare_recv
    .type hostnet_prepare_recv, %function
hostnet_prepare_recv:
.endif
    cmp r2,#0
    beq 3f
    cmp r2,#65536
    bhi 3f
    cmp r1,#0x8000
    blo 3f
    stmdb sp!,{r0-r6,lr}
    mov r4,r1
    adds r5,r1,r2
    bcs 2f
    mov r0,#0
    mov r1,#0
    mov r2,#0
    mov r3,#0
    svc #0x20040                  @ XOS_ChangeEnvironment 0, read memory limit
    bvs 2f
    cmp r5,r1
    bhi 2f
    mov r0,r4
    mov r1,r5
    svc #0x2003a                  @ XOS_ValidateAddress [start, end)
    bvs 2f
    bcs 2f
1:
    ldrbt r6,[r4],#0             @ User permissions, one byte per page
    add r4,r4,#4096
    lsr r4,r4,#12
    lsl r4,r4,#12
    cmp r4,r5
    blo 1b
2:
    ldmia sp!,{r0-r6,lr}
3:
.ifdef HN_LEGACY
    .word 0                       @ Filled by upgrade-hostnet.py
.else
    bx lr
.endif
