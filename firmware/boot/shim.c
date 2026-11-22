/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The boot shim: see shim.h. Rules it keeps:
 *  - it never writes the eMMC;
 *  - a rescue key (D-pad Right) held at any start with USB power leads to the loader's USB mode;
 *  - three starts in a row without a "healthy" mark from the application lead there too;
 *  - an application is started only if its CRC is right; the other slot is tried otherwise. */
#include "shim.h"
#include "board_ap30.h"
#include "emmc.h"
#include "regs.h"

extern uint32_t _lres[], _sres[], _eres[], _srbss[], _erbss[];
void shim_main(void);
void shim_fault(void);
void shim_stub(void);
void shim_stub_c(void);

/* ---- what the loader starts: the stub at 0x03050000 and its vector table at 0x03004000 ---- */
__attribute__((section(".bootvec"), used))
static void (*const bootvec[8])(void) = {
    (void (*)(void))0x03004000u, shim_stub, shim_stub, shim_stub, shim_stub, shim_stub, shim_stub, 0,
};

/* The stub runs where the loader put it and calls nothing outside its own section. Before it
 * moves the shim, it counts this start in PMU-SRAM (BOOT_COUNT, cleared by an application that
 * says it is alive): at the fourth start in a row with USB power, it goes to the loader's USB
 * mode by itself. With SHIM_WDT it also arms the watchdog, so that a hang anywhere after this
 * point becomes a reset, and three of them the loader's USB mode. */
#define STUB __attribute__((section(".stub"), used))

STUB static void stub_spin(void)
{
    for (volatile uint32_t i = 0; i < 4000; i++)
        ;
}

STUB __attribute__((noreturn)) void shim_stub_c(void)
{
    volatile uint32_t *cnt = &BOOT_COUNT, *chk = &BOOT_COUNT_CHK;
    uint32_t n = *chk == (*cnt ^ BOOT_COUNT_KEY) ? *cnt : 0;

    if (n >= 3 && (REG(GRF_SOC_STATUS) & GRF_VBUS)) {
        *cnt = 0;
        *chk = BOOT_COUNT_KEY;
        REG(CRU_MODE_CON) = 0x00010000;         /* the crystal state the loader expects */
        stub_spin();
        REG(CRU_CLKSEL0) = 0xffff0000;
        stub_spin();
        REG(CRU_CLKSEL1) = 0x03000000;
        stub_spin();
        REG(PMU_SYS_REG3) = PMU_SYS_REG3_MASK | BOOTTAG_LOADER_USB;
        REG(SCB_AIRCR) = 0x05fa0004;
        for (;;)
            ;
    }
    n++;
    *cnt = n;
    *chk = n ^ BOOT_COUNT_KEY;
#ifdef SHIM_WDT
    REG(WDT_TORR) = 12;                         /* 2^28 PCLK cycles: seconds at any clock here */
    REG(WDT_CRR) = WDT_KICK;
    REG(WDT_CR) = 2u << 2 | 1u;
#endif
    volatile uint32_t *s = (volatile uint32_t *)_lres, *d = (volatile uint32_t *)_sres;
    while (d < (volatile uint32_t *)_eres)
        *d++ = *s++;
    for (d = (volatile uint32_t *)_srbss; d < (volatile uint32_t *)_erbss; d++)
        *d = 0;
    __asm volatile (
        "ldr   sp, =0x0309ff00\n"
        "ldr   r0, =shim_main\n"
        "bx    r0\n"
        ".ltorg\n");
    for (;;)
        ;
}

__attribute__((section(".stub.entry"), naked, noreturn, used)) void shim_stub(void)
{
    __asm volatile (
        "cpsid i\n"
        "ldr   sp, =0x03004000\n"              /* the 16 KiB below: the loader ran there */
        "b     shim_stub_c\n"
        ".ltorg\n");
}

/* ---- the resident part, in PMU-SRAM ---- */
__attribute__((section(".vectors"), used))
static void (*const vectors[16])(void) = {
    (void (*)(void))SHIM_STACK_TOP, shim_main, shim_fault, shim_fault, shim_fault, shim_fault, shim_fault,
    0, 0, 0, 0, shim_fault, shim_fault, 0, shim_fault, SysTick_Handler,
};

static void to_loader_or_off(void)
{
    if (vbus())
        reboot_loader_usb();
    power_hold(0);
    for (;;)
        ;
}

void shim_fault(void)
{
    __asm volatile ("cpsid i");
    REG(SYST_CSR) = 0;
    to_loader_or_off();
}

/* fault_report() is what kern's handlers call; the shim has no screen and no log */
void fault_report(const uint32_t *frame, uint32_t exc)
{
    (void)frame;
    (void)exc;
    shim_fault();
}

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    static const uint32_t t[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    uint32_t c = 0xffffffffu;
    while (n--) {
        c ^= *p++;
        c = t[c & 15] ^ (c >> 4);
        c = t[c & 15] ^ (c >> 4);
    }
    return ~c;
}

