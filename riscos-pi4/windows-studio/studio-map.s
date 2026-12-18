@ Diskless ARMv7 regression. R0 accumulates alternating code results.
@ Page table at 256 KiB. Identity map the first MiB. Alternate the
@ section at VA 6 MiB between two different routines at PA 1 and 2 MiB.
.syntax unified
.arm
.text
.global _start
_start:
    b init
    b fail
    b supervisor
    b fail
    b fail
    b fail
    b fail
    b fail
supervisor:
    cmp lr,r12
    bne fail
    mrs r3,spsr
    and r3,r3,#31
    cmp r3,#16
    bne fail
    add r8,r8,#1
    movs pc,lr
init:
    cpsid if
    mov r1,#0x40000
    movw r2,#0x0c02
    str r2,[r1]
    orr r3,r2,#0x100000
    orr r4,r2,#0x200000
    str r3,[r1,#24]
    mov r2,#0
    mcr p15,0,r2,c2,c0,2
    mcr p15,0,r1,c2,c0,0
    mvn r2,#0
    mcr p15,0,r2,c3,c0,0
    dsb sy
    isb
    mrc p15,0,r2,c1,c0,0
    orr r2,r2,#1
    mcr p15,0,r2,c1,c0,0
    isb
    mov r5,#0x600000
    mov r0,#0
    mov r7,#0
    mov r9,#0x40000
loop:
    tst r7,#1
    streq r3,[r1,#24]
    strne r4,[r1,#24]
    dsb sy
    mcr p15,0,r5,c8,c3,1
    dsb sy
    isb
    blx r5
    tst r7,#1
    moveq r6,#1
    movne r6,#2
    cmp r6,r8
    bne fail
    add r0,r0,r8
    add r7,r7,#1
    cmp r7,r9
    bne loop
    mov r10,#1
    mov r2,#0
    mov r7,#0
line:
    mcr p15,0,r2,c7,c10,1
    mcr p15,0,r2,c7,c11,1
    mcr p15,0,r2,c7,c14,1
    mcr p15,0,r2,c7,c5,1
    add r2,r2,#64
    add r7,r7,#1
    cmp r7,#0x1000000
    bne line
    mov r10,#2
    mov r1,#0x80000
    mcr p15,0,r1,c12,c0,0
    mrc p15,0,r1,c1,c0,0
    bic r1,r1,#0x2000
    mcr p15,0,r1,c1,c0,0
    isb
    mov r8,#0
    mov r9,#0x80000
    adr r12,returned
    cps #16
call_loop:
    cmp r8,r9
    svcne #0x123
returned:
    beq complete
    bcs fail
    b call_loop
complete:
    mov r10,#3
wait:
    b wait
fail:
    mov r10,#4
    b wait
