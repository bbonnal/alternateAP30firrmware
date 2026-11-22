/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 *
 * The boot shim (shim.h). What the stock loader sees as stage entry 0: the stub and the load
 * copy of everything else at 0x03050000, an 8-word vector table as "data" at 0x03004000, no
 * BSS. The shim proper runs from the top of PMU-SRAM, where the stub copies it. */
MEMORY
{
    STUB (rx)  : ORIGIN = 0x03050000, LENGTH = 0x4000
    VEC  (rw)  : ORIGIN = 0x03004000, LENGTH = 0x40
    RES  (rwx) : ORIGIN = 0x0309c000, LENGTH = 0x3000
}

ENTRY(shim_stub)

SECTIONS
{
    .stub : {
        KEEP(*(.stub.entry))
        KEEP(*(.stub))
        . = ALIGN(4);
    } > STUB

    .data : {
        KEEP(*(.bootvec))
    } > VEC AT > STUB

    .res : {
        _sres = .;
        KEEP(*(.vectors))
        *(.text*)
        *(.rodata*)
        *(.data*)
        . = ALIGN(4);
        _eres = .;
    } > RES AT > STUB
    _lres = LOADADDR(.res);

    .rbss (NOLOAD) : {
        _srbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _erbss = .;
    } > RES
    ASSERT(_erbss <= 0x0309f000, "the shim reaches its own stack (0x0309F000)")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
