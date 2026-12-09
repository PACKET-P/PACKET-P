// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
/* start.S - bare-metal entry for QEMU's generic C-SKY 'virt' machine
 * (XuanTie QEMU 9 with the csky-rust-buildroot patches): stack, .bss, main,
 * then the qemu-exit device at 0xffffc000 with main's return value. */
    .text
    .global _start
_start:
    lrw     r0, __stack_top
    mov     sp, r0
    lrw     r1, __bss_start
    lrw     r2, __bss_end
    movi    r3, 0
1:  cmphs   r1, r2
    bt      2f
    stw     r3, (r1, 0)
    addi    r1, 4
    br      1b
2:  jbsr    main
    lrw     r1, 0xffffc000
    stw     r0, (r1, 0)
3:  br      3b
