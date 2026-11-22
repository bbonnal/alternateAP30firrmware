/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * QEMU mps2-an385: code from 0 (the boot table first), data from 0x20000000; otherwise as apps/main.ld */
MEMORY
{
    CODE (rx)  : ORIGIN = 0x00000000, LENGTH = 0x100000
    RAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 0x100000
}
ENTRY(Reset_Handler)
_estack = 0x20100000;
SECTIONS
{
    .text : { KEEP(*(.boot)) KEEP(*(.text.reset)) *(.text*) *(.rodata*) . = ALIGN(4); } > CODE
    .data : { _sdata = .; KEEP(*(.vectors)) *(.data*) . = ALIGN(4); _edata = .; } > RAM AT > CODE
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; end = .; } > RAM
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
