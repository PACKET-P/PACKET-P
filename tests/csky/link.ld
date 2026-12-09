/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The PACKET/P Authors */
/* everything in RAM (QEMU 'virt': RAM from 0); the loader places each section */
ENTRY(_start)
MEMORY { RAM (rwx) : ORIGIN = 0x00100000, LENGTH = 15M }
SECTIONS {
  .text : { *(.text.start) *(.text*) *(.rodata*) . = ALIGN(4); } > RAM
  .data : { *(.data*) *(.sdata*) . = ALIGN(4); } > RAM
  .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); __bss_end = .; } > RAM
  . = ALIGN(8); end = .; _end = .;
  __stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
