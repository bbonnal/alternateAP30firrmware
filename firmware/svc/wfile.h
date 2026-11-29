/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* A file of the internal volume read and written in place, at any offset (FatFs): the counters
 * of svc/stats.c and svc/plays.c. One file open at a time; the volume is mounted while it is. */
#ifndef WFILE_H
#define WFILE_H

#include <stdint.h>

int wf_open(const char *path, int write);   /* 0, or < 0 (-100 - FatFs's error: -104 no file) */
/* n bytes at off into buf; what lies past the end of the file reads as zeros. The bytes read
 * from the file (0 past its end), or < 0 */
int wf_read(uint32_t off, void *buf, uint32_t n);
/* n bytes at off; a file shorter than off is first filled with zeros up to it. 0, or < 0 */
int wf_write(uint32_t off, const void *buf, uint32_t n);
int wf_close(void);                         /* 0, or < 0: the writes may not all be there */

#endif
