/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2026 berettavexee (echo-mini-newfw, MIT)
 * Origin: echo-mini-newfw@b979178:fw/link.ld
 *
 * A single image loaded by the stock loader as stage entry 0: code at 0x03050000, data and
 * BSS from 0x03004000 with the vector table first, stack in the 16 KiB below. The loader runs
 * from its own copy at 0x0304a000 while it clears our BSS, with its stack at 0x03088000:
 * data and BSS must end before 0x0304a000, the code before 0x03088000. */
MEMORY
{
    CODE (rx)  : ORIGIN = 0x03050000, LENGTH = 0x30000
    RAM  (rwx) : ORIGIN = 0x03004000, LENGTH = 0x46000
}

ENTRY(Reset_Handler)
_estack = 0x03004000;

SECTIONS
{
    .text : {
        KEEP(*(.text.reset))
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > CODE

    .data : {
        _sdata = .;
        KEEP(*(.vectors))
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > CODE
    _sidata = LOADADDR(.data);

    .bss (NOLOAD) : {
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM
    ASSERT(_ebss <= 0x0304a000, "data and BSS reach the loader's copy of itself (0x0304a000)")
    ASSERT(_sidata + SIZEOF(.data) <= 0x03088000, "code reaches the loader's stack (0x03088000)")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
