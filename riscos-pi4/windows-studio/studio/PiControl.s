@ PiControl, a small 32-bit RISC OS module for the Pi 4 Windows launcher.
@ Compile as one position-independent section. No runtime or ROM patches.
@ Never run a CLI command inside an IRQ handler. Only queue a callback
@ when the host has submitted a command. A reset drops the whole session.
.syntax unified
.arm
.text
.equ XOS_CLI,0x20005
.equ XOS_Module,0x2001e
.equ XOS_Claim,0x2001f
.equ XOS_Release,0x20020
.equ XOS_ReadVarVal,0x20023
.equ XOS_CallEvery,0x2003c
.equ XOS_RemoveTickerEvent,0x2003d
.equ XOS_AddCallBack,0x20054
.equ XOS_RemoveCallBack,0x20055
.equ XOS_Memory,0x20068
.equ STATE,0x14
.equ DATA,0x18
.equ RESULT,0x1c
.equ WS_MMIO,0
.equ WS_BUSY,4
.equ WS_INPUT,8

module:
    .word 0,init-module,final-module,0,title-module,help-module
    .word commands-module,0,0,0,0,0,flags-module
flags:  .word 1
title:  .asciz "PiControl"
help:   .asciz "PiControl\t1.00 (18 Dec 2026)"
.balign 4
missing:
    .word 0x800103
    .asciz "Enable Control Bridge in the Pi 4 settings first"
.balign 4
inuse:
    .word 0x800104
    .asciz "PiControl is executing a command"
