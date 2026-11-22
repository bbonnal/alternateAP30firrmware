/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* The Game Boy / Game Boy Color emulator as the firmware and the PC tools use it: the
 * Walnut-CGB core behind a small interface, with a cache of 16 KiB ROM banks in front of the
 * file (a ROM is up to 8 MiB; the player has well under 1 MiB of RAM). */
#ifndef GBE_H
#define GBE_H

#include <stdint.h>

#define GBE_W 160
#define GBE_H_ 144
#ifndef GBE_BANKS
#define GBE_BANKS 16            /* banks kept in RAM: 256 KiB */
#endif

/* The eight keys, as bits: 1 = held */
enum { GBE_A = 0x01, GBE_B = 0x02, GBE_SELECT = 0x04, GBE_START = 0x08,
       GBE_RIGHT = 0x10, GBE_LEFT = 0x20, GBE_UP = 0x40, GBE_DOWN = 0x80 };

struct gbe_host {
    /* n bytes of the ROM file from 'offset' into buf: 0, or < 0 */
    int (*rom_read)(uint32_t offset, void *buf, uint32_t n);
    /* one line of the picture, 160 pixels of RGB565, called for lines 0 to 143 of a frame
     * that is drawn */
    void (*line)(const uint16_t *px, int y);
};

/* 0, or < 0: -1 the header cannot be read, -2 a cartridge type the core does not know,
 * -3 a bad header checksum, -4 its save RAM is larger than GBE_SRAM_MAX */
int gbe_start(const struct gbe_host *h);
void gbe_frame(uint8_t keys, int draw);         /* one frame; draw 0: emulated, not drawn */
/* The sound of the frame just run: GBE_AUDIO_FRAMES stereo frames (left, right) at GBE_RATE.
 * Call it once after each gbe_frame(), or not at all (no sound: nothing is computed). One
 * emulated frame lasts 738.35 samples; the 0.05 % that is missing is the caller's to absorb. */
#define GBE_RATE 44100
#define GBE_AUDIO_FRAMES 738
void gbe_audio(int16_t *out);
const char *gbe_title(void);
int gbe_is_color(void);

#define GBE_SRAM_MAX 0x8000u
uint8_t *gbe_sram(uint32_t *size);              /* the cartridge's save RAM */
int gbe_sram_changed(void);                     /* written since the last call */

/* The whole machine as it stands between two frames (processor, memories, picture and sound
 * chips, the save RAM), written and read through the caller's function: n bytes, 0 or < 0.
 * A state belongs to the ROM it was made with and to the build that wrote it.
 * gbe_state_load: 0; -1 not a state of this game and build, the machine is as it was; -2 the
 * file ends early or is damaged, the machine is in pieces: gbe_start() again. */
typedef int (*gbe_io)(void *ctx, void *buf, uint32_t n);
int gbe_state_save(gbe_io write, void *ctx);
int gbe_state_load(gbe_io read, void *ctx);

extern uint32_t gbe_bank_loads, gbe_bank_hits;  /* the cache at work */
extern int gbe_dualfetch;
extern int gbe_fastline;         /* 1 (default): our line drawing (gbline.h); 0: the core's */
int gbe_linetest(unsigned rounds, unsigned seed);   /* builds with GBE_LINETEST only */       /* 1 (default): the core's faster dispatch; 0: the original one */

#endif
