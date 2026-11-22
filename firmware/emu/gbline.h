/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
 * SPDX-FileCopyrightText: 2025-2026 Mr. Paul (Walnut-CGB, MIT)
 * SPDX-FileCopyrightText: 2018-2023 Mahyar Koshkouei (Peanut-GB, MIT)
 * Origin: walnut-cgb@a42c186:walnut_cgb.h (__gb_draw_line: the sprites as they are there; background and window rewritten a tile at a time) */
/* One line of the picture, as the core's __gb_draw_line gives it but faster: the background
 * and the window are written eight pixels at a time, left to right, from two small tables that
 * spread a nibble of a tile's row over four bytes. Included by gbe.c after the core.
 *
 * It must give the same 160 bytes as the core's function for every state a game can reach:
 * gbe_linetest() (GBE_LINETEST, the PC's ap30-linetest) compares the two on random states.
 * One thing is assumed: outside Color mode the second VRAM bank is all zero (the core never
 * lets a game write it there), where the core's function reads tile attributes from it. */

static uint32_t nib_fwd[16], nib_rev[16];       /* bit 3 first / bit 0 first, a byte each */
static uint32_t gbline_fallbacks;

static void gbline_init(void)
{
    for (uint32_t n = 0; n < 16; n++) {
        nib_fwd[n] = nib_rev[n] = 0;
        for (uint32_t k = 0; k < 4; k++) {
            if (n >> (3 - k) & 1)
                nib_fwd[n] |= 1u << (8 * k);
            if (n >> k & 1)
                nib_rev[n] |= 1u << (8 * k);
        }
    }
}

struct gbline {
    const uint8_t *vram, *map;                  /* the map's row */
    uint32_t lcdc, py, cgb;
    uint8_t shade[4];                           /* outside Color mode: what the four colours become */
};

/* The eight pixels of the map's tile 'col' at px (and their priority bits in Color mode) */
static inline __attribute__((always_inline)) void gbline_tile(const struct gbline *l, uint32_t col, uint8_t *px, uint8_t *prio)
{
    uint32_t idx = l->map[col], att = l->cgb ? l->map[col + 0x2000] : 0, tile, lo, hi;

    tile = l->lcdc & LCDC_TILE_SELECT ? VRAM_TILES_1 + idx * 0x10 : VRAM_TILES_2 + ((idx + 0x80) & 0xff) * 0x10;
    if (att & 0x08)
        tile += 0x2000;
    tile += 2 * (att & 0x40 ? 7 - l->py : l->py);
    uint32_t t1 = l->vram[tile], t2 = l->vram[tile + 1];
    if (att & 0x20) {
        lo = nib_rev[t1 & 15] | nib_rev[t2 & 15] << 1;
        hi = nib_rev[t1 >> 4] | nib_rev[t2 >> 4] << 1;
    } else {
        lo = nib_fwd[t1 >> 4] | nib_fwd[t2 >> 4] << 1;
        hi = nib_fwd[t1 & 15] | nib_fwd[t2 & 15] << 1;
    }
    if (l->cgb) {
        uint32_t base = ((att & 7) << 2) * 0x01010101u, p = (att >> 7) * 0x01010101u;
        lo += base;
        hi += base;
        memcpy(px, &lo, 4);
        memcpy(px + 4, &hi, 4);
        memcpy(prio, &p, 4);
        memcpy(prio + 4, &p, 4);
    } else {
        for (int i = 0; i < 4; i++) {
            px[i] = l->shade[lo >> (8 * i) & 3];
            px[i + 4] = l->shade[hi >> (8 * i) & 3];
        }
    }
}