static int name_is(const char *a, const char *b)
{
    for (int i = 0; i < 8; i++) {
        if (a[i] != b[i])
            return 0;
        if (!a[i])
            break;
    }
    return 1;
}

static uint32_t sec[128];
static struct pack_dir dir;

/* Loads application 'name' from slot k. Returns SHIM_OK and the entry in *out. */
static int load(int k, const char *name, struct pack_entry *out)
{
    const uint8_t *h = (const uint8_t *)sec;
    uint32_t base = k ? SLOT_SECTORS : 0;

    if (emmc_read(base, 1, sec) || h[0x1f8] != 'R' || h[0x1f9] != 'K' || h[0x1fe] != 'F' || h[0x1ff] != 'W')
        return SHIM_NO_HEADER;
    uint32_t off = sec[PACK_HDR_SLOT / 4], len = sec[PACK_HDR_SLOT / 4 + 1], fwend = sec[0x1f4 / 4];
    if (!len || off % 512 || off + 512 > fwend || emmc_read(base + off / 512, 1, &dir) ||
        dir.magic != PACK_MAGIC || dir.count > 15)
        return SHIM_NO_DIR;
    for (uint32_t i = 0; i < dir.count; i++) {
        struct pack_entry *e = &dir.e[i];
        if (!name_is(e->name, name))
            continue;
        uint32_t padded = (e->size + 511) & ~511u;
        if (e->offset % 512 || !e->size || e->offset + padded > fwend || e->load & 3 ||
            e->load < 0x03000000u || e->load + padded > SHIM_BASE || e->load + padded < e->load ||
            e->vectors < e->load || e->vectors + 8 > e->load + e->size)
            return SHIM_BAD_RANGE;
        if (emmc_read(base + e->offset / 512, padded / 512, (void *)(uintptr_t)e->load))
            return SHIM_READ;
        if (crc32((const uint8_t *)(uintptr_t)e->load, e->size) != e->crc)
            return SHIM_CRC;
        *out = *e;
        return SHIM_OK;
    }
    return SHIM_NO_APP;
}

__attribute__((noreturn)) void shim_main(void)
{
    struct boot_block *bb = BOOT_BLOCK;
    uint32_t tag = REG(PMU_SYS_REG3);

    REG(SCB_VTOR) = (uint32_t)vectors;
    REG(SYST_CSR) = 0;
    for (int i = 0; i < 8; i++) {
        REG(NVIC_ICER + 4 * i) = 0xffffffff;
        REG(NVIC_ICPR + 4 * i) = 0xffffffff;
    }
    power_hold(1);
    REG(0x60080804u) |= 2u;                     /* USB soft disconnect */
    clock_crystal();
    timer_init();
    __asm volatile ("cpsie i");

    if (bb->magic != BOOT_MAGIC) {              /* first start of this power cycle */
        for (uint32_t *p = (uint32_t *)bb; p < (uint32_t *)(bb + 1); p++)
            *p = 0;
        bb->magic = BOOT_MAGIC;
    }

    /* Rescue key: D-pad Right is the lowest band of the ladder (0 measured; below 70) */
    unsigned low = 0;
    for (int i = 0; i < 4; i++) {
        if (adc_read(ADC_KEYS) < 70)
            low++;
        udelay(2000);
    }
    if (low == 4 && vbus()) {
        BOOT_COUNT = 0;
        BOOT_COUNT_CHK = BOOT_COUNT_KEY;
        reboot_loader_usb();
    }
    bb->starts = BOOT_COUNT;                    /* counted by the stub */

    const char *name = bb->request[0] ? bb->request : "main";
    uint32_t t0 = millis(), status = 0;
    struct pack_entry e;
    int r = SHIM_READ, slot = 0;
    if (!emmc_probe()) {
        for (slot = 0; slot < 2; slot++) {
            r = load(slot, name, &e);
            if (r == SHIM_OK)
                break;
            status = status << 4 | (uint32_t)r;
        }
    }
    if (r != SHIM_OK && bb->request[0]) {       /* the requested one is missing: the default */
        bb->request[0] = 0;
        reboot();
    }
    if (r != SHIM_OK)
        to_loader_or_off();

    for (int i = 0; i < 8; i++)
        bb->app[i] = e.name[i];
    bb->request[0] = 0;
    bb->slot = (uint32_t)slot;
    bb->status = status;
    bb->boot_tag = tag;
    bb->load_ms = millis() - t0;

    __asm volatile ("cpsid i");
    REG(SYST_CSR) = 0;
    const uint32_t *v = (const uint32_t *)(uintptr_t)e.vectors;
    uint32_t sp = v[0], pc = v[1];
    __asm volatile (
        "mov   r0, %0\n"        /* as the stock loader: r0 = vector table, r1 = SP, r2 = reset */
        "mov   r1, %1\n"
        "mov   r2, %2\n"
        "msr   msp, r1\n"
        "bx    r2\n" : : "r"(e.vectors), "r"(sp), "r"(pc) : "r0", "r1", "r2");
    for (;;)
        ;
}
