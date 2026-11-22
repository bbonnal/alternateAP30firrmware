/* SPDX-License-Identifier: GPL-3.0-or-later
 * SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors */
/* What played when the device was switched off, kept in /AP30/RESUME.BIN: the queue, its order,
 * the track and the place in it. Put back paused at the next start, when the library is still
 * the same one. */
#ifndef RESUME_H
#define RESUME_H

int resume_save(void);          /* 0 (also: nothing plays, nothing to keep), or < 0 */
int resume_load(void);          /* 0: put back (play.h: paused); < 0: no file, or not for this library */

#endif