static void gbline_draw(struct gb_s *gb)
{
    /* eight bytes of margin on each side: tiles are written whole */
    uint8_t buf[8 + LCD_WIDTH + 8], pbuf[8 + LCD_WIDTH + 8];
    uint8_t *const pixels = buf + 8, *const pixelsPrio = pbuf + 8;
    const uint8_t hram_io_ly = gb->hram_io[IO_LY];
    const uint8_t cgbMode = gb->cgb.cgbMode;
    struct gbline l;

    if (gb->display.lcd_draw_line == NULL)
        return;
    if (gb->direct.frame_skip || gb->direct.interlace) {    /* not used here: the core's own way */
        gbline_fallbacks++;
        __gb_draw_line_orig(gb);
        return;
    }
    l.vram = gb->vram;
    l.lcdc = gb->hram_io[IO_LCDC];
    l.cgb = cgbMode;
    for (int i = 0; i < 4; i++)
        l.shade[i] = gb->display.bg_palette[i] | LCD_PALETTE_BG;

    if (cgbMode || l.lcdc & LCDC_BG_ENABLE) {
        uint32_t bg_y = (uint8_t)(hram_io_ly + gb->hram_io[IO_SCY]), scx = gb->hram_io[IO_SCX], col = scx >> 3;

        l.map = gb->vram + (l.lcdc & LCDC_BG_MAP ? VRAM_BMAP_2 : VRAM_BMAP_1) + (bg_y >> 3) * 0x20;
        l.py = bg_y & 7;
        for (int x = -(int)(scx & 7); x < LCD_WIDTH; x += 8, col = (col + 1) & 31)
            gbline_tile(&l, col, pixels + x, pixelsPrio + x);
    } else {
        memset(pixels, 0, LCD_WIDTH);
    }
    if (!cgbMode)
        memset(pixelsPrio, 0, LCD_WIDTH);

    if (l.lcdc & LCDC_WINDOW_ENABLE && hram_io_ly >= gb->display.WY && gb->hram_io[IO_WX] <= 166) {
        /* pixel x shows the window's column x - WX + 7, from x = WX - 7 (0 when WX < 7) */
        int wx = gb->hram_io[IO_WX], start = wx < 7 ? 0 : wx - 7, first = start - wx + 7;
        uint32_t col = (uint32_t)first >> 3;

        l.map = gb->vram + (l.lcdc & LCDC_WINDOW_MAP ? VRAM_BMAP_2 : VRAM_BMAP_1) + (gb->display.window_clear >> 3) * 0x20;
        l.py = gb->display.window_clear & 7;
        for (int x = start - (first & 7); x < LCD_WIDTH; x += 8, col++)
            gbline_tile(&l, col, pixels + x, pixelsPrio + x);
        gb->display.window_clear++;
    }

    /* ---- the sprites: the core's code, unchanged ---- */
	if(gb->hram_io[IO_LCDC] & LCDC_OBJ_ENABLE)
	{
		uint8_t sprite_number;
		uint8_t number_of_sprites = 0;

		struct sprite_data sprites_to_render[MAX_SPRITES_LINE + 1]; // Requires one extra slot for sorting 

		/* Record number of sprites on the line being rendered, limited
		 * to the maximum number sprites that the Game Boy is able to
		 * render on each line (10 sprites). */
		for(sprite_number = 0;
				sprite_number < NUM_SPRITES;
				sprite_number++)
		{
			/* Sprite Y position. */
			uint8_t OY = gb->oam[4 * sprite_number + 0];
			/* Sprite X position. */
			uint8_t OX = gb->oam[4 * sprite_number + 1];

			/* If sprite isn't on this line, continue. */
			if(hram_io_ly +
				(gb->hram_io[IO_LCDC] & LCDC_OBJ_SIZE ? 0 : 8) >= OY
					|| hram_io_ly + 16 < OY)
				continue;

			if (!cgbMode)
			{
			struct sprite_data current;

			current.sprite_number = sprite_number;
			current.x = OX;

			uint8_t place;
			for (place = number_of_sprites; place != 0; place--)
			{
				if(compare_sprites(&sprites_to_render[place - 1], &current) < 0)
					break;
			}
			if(place >= MAX_SPRITES_LINE)
				continue;
			for (uint8_t i = number_of_sprites; i > place; --i) {
				sprites_to_render[i] = sprites_to_render[i - 1];
			}
			if(number_of_sprites < MAX_SPRITES_LINE)
				number_of_sprites++;
			sprites_to_render[place] = current;
			}
			else
			{
				// CGB does not care about the X coordinate of the sprite when it comes to render priority, only the OAM order.
				// Skip the reordering and just fill sprites_to_render until it is full.
				if (number_of_sprites >= MAX_SPRITES_LINE) continue;
				sprites_to_render[number_of_sprites].sprite_number = sprite_number;
				sprites_to_render[number_of_sprites].x = OX;
				number_of_sprites++;
			}
		}

		/* Render each sprite, from low priority to high priority. */
		/* Render the top ten prioritised sprites on this scanline. */
		for(sprite_number = number_of_sprites - 1;
				sprite_number != 0xFF;
				sprite_number--)
		{
			uint8_t s = sprites_to_render[sprite_number].sprite_number;
			uint8_t py, t1, t2, dir, start, end, shift, disp_x;
			/* Sprite Y position. */
			uint8_t OY = gb->oam[4 * s + 0];
			/* Sprite X position. */
			uint8_t OX = gb->oam[4 * s + 1];
			/* Sprite Tile/Pattern Number. */
			uint8_t OT = gb->oam[4 * s + 2]
				     & (gb->hram_io[IO_LCDC] & LCDC_OBJ_SIZE ? 0xFE : 0xFF);
			/* Additional attributes. */
			uint8_t OF = gb->oam[4 * s + 3];

			/* Continue if sprite not visible. */
			if(OX == 0 || OX >= 168)
				continue;

			// y flip
			py = hram_io_ly - OY + 16;

			if(OF & OBJ_FLIP_Y)
				py = (gb->hram_io[IO_LCDC] & LCDC_OBJ_SIZE ? 15 : 7) - py;

			// fetch the tile
			if(cgbMode)
			{
				t1 = gb->vram[((OF & OBJ_BANK) << 10) + VRAM_TILES_1 + OT * 0x10 + 2 * py];
				t2 = gb->vram[((OF & OBJ_BANK) << 10) + VRAM_TILES_1 + OT * 0x10 + 2 * py + 1];
			}
			else
			{
				t1 = gb->vram[VRAM_TILES_1 + OT * 0x10 + 2 * py];
				t2 = gb->vram[VRAM_TILES_1 + OT * 0x10 + 2 * py + 1];
			}

			// handle x flip
			if(OF & OBJ_FLIP_X)
			{
				dir = 1;
				start = (OX < 8 ? 0 : OX - 8);
				end = MIN(OX, LCD_WIDTH);
				shift = 8 - OX + start;
			}
			else
			{
				dir = (uint8_t)-1;
				start = MIN(OX, LCD_WIDTH) - 1;
				end = (OX < 8 ? 0 : OX - 8) - 1;
				shift = OX - (start + 1);
			}

			// copy tile
			t1 >>= shift;
			t2 >>= shift;

			for(disp_x = start; disp_x != end; disp_x += dir)
			{
				uint8_t c = (t1 & 0x1) | ((t2 & 0x1) << 1);
				// check transparency / sprite overlap / background overlap
				if(cgbMode)
				{
					uint8_t isBackgroundDisabled = c && !(gb->hram_io[IO_LCDC] & LCDC_BG_ENABLE);
					uint8_t isPixelPriorityNonConflicting = c &&
															!(pixelsPrio[disp_x] && (pixels[disp_x] & 0x3)) &&
															!((OF & OBJ_PRIORITY) && (pixels[disp_x] & 0x3));

					if(isBackgroundDisabled || isPixelPriorityNonConflicting)
					{
						/* Set pixel colour. */
						pixels[disp_x] = ((OF & OBJ_CGB_PALETTE) << 2) + c + 0x20;  // add 0x20 to differentiate from BG
					}
				}
				else
				if(c && !(OF & OBJ_PRIORITY && !((pixels[disp_x] & 0x3) == gb->display.bg_palette[0])))
				{
					/* Set pixel colour. */
					pixels[disp_x] = (OF & OBJ_PALETTE)
						? gb->display.sp_palette[c + 4]
						: gb->display.sp_palette[c];
					/* Set pixel palette (OBJ0 or OBJ1). */
					pixels[disp_x] |= (OF & OBJ_PALETTE);
					/* Deselect BG palette. */
					pixels[disp_x] &= ~LCD_PALETTE_BG;
				}
				t1 = t1 >> 1;
				t2 = t2 >> 1;
			}
		}
	}

    gb->display.lcd_draw_line(gb, pixels, gb->hram_io[IO_LY]);
}