.balign 4
init:
    push {r1-r11,lr}
    mov r11,r12
    mov r0,#13
    ldr r1,=0xfe005000
    mov r2,#4096
    svc XOS_Memory
    bvs fail
    cmp r3,#0
    beq offline
    mov r9,r3
    ldr r0,[r9,#STATE]
    bic r0,r0,#255
    ldr r1,=0x50494300
    cmp r0,r1
    @ A PreDesk copy must boot quietly with the bridge switched off,
    @ including under the older Pi 4 launcher. No ticker or workspace.
    bne dormant
    mov r0,#6
    mov r1,#0
    ldr r3,=WS_INPUT+1024
    svc XOS_Module
    bvs fail
    str r2,[r11]
    str r9,[r2,#WS_MMIO]
    mov r0,#0
    str r0,[r2,#WS_BUSY]
    mov r0,#5
    adr r1,tick
    svc XOS_CallEvery
    bvs unclaim
    mov r0,#1
    str r0,[r9,#STATE]
    msr CPSR_f,#0
    pop {r1-r11,pc}
dormant:
    mov r0,#0
    str r0,[r11]
    msr CPSR_f,#0
    pop {r1-r11,pc}
unclaim:
    mov r8,r0
    ldr r2,[r11]
    mov r0,#7
    svc XOS_Module
    mov r0,#0
    str r0,[r11]
    mov r0,r8
    b fail
offline:
    adr r0,missing
fail:
    msr CPSR_f,#0x10000000
    pop {r1-r11,pc}
.ltorg
final:
    push {r1-r11,lr}
    mov r11,r12
    ldr r10,[r11]
    cmp r10,#0
    beq finished
    ldr r0,[r10,#WS_BUSY]
    cmp r0,#2
    adreq r0,inuse
    beq fail
    adr r0,tick
    mov r1,r10
    svc XOS_RemoveTickerEvent
    bvs fail
    adr r0,callback
    mov r1,r10
    svc XOS_RemoveCallBack
    ldr r1,[r10,#WS_MMIO]
    mov r0,#0
    str r0,[r1,#STATE]
    str r0,[r11]
    mov r0,#7
    mov r2,r10
    svc XOS_Module
finished:
    msr CPSR_f,#0
    pop {r1-r11,pc}

tick:
    push {r0-r3,r12,lr}
    ldr r0,[r12,#WS_BUSY]
    cmp r0,#0
    bne tick_end
    ldr r1,[r12,#WS_MMIO]
    ldr r0,[r1,#STATE]
    and r0,r0,#255
    cmp r0,#1
    bne tick_end
    str r0,[r12,#WS_BUSY]
    mov r1,r12
    adr r0,callback
    svc XOS_AddCallBack
    movvs r0,#0
    strvs r0,[r12,#WS_BUSY]
tick_end:
    pop {r0-r3,r12,pc}

@ WrchV. R12 is the register base for this invocation. Intercept the
@ character and return to the vector caller, leaving registers untouched.
wrch:
    str r0,[r12,#DATA]
    pop {pc}
clearcode: .asciz "SetEval Sys$ReturnCode 0"
.balign 4
returncode: .asciz "Sys$ReturnCode"
.balign 4

callback:
    push {r0-r12,lr}
    mov r11,r12
    mov r0,#2
    str r0,[r11,#WS_BUSY]
    ldr r10,[r11,#WS_MMIO]
    add r9,r11,#WS_INPUT
    mov r1,#0
read_next:
    ldr r0,[r10,#DATA]
    strb r0,[r9,r1]
    add r1,r1,#1
    cmp r0,#0
    beq received
    cmp r1,#1024
    blo read_next
    mvn r8,#0
    b report
received:
    cmp r1,#1
    beq done
    mov r0,#3
    adr r1,wrch
    mov r2,r10
    svc XOS_Claim
    bvs claim_failed
    adr r0,clearcode
    svc XOS_CLI
    mov r0,r9
    svc XOS_CLI
    bvs cli_error
    mov r8,#0
    adr r0,returncode
    mov r1,r9
    mov r2,#32
    mov r3,#0
    mov r4,#0
    svc XOS_ReadVarVal
    bvs release
    cmp r4,#1
    ldreq r8,[r9]
    beq release
    @ SetEval can leave a decimal string instead of a binary integer.
    mov r1,#0
    mov r3,#10
digit:
    cmp r1,r2
    bhs release
    ldrb r0,[r9,r1]
    sub r0,r0,#48
    cmp r0,#9
    bhi release
    mla r8,r3,r8,r0
    add r1,r1,#1
    b digit
cli_error:
    mov r7,#1
    b message
claim_failed:
    mov r7,#0
message:
    mov r8,#1
    add r1,r0,#4
    mov r2,#252
emit:
    ldrb r0,[r1],#1
    cmp r0,#0
    beq end_message
    str r0,[r10,#DATA]
    subs r2,r2,#1
    bne emit
end_message:
    mov r0,#10
    str r0,[r10,#DATA]
    cmp r7,#0
    beq report
release:
    mov r0,#3
    adr r1,wrch
    mov r2,r10
    svc XOS_Release
report:
    str r8,[r10,#RESULT]
done:
    mov r0,#0
    str r0,[r11,#WS_BUSY]
    pop {r0-r12,pc}

@ Report the guest's own DRAM view. Keep the product in two registers,
@ since page count times page size can exceed 32 bits on specialist ROMs.
.balign 4
commands:
    .asciz "Pi4Memory"
    .balign 4
    .word memory-module,0,syntax-module,description-module
    .byte 0
syntax: .asciz "Syntax: *Pi4Memory"
description: .asciz "*Pi4Memory reports the DRAM recognised by RISC OS."
.balign 4
suffix: .asciz " MiB of DRAM ("
.balign 4
pages: .asciz " pages x "
.balign 4
bytes: .asciz " bytes)"
.balign 4
memory:
    push {r1-r7,lr}
    mov r0,#0x108
    svc XOS_Memory
    bvs memory_end
    mov r4,r1
    mov r5,r2
    umull r6,r7,r4,r5
    lsr r0,r6,#20
    orr r0,r0,r7,lsl #12
    mov lr,pc
    b decimal
    bvs memory_end
    adr r0,suffix
    svc 0x20002
    bvs memory_end
    mov r0,r4
    mov lr,pc
    b decimal
    bvs memory_end
    adr r0,pages
    svc 0x20002
    bvs memory_end
    mov r0,r5
    mov lr,pc
    b decimal
    bvs memory_end
    adr r0,bytes
    svc 0x20002
    svcvc 0x20003
memory_end:
    pop {r1-r7,pc}
decimal:
    @ OS_CLI invokes a module command in SVC mode. SWIs replace LR_svc.
    push {r3,lr}
    sub sp,sp,#16
    mov r1,sp
    mov r2,#16
    svc 0x200d8
    movvc r0,sp
    svcvc 0x20002
    add sp,sp,#16
    pop {r3,pc}
