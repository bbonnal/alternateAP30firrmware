/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 *
 * An application started by the boot shim (boot/shim.h): the loader's limits do not apply.
 * Code from 0x03050000 up to the shim (0x0309C000), data and BSS from 0x03004000 with the
 * vector table first, the main stack in the 16 KiB below. */
MEMORY
{
    CODE (rx)  : ORIGIN = 0x03050000, LENGTH = 0x4C000
    RAM  (rwx) : ORIGIN = 0x03004000, LENGTH = 0x4C000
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
    ASSERT(_ebss <= 0x03020000, "data and BSS reach the work area at 0x03020000")

    /* 0x03020000-0x03037fff (96 KiB): core B's input ring while a track plays; the library
     * build's tables while it runs (svc/libbuild.c uses fixed addresses there). Not loaded, not
     * cleared. Then large tables of the services that must not be in the BSS (.screenram). */
    .workarea 0x03020000 (NOLOAD) : {
        . = . + 0x18000;
    }
    .screenram 0x03038000 (NOLOAD) : {
        KEEP(*(.screenram))
    }
    ASSERT(SIZEOF(.screenram) <= 0x10000, "the services' tables reach LVGL's heap (0x03048000)")

    /* LVGL's heap (config/lv_conf.h, LV_MEM_ADR): 32 KiB up to the code at 0x03050000 */
    .lvheap 0x03048000 (NOLOAD) : {
        . = . + 0x8000;
    }

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes) *(.comment) }
}
