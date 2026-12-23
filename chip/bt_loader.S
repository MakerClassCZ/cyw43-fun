@ SPDX-License-Identifier: MIT
@ Takes the Bluetooth CPU from its ROM. Runs at 0xd8000, called from the idle loop of the ROM. Uses no stack: the host overwrites that RAM.
@ python tools/bt_loader.py turns this file into host/bt_loader.h
    .syntax unified
    .cpu cortex-m3
    .thumb
    ldr r0, =0xe000e180         @ all interrupts off, one by one
    mov r1, #-1
    str r1, [r0]
    str r1, [r0, #4]
    str r1, [r0, #8]
    ldr r0, =0xe000e010         @ system timer off
    movs r2, #0
    str r2, [r0]
    ldr r0, =0xe000ed04         @ forget the pending PendSV and SysTick
    mov r1, #0x0a000000
    str r1, [r0]
    ldr r0, =0x329008           @ watchdog off
    str r2, [r0]
    dsb
    isb
    ldr r0, =0x6fffc0           @ mailbox
    ldr r1, =0xc43b7000         @ CYW_BT_WAITS
    str r1, [r0]
    adds r1, #1
1:  movs r3, #50                @ the host is writing the program meanwhile
2:  subs r3, #1
    bne 2b
    ldr r2, [r0]
    cmp r2, r1
    bne 1b
    ldr r0, =0x200000
    ldr r1, [r0]
    msr msp, r1
    movs r2, #0
    msr control, r2             @ main stack
    isb
    ldr r1, [r0, #4]
    bx r1
    .ltorg