#ifdef GBE_LINETEST
#include <stdio.h>
static uint8_t lt_got[2][LCD_WIDTH];
static int lt_which;

static void lt_line(struct gb_s *g, const uint8_t *pixels, const uint_fast8_t y)
{
    (void)g;
    (void)y;
    memcpy(lt_got[lt_which], pixels, LCD_WIDTH);
}

static uint32_t lt_state;

static uint32_t lt_rand(void)
{
    lt_state ^= lt_state << 13;
    lt_state ^= lt_state >> 17;
    lt_state ^= lt_state << 5;
    return lt_state;
}

/* Random states of the video part, each drawn by the core's function and by ours: returns how
 * many lines differed (the first few are printed). */
int gbe_linetest(unsigned rounds, unsigned seed)
{
    static struct gb_s g;
    int bad = 0;

    lt_state = seed ? seed : 1;
    gbline_init();
    g.display.lcd_draw_line = lt_line;
    for (unsigned r = 0; r < rounds; r++) {
        int cgb = lt_rand() & 1, kind = lt_rand() % 8;
        g.cgb.cgbMode = (uint8_t)cgb;
        if (r % 16 == 0 || !cgb != !g.vram[0x3fff]) {      /* the tiles and maps, now and then */
            for (unsigned i = 0; i < sizeof g.vram; i++)
                g.vram[i] = (uint8_t)(kind == 0 ? lt_rand() & lt_rand() : lt_rand());
            g.vram[0x3fff] |= 1;
        }
        if (!cgb)
            memset(g.vram + 0x2000, 0, 0x2000);
        uint8_t ly = (uint8_t)(lt_rand() % 144);
        g.hram_io[IO_LY] = ly;
        g.hram_io[IO_LCDC] = (uint8_t)lt_rand();
        g.hram_io[IO_SCX] = (uint8_t)lt_rand();
        g.hram_io[IO_SCY] = (uint8_t)lt_rand();
        g.hram_io[IO_WX] = (uint8_t)(kind < 3 ? lt_rand() % 16 : kind < 5 ? 150 + lt_rand() % 30 : lt_rand());
        g.display.WY = (uint8_t)(kind & 1 ? lt_rand() % 144 : 0);
        for (int i = 0; i < 4; i++)
            g.display.bg_palette[i] = (uint8_t)(lt_rand() & 3);
        for (int i = 0; i < 8; i++)
            g.display.sp_palette[i] = (uint8_t)(lt_rand() & 3);
        for (int i = 0; i < NUM_SPRITES; i++) {
            g.oam[4 * i] = (uint8_t)(lt_rand() % 3 ? ly + lt_rand() % 24 : lt_rand());
            g.oam[4 * i + 1] = (uint8_t)(lt_rand() % 4 ? lt_rand() % 176 : lt_rand());
            g.oam[4 * i + 2] = (uint8_t)lt_rand();
            g.oam[4 * i + 3] = (uint8_t)lt_rand();
        }
        uint8_t wc = (uint8_t)(lt_rand() % 3 ? lt_rand() % 144 : lt_rand()), wc_ref;
        g.display.window_clear = wc;
        lt_which = 0;
        __gb_draw_line_orig(&g);
        wc_ref = g.display.window_clear;
        g.display.window_clear = wc;
        lt_which = 1;
        gbline_draw(&g);
        if (memcmp(lt_got[0], lt_got[1], LCD_WIDTH) || wc_ref != g.display.window_clear) {
            if (bad++ < 5) {
                int x = 0;
                while (x < LCD_WIDTH - 1 && lt_got[0][x] == lt_got[1][x])
                    x++;
                printf("linetest: round %u differs at x %d (%02x, ours %02x): %s, LY %u LCDC %02x SCX %u SCY %u WX %u WY %u "
                       "window line %u (after: %u, ours %u)\n", r, x, lt_got[0][x], lt_got[1][x], cgb ? "Color" : "classic", ly,
                       g.hram_io[IO_LCDC], g.hram_io[IO_SCX], g.hram_io[IO_SCY], g.hram_io[IO_WX], g.display.WY, wc, wc_ref,
                       g.display.window_clear);
            }
        }
    }
    return bad;
}
#endif
